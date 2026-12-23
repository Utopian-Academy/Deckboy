// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <system_error>

// The filesystem library, spelled dbfs:: everywhere in Deckboy.
//
// On a Mac, std::filesystem is not compiled into the app. It lives in the C++
// runtime that ships WITH macOS, and Apple only added it in 10.15 (Catalina).
// The Intel Mac build runs on 10.13 High Sierra, where using it means the app
// will not even launch, so there dbfs is ghc::filesystem: a header-only copy
// of the same API (native/third_party/ghc, MIT, v1.5.16). Every other build,
// the Apple Silicon one included, gets the standard library's own.
//
// DECKBOY_GHC_FILESYSTEM forces the copy on any platform, to compile-test it
// without a Mac.
#if defined(DECKBOY_GHC_FILESYSTEM) || \
    (defined(__APPLE__) && defined(__ENVIRONMENT_MAC_OS_X_VERSION_MIN_REQUIRED__) && \
     __ENVIRONMENT_MAC_OS_X_VERSION_MIN_REQUIRED__ < 101500)
#include "../third_party/ghc/filesystem.hpp"
namespace dbfs = ghc::filesystem;
#else
#include <filesystem>
namespace dbfs = std::filesystem;
#endif

// Is there a file (or a folder) here? A path that cannot even be looked up
// answers no. dbfs::exists(p) THROWS there instead -- a name the system calls
// too long, a folder nobody may read, a network drive that has gone away --
// and nothing catches it, so one bad path from a remote or an old show ended
// Deckboy mid-show. tools/audit_throwing_files.py keeps the throwing forms out.
namespace deckboy {
inline bool pathExists(const dbfs::path& p) {
  std::error_code ec;
  return dbfs::exists(p, ec) && !ec;
}
inline bool folderExists(const dbfs::path& p) {
  std::error_code ec;
  return dbfs::is_directory(p, ec) && !ec;
}
}  // namespace deckboy
