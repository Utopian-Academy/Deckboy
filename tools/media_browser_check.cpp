// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// The folder listing the desk's media browser and Deckboy Mini's share
// (native/core/media_browser.hpp): order, hidden entries, what is playable,
// "up", typing to narrow, and a folder that is not there. A real folder made
// for the run, no window.
#include "core/media_browser.hpp"

#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {
int checks = 0;
void check(bool value, const std::string& name) {
  ++checks;
  if (!value) throw std::runtime_error(name);
}
void touch(const dbfs::path& p) { std::ofstream(p.string()) << "x"; }
}  // namespace

int main(int argc, char** argv) {
  using deckboy::core::browse::Entry;
  const dbfs::path root = dbfs::path(argc > 1 ? argv[1] : "media-browser-check") / "show media";
  std::error_code ec;
  dbfs::remove_all(root, ec);
  try {
    dbfs::create_directories(root / "B roll", ec);
    dbfs::create_directories(root / "audio", ec);
    dbfs::create_directories(root / ".cache", ec);
    touch(root / "Intro_v2_4K.mov");
    touch(root / "intro_v1.mov");
    touch(root / "credits.mp4");
    touch(root / "notes.txt");
    touch(root / ".hidden.mov");
    const auto playable = [](const dbfs::path& p) {
      const std::string ext = deckboy::core::browse::lowered(p.extension().string());
      return ext == ".mov" || ext == ".mp4";
    };

    const auto listing = deckboy::core::browse::list(root, playable);
    check(listing.error.empty(), "a folder that exists lists without an error");
    check(listing.entries.size() == 6, "up, two folders, three files (got " + std::to_string(listing.entries.size()) + ")");
    check(listing.entries[0].kind == Entry::Kind::Up && listing.entries[0].path == listing.folder.parent_path(),
          "up comes first and leads to the parent");
    check(listing.entries[1].kind == Entry::Kind::Folder && listing.entries[1].name == "audio" &&
          listing.entries[2].name == "B roll", "folders next, in name order with case not counting");
    check(listing.entries[3].name == "credits.mp4" && listing.entries[4].name == "intro_v1.mov" &&
          listing.entries[5].name == "Intro_v2_4K.mov", "then files, in name order with case not counting");
    check(listing.folders() == 2 && listing.files() == 3, "folders() and files() count them");
    for (const auto& e : listing.entries) {
      check(e.name.empty() || e.name[0] != '.', "hidden entries are left out");
      check(e.name != "notes.txt", "a file the caller cannot play is left out");
    }

    // Typing narrows: every word in the name, case not counting; up stays.
    auto names = [&](const std::string& typed) {
      std::string out;
      for (int i : deckboy::core::browse::matches(listing, typed)) {
        out += (out.empty() ? "" : "|") + listing.entries[static_cast<std::size_t>(i)].name;
      }
      return out;
    };
    const std::string parentName = listing.entries[0].name;
    check(names("intro 4k") == parentName + "|Intro_v2_4K.mov", "every word must match: " + names("intro 4k"));
    check(names("INTRO") == parentName + "|intro_v1.mov|Intro_v2_4K.mov", "case does not count: " + names("INTRO"));
    check(names("  roll ") == parentName + "|B roll", "spaces around a word do not count: " + names("  roll "));
    check(names("zzz") == parentName, "nothing matches, and up is still there");
    check(names("") == names("   ") && deckboy::core::browse::matches(listing, "").size() == listing.entries.size(),
          "nothing typed shows everything");

    // No filter at all: every regular file.
    check(deckboy::core::browse::list(root, nullptr).files() == 4, "with no test, every file that is not hidden");

    const auto missing = deckboy::core::browse::list(root / "not here", playable);
    check(!missing.error.empty() && missing.entries.empty(), "a folder that is not there says so and lists nothing");
    const auto file = deckboy::core::browse::list(root / "credits.mp4", playable);
    check(!file.error.empty(), "a file is not a folder");
  } catch (const std::exception& e) {
    std::cerr << "media-browser-check: FAIL: " << e.what() << "\n";
    dbfs::remove_all(root.parent_path(), ec);
    return 1;
  }
  dbfs::remove_all(root.parent_path(), ec);
  std::cout << "media-browser-check: " << checks << " checks passed\n";
  return 0;
}
