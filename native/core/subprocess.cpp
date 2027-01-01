/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Deckboy — Cross-platform subprocess implementation
 * Copyright (C) 2026 Deckboy Contributors
 */

// ============================================================================
// subprocess.cpp — Implementation of cross-platform subprocess spawning.
//
// Windows: Uses CreateProcessW with explicit stdio handle redirection.
//   - Pipes are created with CreatePipe; read end is converted to a CRT fd
//     via _open_osfhandle so the rest of the codebase uses _read()/_close().
//   - ffmpeg/ffprobe are resolved via a custom search path that checks
//     DECKBOY_FFMPEG env, project tools/ dir, exe dir, and C:/ffmpeg/bin/.
//   - Command lines are built with proper quoting (backslash/quote escaping
//     per the CommandLineToArgvW convention).
//
// POSIX: Uses fork() + execvp() with pipe() for stdout redirection.
//   - Detached processes get their own session via setsid().
//   - stdin/stdout/stderr are redirected to /dev/null as needed.
//
// Both platforms: ChildProcess::stop() uses SIGKILL / TerminateProcess
// for immediate termination (no graceful shutdown — ffmpeg handles this fine).
// ============================================================================

#include "subprocess.hpp"
#include "paths.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cerrno>
#include <cstring>
#include <cstdlib>
#include "fs.hpp"
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>

#ifdef _WIN32
#include <fcntl.h>      // _O_RDONLY, _O_BINARY
#include <io.h>          // _open_osfhandle, _read, _close
#else
#include <fcntl.h>       // O_RDONLY, O_WRONLY
#include <poll.h>        // poll, timed pipe reads
#ifdef __linux__
#include <sched.h>       // sched_setaffinity
#endif
#include <signal.h>      // kill, SIGKILL
#include <sys/resource.h>  // setpriority
#include <sys/types.h>   // pid_t
#include <sys/wait.h>    // waitpid
#include <sys/resource.h>  // setpriority
#include <unistd.h>      // fork, execvp, pipe, dup2, setsid, close
#endif

namespace fs = dbfs;

// EVERY SPAWN HOLDS THIS, so no child can be started while another child's
// pipe ends are open to inheritance. Without it a child started on one thread
// inherited the pipe of a child started on another, at the same instant, and
// kept it open: the first one's reader then never saw end-of-file. A Deckboy
// with live captions on hung for good when deckboy-listen (which lives all
// session) took the pipe of an ffmpeg -encoders query the main thread was
// reading -- the window gone, the process left behind, and the next install
// refused because "Deckboy is running".
static std::mutex& spawnMutex() {
  static std::mutex mutex;
  return mutex;
}

// ===========================================================================
// ChildProcess lifetime
// ===========================================================================

// Check if the child process handle is still valid (not yet stopped/cleaned up).
// Does NOT check if the process is actually still running — just that we
// haven't called stop() yet. For MediaEngine's purposes this is sufficient.
bool ChildProcess::running() const {
#ifdef _WIN32
  return hProcess != INVALID_HANDLE_VALUE;
#else
  return pid > 0;
#endif
}

// Kill the child process, close the pipe fd, and reset all handles to defaults.
// Order matters: close the pipe FIRST so any thread blocked on read() unblocks
// (gets EBADF or EOF), THEN kill the process and wait for it to exit.
// The 5000ms WaitForSingleObject timeout on Windows prevents deadlocks if
// TerminateProcess takes unusually long (shouldn't happen, but defensive).
void ChildProcess::stop() {
#ifdef _WIN32
  // Close pipe fds first — unblocks any thread in _read()/_write()
  if (writeFd >= 0) {
    _close(writeFd);
    writeFd = -1;
  }
  if (readFd >= 0) {
    _close(readFd);
    readFd = -1;
  }
  {
    std::lock_guard<std::mutex> lock(handleMutex_);   // see killProcessOnly
    if (hProcess != INVALID_HANDLE_VALUE) {
      TerminateProcess(hProcess, 1);          // force-kill the child
      WaitForSingleObject(hProcess, 5000);    // wait up to 5s for exit
      CloseHandle(hProcess);                  // release the process handle
      hProcess = INVALID_HANDLE_VALUE;
    }
  }
#else
  // Close pipe fds first — unblocks any thread in read()/write()
  if (writeFd >= 0) {
    close(writeFd);
    writeFd = -1;
  }
  if (readFd >= 0) {
    close(readFd);
    readFd = -1;
  }
  std::lock_guard<std::mutex> lock(handleMutex_);   // see killProcessOnly
  if (pid > 0) {
    pid_t target = pid;
    // SIGKILL is uncatchable — guarantees the child exits immediately.
    // For detached processes (processGroup=true), kill the entire group
    // using the negative PID convention.
    if (processGroup) {
      kill(-target, SIGKILL);   // kill entire process group
    } else {
      kill(target, SIGKILL);    // kill just the child
    }
    int status = 0;
    waitpid(target, &status, 0);  // reap zombie — prevents resource leak
    pid = -1;
    processGroup = false;
  }
#endif
}

// End the child's input and let it finish: an encoder writes its trailer on
// EOF, and killing it first leaves a file nothing can play. Waits up to
// timeoutMs, then stops it the hard way. True when it exited by itself with 0.
bool ChildProcess::finish(int timeoutMs) {
  bool clean = false;
#ifdef _WIN32
  if (writeFd >= 0) {
    _close(writeFd);
    writeFd = -1;
  }
  if (hProcess != INVALID_HANDLE_VALUE &&
      WaitForSingleObject(hProcess, static_cast<DWORD>(std::max(0, timeoutMs))) == WAIT_OBJECT_0) {
    std::lock_guard<std::mutex> lock(handleMutex_);   // see killProcessOnly; the wait stays outside
    DWORD code = 1;
    clean = GetExitCodeProcess(hProcess, &code) && code == 0;
    CloseHandle(hProcess);
    hProcess = INVALID_HANDLE_VALUE;
  }
#else
  if (writeFd >= 0) {
    close(writeFd);
    writeFd = -1;
  }
  for (int waited = 0; pid > 0; waited += 20) {
    int status = 0;
    const pid_t done = waitpid(pid, &status, WNOHANG);
    if (done == pid) {
      std::lock_guard<std::mutex> lock(handleMutex_);   // see killProcessOnly
      clean = WIFEXITED(status) && WEXITSTATUS(status) == 0;
      pid = -1;
      processGroup = false;
      break;
    }
    if (done < 0 || waited >= timeoutMs) break;
    usleep(20000);
  }
#endif
  stop();
  return clean;
}

