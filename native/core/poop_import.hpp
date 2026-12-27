// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// poop_import.hpp -- A POOPTRACKER SONG (.poop) INTO THE TRACKER'S MUSIC MODE.
//
// A .poop is a zip that PoopTracker writes STORED (no compression): song.txt,
// patterns/NN.txt and the original videos. This reads that zip (stored
// entries only, with their CRCs checked), parses the song with
// core/music_tracker.hpp, and hands back each video's bytes so the caller
// can put them beside the show: an instrument's video= then names that file.
// A deflated entry (a .poop re-zipped by hand) is refused by name rather than
// half read.
#pragma once

#include "core/music_tracker.hpp"

#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace deckboy::music {

namespace zipdetail {
inline std::uint32_t crc32(const std::uint8_t* d, std::size_t n) {
  static const std::array<std::uint32_t, 256> table = [] {
    std::array<std::uint32_t, 256> t {};
    for (std::uint32_t i = 0; i < 256; ++i) {
      std::uint32_t c = i;
      for (int k = 0; k < 8; ++k) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
      t[i] = c;
    }
    return t;
  }();
  std::uint32_t c = 0xFFFFFFFFu;
  for (std::size_t i = 0; i < n; ++i) c = table[(c ^ d[i]) & 255u] ^ (c >> 8);
  return c ^ 0xFFFFFFFFu;
}
inline std::uint32_t u32(const std::vector<std::uint8_t>& b, std::size_t o) {
  return o + 4 <= b.size() ? static_cast<std::uint32_t>(b[o]) | (static_cast<std::uint32_t>(b[o + 1]) << 8) |
                                 (static_cast<std::uint32_t>(b[o + 2]) << 16) | (static_cast<std::uint32_t>(b[o + 3]) << 24)
                           : 0u;
}
inline std::uint16_t u16(const std::vector<std::uint8_t>& b, std::size_t o) {
  return o + 2 <= b.size() ? static_cast<std::uint16_t>(b[o] | (b[o + 1] << 8)) : static_cast<std::uint16_t>(0);
}
}  // namespace zipdetail

// The entries of a stored zip, by name. False with why.
inline bool readStoredZip(const std::vector<std::uint8_t>& b, std::map<std::string, std::vector<std::uint8_t>>& out,
                          std::string& why) {
  using namespace zipdetail;
  out.clear();
  if (b.size() < 22) {
    why = "not a zip file, or it is damaged";
    return false;
  }
  std::size_t e = std::string::npos;
  const std::size_t lowest = b.size() > 65557 ? b.size() - 65557 : 0;
  for (std::size_t i = b.size() - 22 + 1; i-- > lowest;) {
    if (u32(b, i) == 0x06054b50u) {
      e = i;
      break;
    }
  }
  if (e == std::string::npos) {
    why = "not a zip file, or it is damaged";
    return false;
  }
  std::size_t p = u32(b, e + 16);
  const int count = u16(b, e + 10);
  for (int k = 0; k < count; ++k) {
    if (p + 46 > b.size() || u32(b, p) != 0x02014b50u) {
      why = "zip directory is damaged";
      return false;
    }
    const std::uint16_t flags = u16(b, p + 8), method = u16(b, p + 10);
    const std::uint32_t crc = u32(b, p + 16), csize = u32(b, p + 20), size = u32(b, p + 24), lo = u32(b, p + 42);
    const std::uint16_t nl = u16(b, p + 28);
    if (p + 46 + nl > b.size()) {
      why = "zip directory is damaged";
      return false;
    }
    const std::string name(reinterpret_cast<const char*>(b.data() + p + 46), nl);
    p += 46 + nl + u16(b, p + 30) + u16(b, p + 32);
    if (!name.empty() && name.back() == '/') continue;
    if (flags & 1) {
      why = name + ": encrypted zip is not supported";
      return false;
    }
    if (csize == 0xFFFFFFFFu || lo == 0xFFFFFFFFu) {
      why = name + ": zip64 is not supported";
      return false;
    }
    if (method != 0) {
      why = name + ": compressed zip entries are not supported (PoopTracker saves songs uncompressed; save it again there)";
      return false;
    }
    if (static_cast<std::size_t>(lo) + 30 > b.size() || u32(b, lo) != 0x04034b50u) {
      why = name + ": zip entry is damaged";
      return false;
    }
    const std::size_t start = static_cast<std::size_t>(lo) + 30 + u16(b, lo + 26) + u16(b, lo + 28);
    if (start + csize > b.size()) {
      why = name + ": file is incomplete (the zip is cut off)";
      return false;
    }
    std::vector<std::uint8_t> data(b.begin() + static_cast<std::ptrdiff_t>(start),
                                   b.begin() + static_cast<std::ptrdiff_t>(start + csize));
    if (data.size() != size || crc32(data.data(), data.size()) != crc) {
      why = name + ": content is damaged (CRC mismatch)";
      return false;
    }
    out[name] = std::move(data);
  }
  // A zip of the song's folder: song.txt one level down.
  if (!out.count("song.txt")) {
    std::string prefix;
    int roots = 0;
    for (const auto& [n, d] : out) {
      const std::size_t slash = n.find('/');
      if (slash != std::string::npos && n.substr(slash) == "/song.txt") {
        prefix = n.substr(0, slash + 1);
        ++roots;
      }
    }
    if (roots == 1) {
      std::map<std::string, std::vector<std::uint8_t>> moved;
      for (auto& [n, d] : out) {
        if (n.rfind(prefix, 0) == 0) moved[n.substr(prefix.size())] = std::move(d);
      }
      out = std::move(moved);
    }
  }
  return true;
}

