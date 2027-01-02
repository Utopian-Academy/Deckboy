// SPDX-License-Identifier: GPL-3.0-or-later
// Separate process lifetime gate for the opt-in Pixellandia build.
// No polling, renderer, SDL, callbacks, or show/config access.
#pragma once
#include <filesystem>
#include <string>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shlobj.h>
#else
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace deckboy::pixellandia {
enum class SessionMode { desk, game };
enum class GateResult { acquired, busy, error };

class SessionGate {
public:
  SessionGate() = default;
  ~SessionGate() { release(); }
  SessionGate(const SessionGate&) = delete;
  SessionGate& operator=(const SessionGate&) = delete;

  // One per user on this host; no environment, show, cwd, or project override.
  GateResult acquire(SessionMode mode) {
#ifdef _WIN32
    wchar_t folder[MAX_PATH]{};
    if (FAILED(SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr,
                               SHGFP_TYPE_CURRENT, folder))) {
      reason_ = "cannot locate per-user LocalAppData";
      return GateResult::error;
    }
    return acquirePath(mode, std::filesystem::path(folder) /
                             L"Deckboy.Pixellandia.SessionGate.lock");
#else
    return acquirePath(mode, std::filesystem::path("/tmp") /
      ("deckboy-pixellandia-session-" + std::to_string(geteuid()) + ".lock"));
#endif
  }
#ifdef PIXELLANDIA_SESSION_GATE_TEST
  GateResult acquireForTest(SessionMode mode, const std::filesystem::path& path) {
    return acquirePath(mode, path);
  }
#endif
  const std::string& reason() const { return reason_; }

private:
  std::string reason_;
#ifdef _WIN32
  HANDLE handle_ = INVALID_HANDLE_VALUE;
#else
  int fd_ = -1;
#endif
  void release() {
#ifdef _WIN32
    if (handle_ != INVALID_HANDLE_VALUE) {
      OVERLAPPED ov{};
      UnlockFileEx(handle_, 0, 1, 0, &ov);
      CloseHandle(handle_);
      handle_ = INVALID_HANDLE_VALUE;
    }
#else
    if (fd_ >= 0) {
      // Close releases the open-file-description lock; never unlink it.
      close(fd_);
      fd_ = -1;
    }
#endif
  }
  GateResult acquirePath(SessionMode mode, const std::filesystem::path& path) {
    // No replacement while owned. Keep the same stable inode/file across exits.
#ifdef _WIN32
    if (handle_ != INVALID_HANDLE_VALUE) {
      reason_ = "session gate already owned"; return GateResult::error;
    }
    auto h = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE,
      FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS,
      FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
      reason_ = "cannot open session gate: " + std::to_string(GetLastError());
      return GateResult::error;
    }
    BY_HANDLE_FILE_INFORMATION info{};
    if (GetFileType(h) != FILE_TYPE_DISK ||
        !GetFileInformationByHandle(h, &info) || info.nNumberOfLinks != 1 ||
        (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))) {
      CloseHandle(h); reason_ = "session gate is not a plain file";
      return GateResult::error;
    }
    OVERLAPPED ov{};
    DWORD flags = LOCKFILE_FAIL_IMMEDIATELY;
    if (mode == SessionMode::game) flags |= LOCKFILE_EXCLUSIVE_LOCK;
    if (!LockFileEx(h, flags, 0, 1, 0, &ov)) {
      const DWORD err = GetLastError(); CloseHandle(h);
      reason_ = "session gate lock refused: " + std::to_string(err);
      return err == ERROR_LOCK_VIOLATION ? GateResult::busy : GateResult::error;
    }
    handle_ = h;
#else
    if (fd_ >= 0) { reason_ = "session gate already owned"; return GateResult::error; }
    const int f = open(path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK, 0600);
    if (f < 0) { reason_ = std::strerror(errno); return GateResult::error; }
    struct stat st{};
    if (fstat(f, &st) != 0 || !S_ISREG(st.st_mode) || st.st_uid != geteuid() ||
        st.st_nlink != 1 || (st.st_mode & 0022) != 0) {
      close(f); reason_ = "session gate not a regular file owned by this user";
      return GateResult::error;
    }
    if (flock(f, LOCK_NB | (mode == SessionMode::game ? LOCK_EX : LOCK_SH)) != 0) {
      const int err = errno; close(f);
      reason_ = std::strerror(err);
      return (err == EWOULDBLOCK || err == EAGAIN) ? GateResult::busy : GateResult::error;
    }
    fd_ = f;
#endif
    reason_.clear();
    return GateResult::acquired;
  }
};
}
