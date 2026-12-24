// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// ============================================================================
// atomic_file.hpp -- REPLACE A FILE WHOLE, OR LEAVE THE OLD ONE.
//
// The new contents go into a file beside the target, which is then renamed
// over it. If anything fails, the old file is still there and complete.
//
// NEVER REMOVE THE TARGET TO MAKE ROOM. Mini's playlist and the computer's
// MIDI map used to delete the file and rename again when the first rename
// failed; when a scanner or indexer held the file, the second rename failed
// too and the file was gone. A held file is retried instead (`attempts`,
// with a short growing pause -- only ask for more than one off the playback
// thread), and after the last try the old file stays.
//
// `ownerOnly` makes the new file readable by its owner alone on macOS and
// Linux BEFORE anything is written into it, for files that hold keys.
// Written in binary: lines end in \n on every platform.
// ============================================================================

#pragma once

#include <algorithm>
#include <chrono>
#include <fstream>
#include <string>
#include <system_error>
#include <thread>

#include "core/fs.hpp"

#ifndef _WIN32
#include <sys/stat.h>
#endif

namespace deckboy::core {

// Install an already-complete file beside its target. Keep BOTH files if
// a lock, permission change or missing source prevents the rename. This is
// also suitable for large recordings: never copy their bytes into a string.
inline bool replacePreparedFileAtomically(const dbfs::path& prepared, const dbfs::path& target,
                                          int attempts = 1) {
  std::error_code ec;
  const int tries = std::max(1, attempts);
  for (int attempt = 0; attempt < tries; ++attempt) {
    ec.clear();
    dbfs::rename(prepared, target, ec);
    if (!ec) return true;
    if (attempt + 1 < tries) {
      std::this_thread::sleep_for(std::chrono::milliseconds(20 << std::min(attempt, 8)));
    }
  }
  return false;
}

inline bool replaceFileAtomically(const dbfs::path& file, const std::string& contents,
                                  int attempts = 1, [[maybe_unused]] bool ownerOnly = false) {
  std::error_code ec;
  if (file.has_parent_path()) dbfs::create_directories(file.parent_path(), ec);
  dbfs::path temp = file;
  temp += ".tmp";
  {
    std::ofstream out(temp, std::ios::binary | std::ios::trunc);
    if (!out) return false;
#ifndef _WIN32
    if (ownerOnly) ::chmod(temp.c_str(), 0600);
#endif
    out.write(contents.data(), static_cast<std::streamsize>(contents.size()));
    out.close();
    if (!out) {
      dbfs::remove(temp, ec);
      return false;
    }
  }
  if (replacePreparedFileAtomically(temp, file, attempts)) return true;
  dbfs::remove(temp, ec);
  return false;
}

}  // namespace deckboy::core