void ChildProcess::goFirst(bool first) {
#if defined(_WIN32)
  if (hProcess == INVALID_HANDLE_VALUE) return;
  // Its own rank is ours, whatever Deckboy was started with.
  const DWORD ours = GetPriorityClass(GetCurrentProcess());
  DWORD want = ours;
  if (first) {
    want = ours == IDLE_PRIORITY_CLASS ? BELOW_NORMAL_PRIORITY_CLASS
         : ours == BELOW_NORMAL_PRIORITY_CLASS ? NORMAL_PRIORITY_CLASS
         : ours == NORMAL_PRIORITY_CLASS ? ABOVE_NORMAL_PRIORITY_CLASS : ours;
  }
  if (want != 0) SetPriorityClass(hProcess, want);
#else
  (void) first;
#endif
}

void ChildProcess::makeRoom(bool room) {
#if defined(_WIN32)
  DWORD_PTR now = 0, all = 0;
  if (hProcess == INVALID_HANDLE_VALUE || !GetProcessAffinityMask(hProcess, &now, &all) || all == 0) return;
  int count = 0;
  for (DWORD_PTR bits = all; bits != 0; bits &= bits - 1) ++count;
  DWORD_PTR want = all;
  for (int drop = count / 2; room && drop > 0; --drop) want &= want - 1;   // the lowest processors go to the show
  if (want != now) {
    SetProcessAffinityMask(hProcess, want);
    SetPriorityClass(hProcess, room ? IDLE_PRIORITY_CLASS : BELOW_NORMAL_PRIORITY_CLASS);
  }
#elif defined(__linux__)
  if (pid <= 0) return;
  cpu_set_t ours, want;
  if (sched_getaffinity(0, sizeof(ours), &ours) != 0) return;
  want = ours;
  int drop = room ? CPU_COUNT(&ours) / 2 : 0;
  for (int cpu = 0; cpu < CPU_SETSIZE && drop > 0; ++cpu) {
    if (!CPU_ISSET(cpu, &want)) continue;
    CPU_CLR(cpu, &want);
    --drop;
  }
  // Both belong to a thread here, so each of them is told.
  std::error_code ec;
  for (fs::directory_iterator it("/proc/" + std::to_string(pid) + "/task", ec), end; !ec && it != end; it.increment(ec)) {
    const pid_t thread = static_cast<pid_t>(std::atoi(it->path().filename().string().c_str()));
    if (thread <= 0) continue;
    sched_setaffinity(thread, sizeof(want), &want);
    if (room) setpriority(PRIO_PROCESS, static_cast<id_t>(thread), 19);
  }
#elif defined(__APPLE__)
  // No processors to choose here: a background process is given the efficient
  // cores, or a small share where there are none.
  if (pid > 0) setpriority(PRIO_DARWIN_PROCESS, static_cast<id_t>(pid), room ? PRIO_DARWIN_BG : 0);
#else
  (void)room;
#endif
}

void ChildProcess::release() {
#ifdef _WIN32
  if (writeFd >= 0) {
    _close(writeFd);
    writeFd = -1;
  }
  if (readFd >= 0) {
    _close(readFd);
    readFd = -1;
  }
  if (hProcess != INVALID_HANDLE_VALUE) {
    std::lock_guard<std::mutex> lock(handleMutex_);   // see killProcessOnly
    // Closing the handle drops OUR reference; on Windows that does not end the
    // process. It carries on with no parent watching, which is the point.
    CloseHandle(hProcess);
    hProcess = INVALID_HANDLE_VALUE;
  }
#else
  if (writeFd >= 0) {
    close(writeFd);
    writeFd = -1;
  }
  if (readFd >= 0) {
    close(readFd);
    readFd = -1;
  }
  // No kill and no waitpid: the child keeps running and we stop caring. It was
  // spawned with setsid(), so it already has its own session and survives us.
  {
    std::lock_guard<std::mutex> lock(handleMutex_);   // see killProcessOnly
    pid = -1;
  }
  processGroup = false;
#endif
}

void ChildProcess::killProcessOnly() {
  std::lock_guard<std::mutex> lock(handleMutex_);   // never a reaped pid or a closed handle
#ifdef _WIN32
  if (hProcess != INVALID_HANDLE_VALUE) {
    TerminateProcess(hProcess, 1);
    // Do NOT close hProcess or readFd here — stop() will do that after the
    // reader thread exits.
  }
#else
  if (pid > 0) {
    if (processGroup) {
      kill(-pid, SIGKILL);
    } else {
      kill(pid, SIGKILL);
    }
  }
#endif
}

ChildProcess::~ChildProcess() {
  stop();
}

// ===========================================================================
// spawnProcess — unified entry point
// ===========================================================================

#ifdef _WIN32

// Convert a UTF-8 string to a wide (UTF-16) string for Windows API calls.
// Returns empty string for empty/null input.
static std::wstring utf8ToWide(const std::string& utf8) {
  int wlen = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, nullptr, 0);
  if (wlen <= 1) {
    return {};
  }
  std::wstring wide(static_cast<size_t>(wlen), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, wide.data(), wlen);
  wide.pop_back();  // remove null terminator (std::wstring manages its own)
  return wide;
}

