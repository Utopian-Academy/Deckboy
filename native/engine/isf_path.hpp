// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
#pragma once
#include <cctype>
#include <string>

namespace deckboy::isf {
inline std::string pathFromCuePath(const std::string& cuePath) {
  std::string v = cuePath;
  if (v.rfind("pattern://", 0) == 0) v = v.substr(10);
  std::size_t b = 0;
  while (b < v.size() && std::isspace(static_cast<unsigned char>(v[b]))) ++b;
  v = v.substr(b);
  if (v.size() >= 4 && (v[0] == 'i' || v[0] == 'I') && (v[1] == 's' || v[1] == 'S') &&
      (v[2] == 'f' || v[2] == 'F') && v[3] == ':') {
    return v.substr(4);
  }
  return {};
}

inline std::string cuePathFor(const std::string& path) { return "pattern://isf:" + path; }

} // namespace deckboy::isf
