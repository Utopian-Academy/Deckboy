// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// ============================================================================
// media_browser.hpp -- one folder listed for adding media, SDL-free.
//
// Shared by the desk's media browser (app_cue_mgmt.ipp, openMediaBrowser) and
// Deckboy Mini's (Shift+A in its terminal), so both show a folder the same
// way: "up" first, then the folders, then the files each can play, every
// group in name order with case not counting, hidden entries left out. What
// counts as playable is the caller's: the desk imports PDF decks, Mini does
// not.
//
// Typing narrows the list (matches()): every word typed must appear in the
// name, case not counting, so "intro 4k" finds "Intro_v2_4K.mov". "Up" stays
// at the top whatever is typed, so the way out is never filtered away.
//
// A folder that cannot be read says why (Listing::error). Listing it as empty
// is the difference between "there is nothing here" and "I could not look".
// ============================================================================

#pragma once

#include <algorithm>
#include <cctype>
#include <functional>
#include <string>
#include <system_error>
#include <vector>

#include "fs.hpp"

namespace deckboy::core::browse {

struct Entry {
  enum class Kind { Up, Folder, File };
  Kind kind = Kind::File;
  std::string name;   // the file or folder's own name; for Up, the parent's
  dbfs::path path;    // where it is
};

struct Listing {
  dbfs::path folder;            // absolute
  std::vector<Entry> entries;   // Up (unless at a root), folders, files
  std::string error;            // set when the folder could not be read
  int folders() const {
    return static_cast<int>(std::count_if(entries.begin(), entries.end(),
                                          [](const Entry& e) { return e.kind == Entry::Kind::Folder; }));
  }
  int files() const {
    return static_cast<int>(std::count_if(entries.begin(), entries.end(),
                                          [](const Entry& e) { return e.kind == Entry::Kind::File; }));
  }
};

inline std::string lowered(std::string text) {
  for (char& c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return text;
}

// The folder, listed. `playable` says which files to show.
inline Listing list(const dbfs::path& folderIn, const std::function<bool(const dbfs::path&)>& playable) {
  Listing out;
  std::error_code ec;
  out.folder = dbfs::absolute(folderIn, ec);
  if (ec) out.folder = folderIn;
  if (!dbfs::is_directory(out.folder, ec)) {
    out.error = "not a folder";
    return out;
  }
  const dbfs::path parent = out.folder.parent_path();
  if (!parent.empty() && parent != out.folder) {
    out.entries.push_back({Entry::Kind::Up,
                           parent.filename().empty() ? parent.string() : parent.filename().string(), parent});
  }
  std::vector<Entry> folders, files;
  std::error_code walkEc;
  dbfs::directory_iterator it(out.folder, walkEc), end;
  if (walkEc) {
    out.error = walkEc.message();
    return out;
  }
  for (; it != end; it.increment(walkEc)) {
    if (walkEc) break;
    const dbfs::path entry = it->path();
    const std::string name = entry.filename().string();
    if (name.empty() || name[0] == '.') continue;   // hidden, and "." / ".."
    std::error_code kindEc;
    if (it->is_directory(kindEc)) {
      folders.push_back({Entry::Kind::Folder, name, entry});
    } else if (it->is_regular_file(kindEc) && (!playable || playable(entry))) {
      files.push_back({Entry::Kind::File, name, entry});
    }
  }
  // Case-insensitive, so a folder of episodes reads the way it does
  // everywhere else rather than putting every capital letter first. Ties
  // (two names differing only in case) keep a fixed order.
  const auto byName = [](const Entry& a, const Entry& b) {
    const std::string la = lowered(a.name), lb = lowered(b.name);
    return la != lb ? la < lb : a.name < b.name;
  };
  std::sort(folders.begin(), folders.end(), byName);
  std::sort(files.begin(), files.end(), byName);
  out.entries.insert(out.entries.end(), folders.begin(), folders.end());
  out.entries.insert(out.entries.end(), files.begin(), files.end());
  return out;
}

// The entries the typed text leaves, by index into listing.entries, in order.
// Every word of `typed` must be in the name; Up always stays.
inline std::vector<int> matches(const Listing& listing, const std::string& typed) {
  std::vector<std::string> words;
  {
    std::string word;
    for (char c : lowered(typed)) {
      if (c == ' ') {
        if (!word.empty()) words.push_back(word);
        word.clear();
      } else {
        word += c;
      }
    }
    if (!word.empty()) words.push_back(word);
  }
  std::vector<int> out;
  for (std::size_t i = 0; i < listing.entries.size(); ++i) {
    const Entry& e = listing.entries[i];
    bool keep = e.kind == Entry::Kind::Up || words.empty();
    if (!keep) {
      const std::string name = lowered(e.name);
      keep = std::all_of(words.begin(), words.end(),
                         [&](const std::string& w) { return name.find(w) != std::string::npos; });
    }
    if (keep) out.push_back(static_cast<int>(i));
  }
  return out;
}

}  // namespace deckboy::core::browse