// ASCII-only lowercase for case-insensitive filename comparisons.
static std::string lowerAscii(std::string value) {
  std::transform(value.begin(), value.end(), value.begin(),
                 [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
  return value;
}

// Resolve a path to its absolute, canonical form. Tries weakly_canonical first
// (resolves symlinks where possible), falls back to absolute (just prepends cwd).
static fs::path normalizeAbsolutePath(const fs::path& path) {
  std::error_code ec;
  fs::path canonical = fs::weakly_canonical(path, ec);
  if (!ec && !canonical.empty()) {
    return canonical;
  }
  fs::path absolute = fs::absolute(path, ec);
  if (!ec && !absolute.empty()) {
    return absolute;
  }
  return path;  // return as-is if both attempts fail
}

// ---------------------------------------------------------------------------
// resolvePinnedMediaTool — Find ffmpeg.exe or ffprobe.exe on Windows.
//
// Unlike POSIX (where execvp searches PATH), Windows CreateProcessW needs
// an explicit application path for reliable behavior. This function searches
// a prioritized list of locations:
//   1. DECKBOY_FFMPEG / DECKBOY_FFPROBE env var (exact path)
//   2. DECKBOY_FFMPEG_DIR env var / <tool>.exe
//   3. Project root: tools/ffmpeg/bin/, tools/, bin/
//   4. Exe directory: alongside deckboy.exe, or in ffmpeg/bin/ subdirs
//   5. Hardcoded fallback: C:/ffmpeg/bin/ (common Windows install location)
//
// Returns nullopt if the command is not ffmpeg/ffprobe (let it use PATH).
// ---------------------------------------------------------------------------
static std::optional<fs::path> resolvePinnedMediaTool(const std::string& rawCommand) {
  fs::path commandPath(rawCommand);
  std::string toolStem = lowerAscii(commandPath.stem().string());
  if (toolStem != "ffmpeg" && toolStem != "ffprobe") {
    return std::nullopt;  // not a media tool — caller handles normally
  }

  const fs::path exeName = toolStem + ".exe";
  std::vector<fs::path> candidates;

  // Priority 1: explicit env var for the exact tool path
  const char* exactEnv = toolStem == "ffmpeg" ? std::getenv("DECKBOY_FFMPEG")
                                              : std::getenv("DECKBOY_FFPROBE");
  if (exactEnv && *exactEnv) {
    candidates.emplace_back(exactEnv);
  }
  // Priority 2: DECKBOY_FFMPEG_DIR env var (directory containing both tools)
  if (const char* toolDirEnv = std::getenv("DECKBOY_FFMPEG_DIR"); toolDirEnv && *toolDirEnv) {
    candidates.emplace_back(fs::path(toolDirEnv) / exeName);
  }

  // Priority 3–7: well-known directories relative to project root and exe dir
  fs::path projectRoot = deckboy::core::Paths::projectRoot();
  fs::path exeDir = deckboy::core::Paths::executablePath().parent_path();
  std::vector<fs::path> searchRoots {
    projectRoot / "tools" / "ffmpeg" / "bin",   // bundled in project
    projectRoot / "tools",
    projectRoot / "bin",
    exeDir,                                      // alongside the exe
    exeDir / "ffmpeg" / "bin",
    exeDir / "tools" / "ffmpeg" / "bin",
    fs::path("C:/ffmpeg/bin"),                   // common system install
  };
  for (const auto& dir : searchRoots) {
    if (!dir.empty()) {
      candidates.push_back(dir / exeName);
    }
  }

  // Return the first candidate that actually exists as a regular file
  for (const auto& candidate : candidates) {
    fs::path normalized = normalizeAbsolutePath(candidate);
    std::error_code ec;
    if (!normalized.empty() && fs::is_regular_file(normalized, ec) && !ec) {
      return normalized;
    }
  }
  return std::nullopt;  // not found in any search location
}

// Resolve the application path for a Windows subprocess launch.
// If the command is an absolute path or has a directory component, normalize it.
// Otherwise, check if it's ffmpeg/ffprobe and use the pinned media tool search.
static std::optional<fs::path> resolveWindowsApplicationPath(const std::string& rawCommand) {
  fs::path commandPath(rawCommand);
  if (commandPath.is_absolute() || commandPath.has_parent_path()) {
    return normalizeAbsolutePath(commandPath);  // already has a path — just normalize
  }
  return resolvePinnedMediaTool(rawCommand);    // bare name — try media tool search
}

// ---------------------------------------------------------------------------
// buildCommandLine — Build a properly quoted command-line string for CreateProcessW.
//
// Each argument is wrapped in double-quotes. Internal backslashes and
// double-quotes are escaped per the Windows CommandLineToArgvW conventions:
//   - Backslashes before a quote are doubled (then the quote is escaped)
//   - Trailing backslashes before the closing quote are doubled
//   - All other characters pass through unchanged
// ---------------------------------------------------------------------------
static std::wstring buildCommandLine(const std::vector<std::string>& args) {
  std::wstring cmdline;
  for (size_t i = 0; i < args.size(); ++i) {
    if (i > 0) cmdline += L' ';
    std::wstring warg = utf8ToWide(args[i]);

    // Quote the argument
    cmdline += L'"';
    int backslashes = 0;
    for (wchar_t ch : warg) {
      if (ch == L'\\') {
        ++backslashes;
      } else if (ch == L'"') {
        // Escape all preceding backslashes + the quote
        for (int j = 0; j < backslashes; ++j) cmdline += L'\\';
        cmdline += L'\\';
        backslashes = 0;
      } else {
        backslashes = 0;
      }
      cmdline += ch;
    }
    // Escape trailing backslashes before the closing quote
    for (int j = 0; j < backslashes; ++j) cmdline += L'\\';
    cmdline += L'"';
  }
  return cmdline;
}

// Every child we spawn joins one process-wide job object configured to kill
// its members when the last handle closes - which happens when Deckboy exits,
// however it exits. Without this a hard kill (Task Manager, a crash, a test
// harness) orphans whatever ffmpeg was running: a transcode keeps burning CPU
// and writing a file nobody is waiting for, and a decoder keeps holding the
// capture device. Observed in the wild on both Windows and the macOS field Mac.
//
// CREATE_BREAKAWAY_FROM_JOB is deliberately NOT set: children should die with
// us. Nested jobs are supported on Windows 8+, so being inside someone else's
// job (a CI runner, a debugger) is fine.
static HANDLE deckboyChildJobObject() {
  static HANDLE job = [] () -> HANDLE {
    HANDLE h = CreateJobObjectW(nullptr, nullptr);
    if (!h) {
      return nullptr;
    }
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION info {};
    info.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!SetInformationJobObject(h, JobObjectExtendedLimitInformation,
                                 &info, sizeof(info))) {
      CloseHandle(h);
      return nullptr;
    }
    return h;
  }();
  return job;
}
bool spawnProcess(ChildProcess& process,
                  const std::vector<std::string>& args,
                  const SpawnOptions& options) {
  process.stop();
  if (args.empty()) return false;

  std::vector<std::string> launchArgs = args;
  std::wstring applicationPathW;
  if (auto resolved = resolveWindowsApplicationPath(args.front())) {
    if (!resolved->empty()) {
      applicationPathW = resolved->wstring();
    }
  } else {
    std::string toolStem = lowerAscii(fs::path(args.front()).stem().string());
    if (toolStem == "ffmpeg" || toolStem == "ffprobe") {
      return false;
    }
  }

  std::lock_guard<std::mutex> spawnLock(spawnMutex());

  // --- Set up pipe for stdout if requested ---
  HANDLE hReadPipe  = INVALID_HANDLE_VALUE;
  HANDLE hWritePipe = INVALID_HANDLE_VALUE;
  if (options.stdoutMode == StdioMode::Pipe) {
    SECURITY_ATTRIBUTES sa {};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;  // write end is inherited by child
    if (!CreatePipe(&hReadPipe, &hWritePipe, &sa, 0)) {
      return false;
    }
    // Make the read end non-inheritable
    SetHandleInformation(hReadPipe, HANDLE_FLAG_INHERIT, 0);
  }

  // --- Set up pipe for stdin if requested ---
  HANDLE hStdinReadPipe  = INVALID_HANDLE_VALUE;
  HANDLE hStdinWritePipe = INVALID_HANDLE_VALUE;
  if (options.stdinMode == StdioMode::Pipe) {
    SECURITY_ATTRIBUTES sa {};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;  // read end is inherited by child
    if (!CreatePipe(&hStdinReadPipe, &hStdinWritePipe, &sa, static_cast<DWORD>(options.stdinBufferBytes))) {
      if (hReadPipe != INVALID_HANDLE_VALUE) CloseHandle(hReadPipe);
      if (hWritePipe != INVALID_HANDLE_VALUE) CloseHandle(hWritePipe);
      return false;
    }
    // Make the write end non-inheritable
    SetHandleInformation(hStdinWritePipe, HANDLE_FLAG_INHERIT, 0);
  }

  // --- NUL handle for redirecting to nowhere ---
  HANDLE hNul = INVALID_HANDLE_VALUE;
  bool needNul = (options.stdinMode  == StdioMode::Null ||
                  options.stdoutMode == StdioMode::Null ||
                  options.stderrMode == StdioMode::Null);
  if (needNul) {
    SECURITY_ATTRIBUTES sa {};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    hNul = CreateFileW(L"NUL",
                       GENERIC_READ | GENERIC_WRITE,
                       FILE_SHARE_READ | FILE_SHARE_WRITE,
                       &sa,
                       OPEN_EXISTING,
                       FILE_ATTRIBUTE_NORMAL,
                       nullptr);
  }

  // --- a file for stderr (StdioMode::File) ---
  HANDLE hErrFile = INVALID_HANDLE_VALUE;
  if (options.stderrMode == StdioMode::File && !options.stderrPath.empty()) {
    SECURITY_ATTRIBUTES sa {};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    hErrFile = CreateFileW(utf8ToWide(options.stderrPath).c_str(), GENERIC_WRITE,
                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, &sa, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
  }

  // --- STARTUPINFO ---
  STARTUPINFOW si {};
  si.cb = sizeof(si);
  si.dwFlags = STARTF_USESTDHANDLES;

  // stdin
  if (options.stdinMode == StdioMode::Pipe) {
    si.hStdInput = hStdinReadPipe;
  } else if (options.stdinMode == StdioMode::Null && hNul != INVALID_HANDLE_VALUE) {
    si.hStdInput = hNul;
  } else {
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
  }

  // stdout
  if (options.stdoutMode == StdioMode::Pipe) {
    si.hStdOutput = hWritePipe;
  } else if (options.stdoutMode == StdioMode::Null && hNul != INVALID_HANDLE_VALUE) {
    si.hStdOutput = hNul;
  } else {
    si.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE);
  }

  // stderr
  if (options.stderrMode == StdioMode::Merge) {
    si.hStdError = si.hStdOutput;  // merge into stdout
  } else if (options.stderrMode == StdioMode::Null && hNul != INVALID_HANDLE_VALUE) {
    si.hStdError = hNul;
  } else if (options.stderrMode == StdioMode::File && hErrFile != INVALID_HANDLE_VALUE) {
    si.hStdError = hErrFile;
  } else if (options.stderrMode == StdioMode::File && hNul != INVALID_HANDLE_VALUE) {
    si.hStdError = hNul;   // the file could not be made: nowhere, as before
  } else {
    si.hStdError = GetStdHandle(STD_ERROR_HANDLE);
  }

  // --- Build command line ---
  std::wstring cmdline = buildCommandLine(launchArgs);

  // THE CHILD INHERITS ITS OWN THREE HANDLES AND NOTHING ELSE. With handle
  // inheritance on and no list, CreateProcess hands the child every
  // inheritable handle in Deckboy -- including pipes belonging to other
  // children, which then never close. The list must name inheritable handles
  // once each, so the console's own (often absent in a GUI app) are checked.
  std::vector<HANDLE> inherit;
  for (HANDLE h : {si.hStdInput, si.hStdOutput, si.hStdError}) {
    DWORD flags = 0;
    if (h && h != INVALID_HANDLE_VALUE && GetHandleInformation(h, &flags) && (flags & HANDLE_FLAG_INHERIT) &&
        std::find(inherit.begin(), inherit.end(), h) == inherit.end()) {
      inherit.push_back(h);
    }
  }
  SIZE_T attributeBytes = 0;
  InitializeProcThreadAttributeList(nullptr, 1, 0, &attributeBytes);
  std::vector<unsigned char> attributeStorage(attributeBytes);
  auto* attributes = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attributeStorage.data());
  bool attributesReady = !inherit.empty() && InitializeProcThreadAttributeList(attributes, 1, 0, &attributeBytes) &&
    UpdateProcThreadAttribute(attributes, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherit.data(),
                              inherit.size() * sizeof(HANDLE), nullptr, nullptr);
  STARTUPINFOEXW six {};
  six.StartupInfo = si;
  six.StartupInfo.cb = sizeof(six);
  six.lpAttributeList = attributesReady ? attributes : nullptr;
  const BOOL inheritHandles = inherit.empty() ? FALSE : TRUE;

  // --- Launch ---
  // A DETACHED CHILD HAS TO OUTLIVE US -- AND STILL BE ABLE TO START.
  //
  // DETACHED_PROCESS looks like the right flag and is a trap for anything
  // console-based. It gives the child NO console at all, and powershell.exe
  // then fails to initialise: CreateProcess reports success, hands back a
  // pid, and the script never runs. Measured, four ways:
  //
  //   CREATE_NO_WINDOW                      -> script ran
  //   NO_WINDOW | NEW_PROCESS_GROUP         -> script ran
  //   NO_WINDOW | NEW_GROUP | BREAKAWAY     -> script ran
  //   DETACHED_PROCESS                      -> NEVER ran
  //
  // So CREATE_NO_WINDOW stays -- it gives the child its OWN console with no
  // window, rather than none at all. A new process group keeps the parent's
  // console signals off it, and breakaway escapes a job that would otherwise
  // kill it with us. Breakaway FAILS the whole call where a job forbids it,
  // so it is attempted and dropped rather than assumed.
  DWORD creationFlags = options.showWindow ? 0u : CREATE_NO_WINDOW;
  if (options.detached) {
    creationFlags |= CREATE_NEW_PROCESS_GROUP | CREATE_BREAKAWAY_FROM_JOB;
  }
  if (options.background) creationFlags |= BELOW_NORMAL_PRIORITY_CLASS;
  if (attributesReady) creationFlags |= EXTENDED_STARTUPINFO_PRESENT;
  // A list that could not be built falls back to the plain call, still
  // under the spawn lock, rather than failing the spawn.
  STARTUPINFOW* startup = attributesReady ? &six.StartupInfo : &si;
  PROCESS_INFORMATION pi {};
  BOOL ok = CreateProcessW(
    applicationPathW.empty() ? nullptr : applicationPathW.c_str(),
    cmdline.data(),
    nullptr,   // process security
    nullptr,   // thread security
    inheritHandles,  // only the list above, when there is one
    creationFlags,
    nullptr,   // inherit environment
    nullptr,   // inherit cwd
    startup,
    &pi
  );

  // Breakaway is a REQUEST, and a job that forbids it fails the whole call.
  // Drop just that bit and try once more rather than losing the spawn.
  if (!ok && (creationFlags & CREATE_BREAKAWAY_FROM_JOB)) {
    creationFlags &= ~static_cast<DWORD>(CREATE_BREAKAWAY_FROM_JOB);
    ok = CreateProcessW(
      applicationPathW.empty() ? nullptr : applicationPathW.c_str(),
      cmdline.data(),
      nullptr,
      nullptr,
      inheritHandles,
      creationFlags,
      nullptr,
      nullptr,
      startup,
      &pi
    );
  }
  if (attributesReady) DeleteProcThreadAttributeList(attributes);

  // Close handles we no longer need regardless of success/failure
  if (hWritePipe != INVALID_HANDLE_VALUE) CloseHandle(hWritePipe);
  if (hStdinReadPipe != INVALID_HANDLE_VALUE) CloseHandle(hStdinReadPipe);
  if (hNul != INVALID_HANDLE_VALUE)       CloseHandle(hNul);
  if (hErrFile != INVALID_HANDLE_VALUE)   CloseHandle(hErrFile);   // the child has its own

  if (!ok) {
    if (hReadPipe != INVALID_HANDLE_VALUE) CloseHandle(hReadPipe);
    if (hStdinWritePipe != INVALID_HANDLE_VALUE) CloseHandle(hStdinWritePipe);
    return false;
  }

  // Tie the child's lifetime to ours before anything else can go wrong.
  if (!options.detached) {
    if (HANDLE job = deckboyChildJobObject()) {
      AssignProcessToJobObject(job, pi.hProcess);  // best effort
    }
  }

  // We don't need the thread handle
  CloseHandle(pi.hThread);

  // Convert the read HANDLE to a CRT file descriptor so the rest of the
  // codebase can use _read() / _close() on it uniformly.
  int crtFd = -1;
  if (hReadPipe != INVALID_HANDLE_VALUE) {
    crtFd = _open_osfhandle(reinterpret_cast<intptr_t>(hReadPipe), _O_RDONLY | _O_BINARY);
    if (crtFd < 0) {
      CloseHandle(hReadPipe);
      TerminateProcess(pi.hProcess, 1);
      CloseHandle(pi.hProcess);
      return false;
    }
    // hReadPipe is now owned by the CRT fd; don't CloseHandle it separately
  }

  // Convert the stdin write HANDLE to a CRT fd for _write()
  int crtWriteFd = -1;
  if (hStdinWritePipe != INVALID_HANDLE_VALUE) {
    crtWriteFd = _open_osfhandle(reinterpret_cast<intptr_t>(hStdinWritePipe), _O_BINARY);
    if (crtWriteFd < 0) {
      CloseHandle(hStdinWritePipe);
      // Non-fatal: process still runs, just can't write to stdin
    }
  }

  process.hProcess = pi.hProcess;
  process.readFd   = crtFd;
  process.writeFd  = crtWriteFd;
  return true;
}

