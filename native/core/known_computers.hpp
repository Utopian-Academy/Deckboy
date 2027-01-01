// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// WHICH OTHER COMPUTERS A SHOW MAY MAKE THIS ONE CALL.
//
// Windows signs in to whatever computer a path like \\server\share names, and
// opening a show looks for its files at once. That should be a person's choice
// the first time.
//
// So a path on a computer this desk doesn't know is HELD while a show is read:
// a mark goes between its first two slashes. That makes it a folder that isn't
// there, on this computer's own drive, whichever part of Deckboy picks it up.
// It reads the same on screen, and it is written back as it was when the show
// is saved. The desk asks the person who opened the show; a show that started
// by itself plays without those files and says that they wait.
//
// Known without a question: this computer, the one the show itself is on, the
// computers behind this one's network drives, the ones a show saved here uses
// (somebody at this desk put them there), and the ones allowed before. The
// answers stay on this computer, never in the show.
//
// Only Windows reads such paths, so only Windows holds them. The checks turn it
// on elsewhere with DECKBOY_TEST_ASK_COMPUTERS, which also names the computers
// that count as network drives.

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <mutex>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "core/atomic_file.hpp"
#include "core/fs.hpp"

namespace deckboy::computers {

// Three characters with no width: nothing on screen changes, and no file name
// anybody types has them in a row.
inline constexpr const char* kHeld = "\xE2\x81\xA0\xE2\x81\xA3\xE2\x81\xA0";
inline constexpr std::size_t kHeldBytes = 9;

inline bool isSlash(char c) { return c == '/' || c == '\\'; }

inline std::string lower(std::string text) {
  for (char& c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return text;
}

// Every place in `text` where a path to another computer starts: `cut` is just
// after the first of its slashes, `name` the computer in small letters.
struct Found {
  std::size_t cut = 0;
  std::string name;
};

inline std::vector<Found> computersIn(const std::string& text) {
  // What is taken off the front of a path by whoever opens it. After any other
  // word and a colon, // starts an address (https://, ndi://) or is chance (a
  // plugin's settings are text that may start with it); two backslashes never are.
  static const std::set<std::string> kOpeners {
    "", "file", "isf", "concat", "concatf", "cache", "async", "crypto", "subfile", "tee", "hls"};
  std::vector<Found> found;
  const std::size_t size = text.size();
  const auto wordEnd = [&](std::size_t from) {
    while (from < size && !isSlash(text[from]) && static_cast<unsigned char>(text[from]) > 0x20 &&
           !std::strchr("\"'<>|", text[from])) ++from;
    return from;
  };
  for (std::size_t i = 0; i < size;) {
    if (!isSlash(text[i])) { ++i; continue; }
    std::size_t start = i;
    std::size_t end = i;
    while (end < size && isSlash(text[end])) ++end;
    i = end;
    const char before = start > 0 ? text[start - 1] : '\0';
    // \??\ is Windows' own spelling of \\?\ .
    const bool native = end - start == 1 && text.compare(end, 2, "??") == 0 && end + 2 < size && isSlash(text[end + 2]);
    if (end - start < 2 && !native) continue;
    if (before == ':') {
      std::size_t w = start - 1;
      while (w > 0 && (std::isalnum(static_cast<unsigned char>(text[w - 1])) || (text[w - 1] != '\0' && std::strchr("+-._", text[w - 1])))) --w;
      const std::string word = lower(text.substr(w, start - 1 - w));
      if (word.size() == 1 && std::isalpha(static_cast<unsigned char>(word[0]))) continue;   // C:\\folder
      const std::string opener = word.substr(word.rfind('+') + 1);   // crypto+file: opens as file: does
      const bool address = text[start] == '/' && text[start + 1] == '/';
      if (address && opener == "file") {
        // file://server/share, but file:///C:/folder and file://C:/folder are here.
        if (end - start == 3) continue;
        if (end - start == 2 && end + 1 < size && text[end + 1] == ':') continue;
      } else if (address && !kOpeners.count(opener)) {
        start += 2;
        if (end - start < 2) continue;
      }
    } else if (before != '\0' && static_cast<unsigned char>(before) > 0x20 && !std::strchr("\"'`|=,;(<>[{&", before)) {
      continue;   // a doubled slash inside a path
    }
    std::size_t nameAt = end;
    if (native || (end < size && (text[end] == '?' || text[end] == '.') && end + 1 < size && isSlash(text[end + 1]))) {
      // \\?\C:\folder is here, \\?\UNC\server\share is not, and neither is
      // anything else that spelling can reach, bar a pipe.
      nameAt = end + (native ? 3 : 2);
      if (nameAt + 1 < size && text[nameAt + 1] == ':') continue;
      const std::string kind = lower(text.substr(nameAt, wordEnd(nameAt) - nameAt));
      if (kind == "pipe") continue;
      if (kind == "unc" && nameAt + 3 < size) {
        nameAt += 3;
        while (nameAt < size && isSlash(text[nameAt])) ++nameAt;
      }
    }
    const std::size_t nameEnd = wordEnd(nameAt);
    if (nameEnd == nameAt) continue;
    // "// a comment" and a bare "//word" are not paths; "\\server" may be.
    if (text[start] == '/' && text[end - 1] == '/' && (nameEnd >= size || !isSlash(text[nameEnd]))) continue;
    found.push_back({start + 1, lower(text.substr(nameAt, nameEnd - nameAt))});
  }
  return found;
}

inline bool isHeld(const std::string& text) { return text.find(kHeld) != std::string::npos; }

// The computer named after a mark at `at`.
inline std::string nameAfterMark(const std::string& text, std::size_t at) {
  std::string plain = text.substr(at + kHeldBytes);
  // As it was found: with its first slash back in front of it.
  const auto found = computersIn(std::string(1, at > 0 ? text[at - 1] : '\\') + plain);
  return found.empty() ? std::string() : found.front().name;
}

class Known {
 public:
  static Known& get() {
    static Known known;
    return known;
  }

  // The desk's own list, read once at the start. `openedBefore`: the shows this
  // computer had open before there was a list, whose computers it already knows.
  // `alsoKnown`: this computer's own name and its network drives
  // (platform/network_drives.hpp). True: there was no list yet, so this is the
  // first start of a Deckboy that keeps one.
  bool start(const dbfs::path& file, const std::vector<std::string>& openedBefore,
             std::function<bool(const std::string&)> alsoKnown = {}) {
    std::lock_guard<std::mutex> lock(mutex_);
    file_ = file;
    alsoKnown_ = std::move(alsoKnown);
    allowed_.clear();
    refused_.clear();
    openedBefore_.clear();
#if defined(_WIN32)
    on_ = true;
#endif
    if (const char* test = std::getenv("DECKBOY_TEST_ASK_COMPUTERS")) {
      on_ = true;
      testDrives_ = std::string(1, ',').append(lower(test)).append(1, ',');
    }
    if (!on_) return false;
    std::ifstream in(file_, std::ios::binary);
    if (!in) {
      for (const std::string& show : openedBefore) if (!show.empty()) openedBefore_.insert(show);
      write();
      return true;
    }
    std::string line;
    while (std::getline(in, line)) {
      if (!line.empty() && line.back() == '\r') line.pop_back();
      const std::size_t tab = line.find('\t');
      if (tab == std::string::npos) continue;
      const std::string kind = line.substr(0, tab);
      const std::string rest = line.substr(tab + 1);
      const std::size_t next = rest.find('\t');
      if (kind == "allowed") allowed_.insert(rest);
      else if (kind == "opened") openedBefore_.insert(rest);
      else if (kind == "refused" && next != std::string::npos) refused_.insert({rest.substr(next + 1), rest.substr(0, next)});
    }
    return false;
  }

  bool on() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return on_;
  }

  bool knows(const std::string& name) const {
    std::lock_guard<std::mutex> lock(mutex_);
    return knowsLocked(name);
  }

  bool refused(const std::string& show, const std::string& name) const {
    std::lock_guard<std::mutex> lock(mutex_);
    return refused_.count({show, name}) != 0;
  }

  void allow(const std::vector<std::string>& names) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!on_) return;
    bool changed = false;
    for (const std::string& name : names) {
      changed |= allowed_.insert(name).second;
      for (auto at = refused_.begin(); at != refused_.end();) {
        if (at->second == name) { at = refused_.erase(at); changed = true; } else ++at;
      }
    }
    if (changed) write();
  }

  void refuse(const std::string& show, const std::vector<std::string>& names) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!on_) return;
    bool changed = false;
    for (const std::string& name : names) changed |= refused_.insert({show, name}).second;
    if (changed) write();
  }

  // Allowed before, no longer: the next show that names it asks.
  bool forget(const std::string& name) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (allowed_.erase(name) == 0) return false;
    write();
    return true;
  }

  std::vector<std::string> allowedNames() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return {allowed_.begin(), allowed_.end()};
  }

  // Before a show's lines are read. The computer the show is on was asked for
  // it a moment ago, and the show this desk had open last week is known whole.
  void opening(const std::string& show) {
    std::lock_guard<std::mutex> lock(mutex_);
    showsOwn_.clear();
    if (!on_) return;
    for (const Found& f : computersIn(show)) showsOwn_.insert(f.name);
    takeAll_ = openedBefore_.erase(show) != 0;
    if (takeAll_) write();
  }

  // One field of a show as it is read: the paths this desk may not follow yet
  // are held, and the computers they name added to `held`.
  void hold(std::string& field, std::vector<std::string>& held) {
    if (field.size() < 3) return;
    std::lock_guard<std::mutex> lock(mutex_);
    if (!on_) return;
    if (isHeld(field)) field = released(field);   // the marks are ours to make
    auto found = computersIn(field);
    bool learned = false;
    for (auto at = found.rbegin(); at != found.rend(); ++at) {
      if (knowsLocked(at->name)) continue;
      if (takeAll_) { learned |= allowed_.insert(at->name).second; continue; }
      field.insert(at->cut, kHeld);
      if (std::find(held.begin(), held.end(), at->name) == held.end()) held.push_back(at->name);
    }
    if (learned) write();
  }

  // The marks out again: all of them for a file, or the known computers' only.
  static std::string released(std::string text) {
    for (std::size_t at = 0; (at = text.find(kHeld, at)) != std::string::npos;) text.erase(at, kHeldBytes);
    return text;
  }
  void releaseKnown(std::string& text) const {
    for (std::size_t at = 0; (at = text.find(kHeld, at)) != std::string::npos;) {
      if (knows(nameAfterMark(text, at))) text.erase(at, kHeldBytes);
      else at += kHeldBytes;
    }
  }

  // A show saved here: the computers it uses, as opposed to holds, were put in
  // it at this desk, so they are known from now on.
  void savedHere(const std::vector<std::string>& fields) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!on_) return;
    bool changed = false;
    for (const std::string& field : fields) {
      for (const Found& f : computersIn(field)) {
        if (!knowsLocked(f.name)) changed |= allowed_.insert(f.name).second;
      }
    }
    if (changed) write();
  }

 private:
  bool knowsLocked(const std::string& name) const {
    if (allowed_.count(name) || showsOwn_.count(name)) return true;
    if (name == "localhost" || name == "127.0.0.1") return true;
    if (testDrives_.find(std::string(1, ',').append(name).append(1, ',')) != std::string::npos) return true;
    return alsoKnown_ && alsoKnown_(name);
  }

  void write() const {
    std::string text;
    for (const std::string& name : allowed_) text += "allowed\t" + name + "\n";
    for (const auto& [show, name] : refused_) text += "refused\t" + name + "\t" + show + "\n";
    for (const std::string& show : openedBefore_) text += "opened\t" + show + "\n";
    if (text.empty()) text = "# computers shows may look for files on\n";
    (void) deckboy::core::replaceFileAtomically(file_, text);
  }

  mutable std::mutex mutex_;
  bool on_ = false;
  bool takeAll_ = false;
  dbfs::path file_;
  std::string testDrives_;
  std::function<bool(const std::string&)> alsoKnown_;
  std::set<std::string> allowed_;
  std::set<std::string> showsOwn_;
  std::set<std::string> openedBefore_;
  std::set<std::pair<std::string, std::string>> refused_;   // show, computer
};

}  // namespace deckboy::computers
