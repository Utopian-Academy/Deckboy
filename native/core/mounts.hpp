// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// ============================================================================
// mounts.hpp -- which drive a path is on, without asking the drive.
//
// WHY THIS EXISTS. Everything that keeps the desk alive when a network drive
// drops out has to know, BEFORE touching a path, whether it is on one. Asking
// the path is the very call that hangs. The system keeps a table of what is
// mounted where, and reading that table never goes to a drive.
//
// A link is not followed (that would touch the drive), so a show opened through
// a link in the home folder counts as the home folder's.
// ============================================================================

#pragma once

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#if defined(__APPLE__)
#include <sys/mount.h>
#include <sys/param.h>
#elif defined(_WIN32)
// The one call needed, by hand: windows.h in a header this widely included
// would come before winsock2.h somewhere.
extern "C" __declspec(dllimport) unsigned int __stdcall GetDriveTypeW(const wchar_t* root);
#elif defined(__linux__)
#include <fstream>
#endif

namespace deckboy::core {

struct Mount {
  std::string at;        // "/Volumes/Show", with no slash at the end
  bool network = false;
};

// A file system that lives on another machine, by the name the system gives it.
inline bool isNetworkFileSystem(const std::string& type) {
  static const char* const kNames[] = {"nfs", "nfs4", "cifs", "smb3", "smbfs", "afpfs", "webdav", "davfs",
                                       "ncpfs", "ceph", "glusterfs", "afs", "9p"};
  for (const char* name : kNames) if (type == name) return true;
  // sshfs, rclone, gvfs and their like. A local NTFS or exFAT disk is "fuseblk".
  return type.rfind("fuse.", 0) == 0;
}

// One line of /proc/self/mounts: "server:/x /mnt/My\040Show nfs4 rw 0 0".
inline bool parseMountLine(const std::string& line, Mount& out) {
  const std::size_t a = line.find(' ');
  const std::size_t b = a == std::string::npos ? a : line.find(' ', a + 1);
  const std::size_t c = b == std::string::npos ? b : line.find(' ', b + 1);
  if (c == std::string::npos) return false;
  const std::string at = line.substr(a + 1, b - a - 1);
  out.at.clear();
  for (std::size_t i = 0; i < at.size(); ++i) {
    if (at[i] == '\\' && i + 3 < at.size()) {   // a space or a tab, in octal
      out.at += static_cast<char>((at[i + 1] - '0') * 64 + (at[i + 2] - '0') * 8 + (at[i + 3] - '0'));
      i += 3;
    } else {
      out.at += at[i];
    }
  }
  while (out.at.size() > 1 && out.at.back() == '/') out.at.pop_back();
  out.network = isNetworkFileSystem(line.substr(b + 1, c - b - 1));
  return !out.at.empty();
}

inline std::vector<Mount> readMounts() {
  std::vector<Mount> all;
#if defined(__APPLE__)
  const int count = getfsstat(nullptr, 0, MNT_NOWAIT);   // NOWAIT: what is known, nobody asked
  if (count > 0) {
    std::vector<struct statfs> table(static_cast<std::size_t>(count) + 8);
    const int got = getfsstat(table.data(), static_cast<int>(table.size() * sizeof(struct statfs)), MNT_NOWAIT);
    for (int i = 0; i < got && i < static_cast<int>(table.size()); ++i) {
      const struct statfs& m = table[static_cast<std::size_t>(i)];
      all.push_back({m.f_mntonname, (m.f_flags & MNT_LOCAL) == 0});
    }
  }
#elif defined(__linux__)
  std::ifstream in("/proc/self/mounts");
  std::string line;
  Mount m;
  while (std::getline(in, line)) if (parseMountLine(line, m)) all.push_back(m);
#endif
  return all;
}

// The deepest mount a path is under; an empty `at` when the table has none.
inline Mount mountIn(const std::vector<Mount>& all, const std::string& path) {
  Mount best;
  for (const Mount& m : all) {
    const bool under = m.at == "/" ? !path.empty() && path.front() == '/'
      : path.rfind(m.at, 0) == 0 && (path.size() == m.at.size() || path[m.at.size()] == '/');
    if (under && m.at.size() >= best.at.size()) best = m;   // >=: the last one mounted there is on top
  }
  return best;
}

inline Mount mountOf(const std::string& path) {
  static std::mutex lock;
  static std::vector<Mount> table;
  static std::chrono::steady_clock::time_point read;
  static bool ever = false;
  std::lock_guard<std::mutex> hold(lock);
  const auto now = std::chrono::steady_clock::now();
  if (!ever || now - read > std::chrono::seconds(2)) {
    table = readMounts();
    read = now;
    ever = true;
  }
  return mountIn(table, path);
}

// UTF-8 path. True for a file whose drive is on another machine.
inline bool isOnNetworkDrive(const std::string& path) {
  if (path.empty() || path.find("://") != std::string::npos) return false;
  // tools/check_silent_drive_on_air.py: an ordinary folder that plays the share.
  if (const char* folder = std::getenv("DECKBOY_TEST_NETWORK_DRIVE")) {
    if (*folder && path.rfind(folder, 0) == 0) return true;
  }
#if defined(_WIN32)
  std::string p = path;
  std::replace(p.begin(), p.end(), '/', '\\');
  if (p.rfind("\\\\?\\", 0) == 0) {
    if (p.size() > 7 && (p[4] == 'U' || p[4] == 'u') && (p[5] == 'N' || p[5] == 'n')) return true;   // \\?\UNC\...
    p.erase(0, 4);
  }
  if (p.rfind("\\\\", 0) == 0) return p.size() > 3 && p[2] != '.';   // \\server\share, not \\.\device
  if (p.size() > 1 && p[1] == ':') {
    const wchar_t root[] = {static_cast<wchar_t>(p[0]), L':', L'\\', 0};
    return ::GetDriveTypeW(root) == 4;   // DRIVE_REMOTE: the mapping's own kind; the server is not asked
  }
  return false;
#else
  return mountOf(path).network;
#endif
}

}  // namespace deckboy::core