#else // !_WIN32

bool spawnProcess(ChildProcess& process,
                  const std::vector<std::string>& args,
                  const SpawnOptions& options) {
  process.stop();
  if (args.empty()) return false;
  std::lock_guard<std::mutex> spawnLock(spawnMutex());

  // Close-on-exec, so a child started later (deckboy-listen lives all session)
  // does not carry this pipe off and keep it open. dup2 onto 0/1/2 in the
  // child clears the flag on the copies it is meant to have. Made under the
  // spawn lock, so no fork can land between pipe() and the flag.
  const auto cloexecPipe = [](int fds[2]) {
    if (pipe(fds) != 0) return false;
    fcntl(fds[0], F_SETFD, FD_CLOEXEC);
    fcntl(fds[1], F_SETFD, FD_CLOEXEC);
    return true;
  };

  // Create pipe if stdout is piped
  int pipeFd[2] = {-1, -1};
  if (options.stdoutMode == StdioMode::Pipe) {
    if (!cloexecPipe(pipeFd)) return false;
  }

  // Create pipe if stdin is piped (parent writes, child reads)
  int stdinPipeFd[2] = {-1, -1};
  if (options.stdinMode == StdioMode::Pipe) {
    if (!cloexecPipe(stdinPipeFd)) {
      if (pipeFd[0] >= 0) { close(pipeFd[0]); close(pipeFd[1]); }
      return false;
    }
  }

  // A process can fork while another thread is in malloc. Prepare the
  // argument vector on this side; the child only performs fd setup and exec.
  std::vector<char*> argv;
  argv.reserve(args.size() + 1);
  for (const auto& arg : args) {
    argv.push_back(const_cast<char*>(arg.c_str()));
  }
  argv.push_back(nullptr);

  pid_t childPid = fork();
  if (childPid < 0) {
    if (pipeFd[0] >= 0) { close(pipeFd[0]); close(pipeFd[1]); }
    if (stdinPipeFd[0] >= 0) { close(stdinPipeFd[0]); close(stdinPipeFd[1]); }
    return false;
  }

  if (childPid == 0) {
    // --- child ---

    if (options.detached) {
      setsid();
    } else if (options.ownProcessGroup) {
      setpgid(0, 0);
    }
    if (options.background) {
      setpriority(PRIO_PROCESS, 0, 19);
    }

    // stdin
    if (options.stdinMode == StdioMode::Pipe) {
      dup2(stdinPipeFd[0], STDIN_FILENO);
      close(stdinPipeFd[0]);
      close(stdinPipeFd[1]);
    } else if (options.stdinMode == StdioMode::Null) {
      int fd = open("/dev/null", O_RDONLY);
      if (fd >= 0) { dup2(fd, STDIN_FILENO); close(fd); }
    }

    // stdout
    if (options.stdoutMode == StdioMode::Pipe) {
      dup2(pipeFd[1], STDOUT_FILENO);
      close(pipeFd[0]);
      close(pipeFd[1]);
    } else if (options.stdoutMode == StdioMode::Null) {
      int fd = open("/dev/null", O_WRONLY);
      if (fd >= 0) { dup2(fd, STDOUT_FILENO); close(fd); }
    }
    // StdioMode::Inherit → leave as-is

    // stderr
    if (options.stderrMode == StdioMode::Null) {
      int fd = open("/dev/null", O_WRONLY);
      if (fd >= 0) { dup2(fd, STDERR_FILENO); close(fd); }
    } else if (options.stderrMode == StdioMode::Merge) {
      dup2(STDOUT_FILENO, STDERR_FILENO);
    } else if (options.stderrMode == StdioMode::File && !options.stderrPath.empty()) {
      int fd = open(options.stderrPath.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
      if (fd >= 0) { dup2(fd, STDERR_FILENO); close(fd); }
    }
    // StdioMode::Inherit → leave as-is

    // exec; the argument storage was prepared before fork.
    execvp(argv[0], argv.data());
    _exit(127);
  }

  // --- parent ---
  if (pipeFd[1] >= 0) close(pipeFd[1]);       // close stdout write end
  if (stdinPipeFd[0] >= 0) close(stdinPipeFd[0]); // close stdin read end

  process.pid = childPid;
  process.readFd = pipeFd[0];         // -1 if no stdout pipe
  process.writeFd = stdinPipeFd[1];   // -1 if no stdin pipe
  // The child also calls setpgid before exec. Do it here as well so a
  // timeout/cancellation can kill the group even before the child is scheduled.
  if (options.ownProcessGroup && !options.detached) {
    setpgid(childPid, childPid);
  }
  process.processGroup = options.detached ||
                         (options.ownProcessGroup && getpgid(childPid) == childPid);
  return true;
}

#endif // _WIN32

// ===========================================================================
// readAllText — run, capture, wait
// ===========================================================================

// A TOOL THAT FAILS HAS USUALLY JUST EXPLAINED WHY, and readAllText throws
// that explanation away: it reads the whole of stdout and stderr, then returns
// nullopt on a non-zero exit and drops the text it is already holding.
//
// Which is exactly backwards. A caller that got an empty answer can only say
// "it failed"; the tool's own words are what tell an operator what to do about
// it. This cost real time on the PowerPoint converter -- it reported "could
// not export this file" while PowerPoint had said "can't save ^0 to ^1", which
// names the fault (a path it would not accept) precisely.
//
// So the capture is one function now, and readAllText is a thin wrapper that
// keeps its old contract for the callers that only want the success case.
ProcessCapture runCaptured(const std::vector<std::string>& args, int timeoutMs,
                           const std::atomic<bool>* cancel) {
  ProcessCapture result;
  if (args.empty()) {
    return result;
  }

  ChildProcess proc;
  SpawnOptions options = SpawnOptions::captureAll();
  options.ownProcessGroup = timeoutMs > 0 || cancel != nullptr;
  if (!spawnProcess(proc, args, options)) {
    return result;
  }
  result.ran = true;

  // The time limit: a watchdog that kills the process (only the process --
  // the pipe stays ours, so the read below sees end-of-file rather than a
  // closed descriptor) once it has run too long. Joined before the handles
  // are touched again.
  std::mutex watchMutex;
  std::condition_variable watchWake;
  bool watchDone = false;
  std::atomic<bool> watchFired {false};
  std::thread watchdog;
  if (timeoutMs > 0 || cancel) {
    watchdog = std::thread([&]() {
      // In tenth-of-a-second slices, so a cancel lands as quickly as a
      // timeout would. No limit and no cancel never starts this thread.
      const auto deadline = std::chrono::steady_clock::now() +
                            std::chrono::milliseconds(timeoutMs > 0 ? timeoutMs : 0);
      std::unique_lock<std::mutex> lock(watchMutex);
      for (;;) {
        if (watchWake.wait_for(lock, std::chrono::milliseconds(100), [&] { return watchDone; })) return;
        const bool cancelled = cancel && cancel->load();
        if (cancelled || (timeoutMs > 0 && std::chrono::steady_clock::now() >= deadline)) {
          proc.killProcessOnly();
          watchFired.store(true);
          return;
        }
      }
    });
  }
  auto stopWatchdog = [&]() {
    if (!watchdog.joinable()) return;
    {
      std::lock_guard<std::mutex> lock(watchMutex);
      watchDone = true;
    }
    watchWake.notify_all();
    watchdog.join();
    result.timedOut = watchFired.load();
  };

  std::string& output = result.output;
  std::array<char, 4096> buffer{};

#ifdef _WIN32
  for (;;) {
    unsigned int want = static_cast<unsigned int>(buffer.size());
    if (watchdog.joinable()) {
      if (watchFired.load()) break;
      // A helper's descendant can inherit its output pipe. Killing just
      // the helper need not close that descendant's handle, so never leave
      // a timed capture blocked indefinitely in _read waiting for EOF.
      DWORD available = 0;
      if (!PeekNamedPipe(reinterpret_cast<HANDLE>(_get_osfhandle(proc.readFd)),
                         nullptr, 0, nullptr, &available, nullptr)) break;
      if (available == 0) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        continue;
      }
      want = std::min(want, static_cast<unsigned int>(available));
    }
    const int bytesRead = _read(proc.readFd, buffer.data(), want);
    if (bytesRead <= 0) break;
    output.append(buffer.data(), static_cast<size_t>(bytesRead));
  }
  _close(proc.readFd);
  proc.readFd = -1;

  // EOF isn't process exit: a converter can close both output streams and
  // then hang on cleanup. Keep the watchdog alive until the process exits.
  const DWORD waited = WaitForSingleObject(proc.hProcess, INFINITE);
  stopWatchdog();                         // join before closing the handle
  DWORD exitCode = 1;
  if (waited == WAIT_OBJECT_0) {
    GetExitCodeProcess(proc.hProcess, &exitCode);
  }
  CloseHandle(proc.hProcess);
  proc.hProcess = INVALID_HANDLE_VALUE;
  result.exitCode = static_cast<int>(exitCode);
#else
  for (;;) {
    if (watchdog.joinable()) {
      if (watchFired.load()) break;
      // Even a descendant that started a new process group could still
      // hold the pipe open. A timed read must stop after the watchdog fires.
      pollfd ready {proc.readFd, POLLIN, 0};
      const int polled = poll(&ready, 1, 50);
      if (polled == 0 || (polled < 0 && errno == EINTR)) continue;
      if (polled < 0 || (ready.revents & POLLNVAL)) break;
    }
    const ssize_t bytesRead = read(proc.readFd, buffer.data(), buffer.size());
    if (bytesRead > 0) {
      output.append(buffer.data(), static_cast<size_t>(bytesRead));
    } else if (bytesRead < 0 && errno == EINTR) {
      continue;
    } else {
      break;
    }
  }
  close(proc.readFd);
  proc.readFd = -1;

  int status = 0;
  bool reaped = false;
  if (watchdog.joinable()) {
    // EOF may precede exit. Keep the watchdog armed, and take the same lock
    // as killProcessOnly while reaping and clearing the PID. A blocking
    // waitpid under that lock would deadlock the watchdog; reaping outside
    // it could let it kill an unrelated process reusing the reaped PID.
    for (;;) {
      {
        std::lock_guard<std::mutex> lock(proc.handleMutex_);
        const pid_t done = waitpid(proc.pid, &status, WNOHANG);
        if (done == proc.pid || (done < 0 && errno != EINTR)) {
          reaped = done == proc.pid;
          proc.pid = -1;
          proc.processGroup = false;
          break;
        }
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
  } else {
    pid_t done;
    do { done = waitpid(proc.pid, &status, 0); } while (done < 0 && errno == EINTR);
    reaped = done == proc.pid;
    proc.pid = -1;
    proc.processGroup = false;
  }
  stopWatchdog();
  // A process killed by a signal or one we could not reap never "exited";
  // don't accidentally report a successful zero from an unset status.
  result.exitCode = reaped && WIFEXITED(status) ? WEXITSTATUS(status) : -1;
#endif
  return result;
}

std::optional<std::string> readAllText(const std::vector<std::string>& args, int timeoutMs) {
  ProcessCapture captured = runCaptured(args, timeoutMs);
  if (!captured.ok()) {
    return std::nullopt;
  }
  return captured.output;
}

namespace {

struct EncoderQuestion {
  std::mutex mutex;
  std::shared_ptr<const FfmpegEncoderList> answer = std::make_shared<FfmpegEncoderList>();
  bool asked = false;
  bool running = false;
  std::chrono::steady_clock::time_point failedAt {};
};

// Never destroyed: the worker is detached and may still be finishing when the
// app's statics are torn down at exit.
EncoderQuestion& encoderQuestion() {
  static EncoderQuestion* question = new EncoderQuestion();
  return *question;
}

FfmpegEncoderList askFfmpegForEncoders() {
  FfmpegEncoderList list;
  const ProcessCapture run = runCaptured({"ffmpeg", "-hide_banner", "-encoders"}, kToolQuestionTimeoutMs);
  if (!run.ok()) {
    list.state = FfmpegEncoderList::State::Failed;
    list.why = !run.ran ? FfmpegEncoderList::Why::NotStarted
             : run.timedOut ? FfmpegEncoderList::Why::NoAnswer
                            : FfmpegEncoderList::Why::Refused;
    list.exitCode = run.exitCode;
    return list;
  }
  // Rows look like " V....D libx264   H.264 ..." - the flags column, then the
  // encoder name. Lines whose first word does not start V or A are headers.
  std::size_t start = 0;
  while (start < run.output.size()) {
    std::size_t end = run.output.find('\n', start);
    if (end == std::string::npos) end = run.output.size();
    const std::string line = run.output.substr(start, end - start);
    start = end + 1;
    std::size_t a = line.find_first_not_of(" \t\r");
    if (a == std::string::npos) continue;
    std::size_t b = line.find_first_of(" \t\r", a);
    if (b == std::string::npos) continue;
    if (line[a] != 'V' && line[a] != 'A') continue;
    std::size_t c = line.find_first_not_of(" \t\r", b);
    if (c == std::string::npos) continue;
    std::size_t d = line.find_first_of(" \t\r", c);
    list.names.insert(line.substr(c, d == std::string::npos ? std::string::npos : d - c));
  }
  list.state = FfmpegEncoderList::State::Ready;
  return list;
}

}  // namespace

std::shared_ptr<const FfmpegEncoderList> ffmpegEncoderList() {
  EncoderQuestion& q = encoderQuestion();
  std::lock_guard<std::mutex> lock(q.mutex);
  const auto now = std::chrono::steady_clock::now();
  const bool retry = q.answer->state == FfmpegEncoderList::State::Failed &&
                     now - q.failedAt >= std::chrono::seconds(30);
  if (!q.running && (!q.asked || retry)) {
    q.asked = true;
    q.running = true;
    q.answer = std::make_shared<FfmpegEncoderList>();   // Checking again
    std::thread([] {
      auto next = std::make_shared<FfmpegEncoderList>(askFfmpegForEncoders());
      EncoderQuestion& question = encoderQuestion();
      std::lock_guard<std::mutex> done(question.mutex);
      if (next->state == FfmpegEncoderList::State::Failed) {
        question.failedAt = std::chrono::steady_clock::now();
      }
      question.answer = std::move(next);
      question.running = false;
    }).detach();
  }
  return q.answer;
}

namespace {

struct HardwareEncoderTest {
  std::mutex mutex;
  bool started = false;
  HardwareEncoderAnswer answer;
};

// Never destroyed, for the same reason as encoderQuestion().
HardwareEncoderTest& hardwareEncoderTest(HardwareCodec codec) {
  static HardwareEncoderTest* tests = new HardwareEncoderTest[2];
  return tests[codec == HardwareCodec::H264 ? 0 : 1];
}

// One test encode at a time: two encoder sessions opening at once on one card
// could each refuse what either alone would take.
std::mutex& hardwareEncoderTestTurn() {
  static std::mutex* turn = new std::mutex();
  return *turn;
}

std::string testHardwareEncoders(HardwareCodec codec) {
  const bool h264 = codec == HardwareCodec::H264;
  if (const char* forced = std::getenv(h264 ? "DECKBOY_RECORD_ENCODER" : "DECKBOY_HDR_ENCODER");
      forced && *forced) {
    const std::string name(forced);
    return (name == "libx264" || name == "libx265") ? std::string() : name;
  }
  std::lock_guard<std::mutex> turn(hardwareEncoderTestTurn());
  // The Mac's own (VideoToolbox) first there; NVENC, QuickSync and AMF on
  // Windows and Linux. Each must encode the test frame, whatever the list says.
#ifdef __APPLE__
  const char* const h264Candidates[] = {"h264_videotoolbox"};
  const char* const hevcCandidates[] = {"hevc_videotoolbox"};
#else
  const char* const h264Candidates[] = {"h264_nvenc", "h264_qsv", "h264_amf"};
  const char* const hevcCandidates[] = {"hevc_nvenc", "hevc_qsv", "hevc_amf"};
#endif
  for (const char* candidate : h264 ? h264Candidates : hevcCandidates) {
    std::vector<std::string> args {"ffmpeg", "-hide_banner", "-nostdin", "-v", "error",
                                   "-f", "lavfi", "-i", "color=c=black:s=256x144:r=25",
                                   "-frames:v", "1", "-pix_fmt", h264 ? "nv12" : "p010le",
                                   "-c:v", candidate};
    if (!h264) args.insert(args.end(), {"-profile:v", "main10"});
    args.insert(args.end(), {"-f", "null", "-"});
    if (runCaptured(args, kToolQuestionTimeoutMs).ok()) {
      return candidate;
    }
  }
  return std::string();
}

}  // namespace

HardwareEncoderAnswer ffmpegHardwareEncoder(HardwareCodec codec) {
  HardwareEncoderTest& test = hardwareEncoderTest(codec);
  std::lock_guard<std::mutex> lock(test.mutex);
  if (!test.started) {
    test.started = true;
    std::thread([codec] {
      std::string name = testHardwareEncoders(codec);
      HardwareEncoderTest& done = hardwareEncoderTest(codec);
      std::lock_guard<std::mutex> guard(done.mutex);
      done.answer.name = std::move(name);
      done.answer.ready = true;
    }).detach();
  }
  return test.answer;
}

bool ffmpegHasFilter(const std::string& name) {
  static std::mutex mutex;
  static std::optional<std::string> listing;
  static bool asked = false;
  std::lock_guard<std::mutex> lock(mutex);
  if (!asked) {
    asked = true;
    listing = readAllText({"ffmpeg", "-hide_banner", "-filters"}, kToolQuestionTimeoutMs);
  }
  // A line of the listing is " TS name  V->V  description".
  return listing && listing->find(" " + name + " ") != std::string::npos;
}

bool ffmpegTakesInputThreadQueue() {
  static std::mutex mutex;
  static bool asked = false, takes = true;
  std::lock_guard<std::mutex> lock(mutex);
  if (!asked) {
    asked = true;
    // Ask by trying it: an input with the option, one frame to nowhere. ffmpeg
    // 9.1 made -thread_queue_size a muxer option and refuses it on an input
    // ("cannot be applied to input url ... Error parsing options for input
    // file"), which stopped every stream and recording the 9.1 builds ran.
    // Only that refusal counts: no ffmpeg, or any other failure, keeps the
    // option, as before.
    const ProcessCapture probe = runCaptured({"ffmpeg", "-hide_banner", "-nostdin", "-loglevel", "error",
                                              "-thread_queue_size", "8", "-f", "lavfi", "-i",
                                              "nullsrc=s=16x16:d=0.04", "-f", "null", "-"}, kToolQuestionTimeoutMs);
    takes = !(probe.ran && probe.output.find("thread_queue_size") != std::string::npos &&
              probe.output.find("cannot be applied to input") != std::string::npos);
  }
  return takes;
}

// ===========================================================================
// Legacy convenience wrappers
// ===========================================================================

bool spawnPipeProcess(ChildProcess& process,
                      const std::vector<std::string>& args) {
  return spawnProcess(process, args, SpawnOptions::pipedStdout());
}

bool spawnDetachedProcess(ChildProcess& process,
                          const std::vector<std::string>& args) {
  return spawnProcess(process, args, SpawnOptions::detachedSilent());
}
