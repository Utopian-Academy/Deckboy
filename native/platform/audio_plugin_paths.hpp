// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// WHICH PLUGIN FILES A SHOW MAY NAME.
//
// A plugin is a program, and a show stores the path of the ones it uses. Opened
// as written, a show from somebody else could name a file of its own (one in
// the folder it came in, or on another computer) and playing the cue ran it. So
// a path is opened only when it sits under a folder this computer keeps its
// plugins in: the same list the picker scans, DECKBOY_VST3_PATH included.
//
// Judged on the words of the path, before anything touches the disk: asking a
// Windows machine whether \\server\x exists already signs in to that server.

#include <algorithm>
#include <cwctype>
#include <string>
#include <system_error>
#include <vector>

#include "core/fs.hpp"

namespace deckboy::platform::audioplugin {

inline bool samePathPart(const dbfs::path& a, const dbfs::path& b) {
#if defined(_WIN32)
  const std::wstring x = a.wstring();
  const std::wstring y = b.wstring();
  return x.size() == y.size() && std::equal(x.begin(), x.end(), y.begin(), [](wchar_t p, wchar_t q) {
    return std::towlower(p) == std::towlower(q);
  });
#else
  return a == b;
#endif
}

inline bool pluginPathAllowed(const std::string& reference, const std::vector<dbfs::path>& roots) {
  if (reference.empty() || reference.find('\0') != std::string::npos) return false;
  const dbfs::path asked(reference);
  if (!asked.is_absolute()) return false;
  for (const dbfs::path& part : asked) {
    if (part == "..") return false;
  }
  const dbfs::path path = asked.lexically_normal();
  for (const dbfs::path& given : roots) {
    std::error_code ec;
    dbfs::path root = (given.is_absolute() ? given : dbfs::absolute(given, ec)).lexically_normal();
    if (ec || root.empty()) continue;
    if (!root.has_filename()) root = root.parent_path();   // "/plugins/" and "/plugins" are one folder
    auto p = path.begin();
    auto r = root.begin();
    while (r != root.end() && p != path.end() && samePathPart(*p, *r)) {
      ++p;
      ++r;
    }
    if (r == root.end() && p != path.end() && !p->empty()) return true;
  }
  return false;
}

}  // namespace deckboy::platform::audioplugin