// A stored zip of these entries, in this order (what the CTest builds, and
// what EXPORT writes).
inline std::vector<std::uint8_t> writeStoredZip(const std::vector<std::pair<std::string, std::vector<std::uint8_t>>>& entries) {
  std::vector<std::uint8_t> out, cd;
  auto put16 = [](std::vector<std::uint8_t>& v, std::uint32_t x) {
    v.push_back(static_cast<std::uint8_t>(x & 255));
    v.push_back(static_cast<std::uint8_t>((x >> 8) & 255));
  };
  auto put32 = [&](std::vector<std::uint8_t>& v, std::uint32_t x) {
    put16(v, x & 0xFFFF);
    put16(v, x >> 16);
  };
  for (const auto& [name, data] : entries) {
    const std::uint32_t crc = zipdetail::crc32(data.data(), data.size()), n = static_cast<std::uint32_t>(data.size());
    const std::uint32_t off = static_cast<std::uint32_t>(out.size());
    put32(out, 0x04034b50u);
    put16(out, 20);
    put16(out, 0x0800);
    put16(out, 0);
    put16(out, 0);
    put16(out, 0x21);
    put32(out, crc);
    put32(out, n);
    put32(out, n);
    put16(out, static_cast<std::uint32_t>(name.size()));
    put16(out, 0);
    out.insert(out.end(), name.begin(), name.end());
    out.insert(out.end(), data.begin(), data.end());
    put32(cd, 0x02014b50u);
    put16(cd, 20);
    put16(cd, 20);
    put16(cd, 0x0800);
    put16(cd, 0);
    put16(cd, 0);
    put16(cd, 0x21);
    put32(cd, crc);
    put32(cd, n);
    put32(cd, n);
    put16(cd, static_cast<std::uint32_t>(name.size()));
    put16(cd, 0);
    put16(cd, 0);
    put16(cd, 0);
    put16(cd, 0);
    put32(cd, 0);
    put32(cd, off);
    cd.insert(cd.end(), name.begin(), name.end());
  }
  const std::uint32_t cdOff = static_cast<std::uint32_t>(out.size()), cdSize = static_cast<std::uint32_t>(cd.size());
  out.insert(out.end(), cd.begin(), cd.end());
  put32(out, 0x06054b50u);
  put16(out, 0);
  put16(out, 0);
  put16(out, static_cast<std::uint32_t>(entries.size()));
  put16(out, static_cast<std::uint32_t>(entries.size()));
  put32(out, cdSize);
  put32(out, cdOff);
  put16(out, 0);
  return out;
}

struct PoopImport {
  ParseResult parsed;
  // instrument n (1-based) -> the bytes of its video, and the name it had
  std::map<int, std::pair<std::string, std::vector<std::uint8_t>>> videos;
  // CREDITS.txt at the zip's root, if the song carries one: who filmed the
  // clips and under what licence. It goes beside the clips when they are
  // unpacked, so a CC BY credit travels with the files it is owed for.
  std::string credits;
};

// A .poop's bytes to a song. Errors are in parsed.errors (zip trouble first).
inline PoopImport importPoop(const std::vector<std::uint8_t>& bytes) {
  PoopImport R;
  std::map<std::string, std::vector<std::uint8_t>> zip;
  std::string why;
  if (!readStoredZip(bytes, zip, why)) {
    R.parsed.errors.push_back(why);
    return R;
  }
  const auto songIt = zip.find("song.txt");
  if (songIt == zip.end()) {
    R.parsed.errors.push_back("song.txt  file is missing (it must be at the root of the zip)");
    return R;
  }
  std::map<int, std::pair<std::string, std::string>> patterns;
  for (const auto& [name, data] : zip) {
    std::string lower = name;
    for (char& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (lower.size() == 15 && lower.rfind("patterns/", 0) == 0 && lower.compare(11, 4, ".txt") == 0 &&
        std::isxdigit(static_cast<unsigned char>(lower[9])) && std::isxdigit(static_cast<unsigned char>(lower[10]))) {
      const int n = static_cast<int>(std::strtol(lower.substr(9, 2).c_str(), nullptr, 16));
      patterns[n] = {name, std::string(data.begin(), data.end())};
    }
  }
  R.parsed = parseSong(std::string(songIt->second.begin(), songIt->second.end()), "song.txt", patterns);
  for (std::size_t i = 0; i < R.parsed.song.instruments.size(); ++i) {
    const std::string& v = R.parsed.song.instruments[i].video;
    if (v.empty()) continue;
    const auto it = zip.find(v);
    if (it == zip.end()) {
      R.parsed.errors.push_back("song.txt  instrument " + hex2(static_cast<int>(i + 1)) + ": video '" + v + "' is not in the zip");
      continue;
    }
    R.videos[static_cast<int>(i + 1)] = {v, it->second};
  }
  for (const auto& [name, data] : zip) {
    std::string lower = name;
    for (char& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (lower == "credits.txt") R.credits.assign(data.begin(), data.end());
  }
  return R;
}

}  // namespace deckboy::music
