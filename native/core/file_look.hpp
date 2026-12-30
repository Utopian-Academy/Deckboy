// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// ============================================================================
// file_look.hpp -- asking a drive something when it may never answer.
//
// WHY THIS EXISTS. "Is this file there?" is one system call, and on a network
// drive that dropped out that call does not fail: it waits, for a minute or
// for good. Made from the main thread it takes the whole desk with it, on air.
// So the question goes to a thread of its own, the caller gets the last answer
// it had, and a drive that says nothing for kPatience seconds is Silent.
//
// ONE THREAD A DRIVE. All that is asked of a drive goes in one round, and while
// a round is out no other starts: a folder of two hundred clips on a dead share
// costs one stuck thread and not two hundred. The thread is detached. When the
// drive comes back it finishes its round, and the answers are used.
// ============================================================================

#pragma once

#include <algorithm>
#include <chrono>
#include <cstdint>
#include "fs.hpp"
#include <functional>
#include <future>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

namespace deckboy::core {

// Runs `work` on a thread nobody has to wait for. std::async's future blocks in
// its destructor until the work is done; this one can be let go of. What `work`
// uses must be its own (captured by value, or shared).
template <class Work>
auto runDetached(Work work) -> std::future<decltype(work())> {
  using Result = decltype(work());
  auto promise = std::make_shared<std::promise<Result>>();
  auto future = promise->get_future();
  std::thread([promise, work = std::move(work)]() mutable {
    try {
      promise->set_value(work());
    } catch (...) {
      try { promise->set_exception(std::current_exception()); } catch (...) {}
    }
  }).detach();
  return future;
}

class FileLook {
 public:
  enum class Answer { Waiting, There, Gone, Silent };
  struct Found {
    bool there = false;
    std::uint64_t free = 0;   // on the drive the path is on, or would be on; 0 when it would not say
  };
  using Ask = std::function<Found(const std::string&)>;

  static constexpr double kPatience = 2.0;   // seconds without a word before a drive is Silent
  static constexpr double kFresh = 2.0;      // how old an answer may be before it is asked again

  explicit FileLook(Ask ask = askDrive) : ask_(std::move(ask)) {}

  // Never waits. `now` is a steady clock in seconds. Waiting only until the
  // first answer; after that the last one stands while a new one is fetched.
  Answer look(const std::string& path, double now) {
    if (path.empty()) return Answer::Gone;
    Drive& drive = drives_[driveOf(path)];
    collect(drive);
    const auto known = known_.find(path);
    if (known == known_.end() || now - known->second.at > kFresh) drive.wanted.insert(path);
    if (!drive.round && !drive.wanted.empty()) start(drive, now);
    if (drive.round && now - drive.since > kPatience) return Answer::Silent;
    if (known == known_.end()) return Answer::Waiting;
    return known->second.found.there ? Answer::There : Answer::Gone;
  }

  // For the moments that need today's answer, like a TAKE or a check the operator
  // asked for: asks again and waits for it, never longer than `patience`
  // seconds in all, and not at all on a drive that is already Silent. look()
  // then has what came.
  void refresh(const std::vector<std::string>& paths, double now, double patience) {
    const auto began = std::chrono::steady_clock::now();
    auto passed = [&began]() { return std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count(); };
    std::set<std::string> drives;
    for (const auto& path : paths) {
      if (path.empty()) continue;
      const std::string name = driveOf(path);
      Drive& drive = drives_[name];
      collect(drive);
      drive.wanted.insert(path);
      drives.insert(name);
    }
    for (const auto& name : drives) {
      Drive& drive = drives_[name];
      while (drive.round || !drive.wanted.empty()) {
        if (!drive.round) start(drive, now + passed());
        if (now + passed() - drive.since > kPatience || passed() >= patience) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        collect(drive);
      }
    }
  }

  // The room on the path's drive, as of the last answer; 0 while not known.
  std::uint64_t room(const std::string& path, double now) {
    if (look(path, now) == Answer::Silent) return 0;
    const auto known = known_.find(path);
    return known == known_.end() ? 0 : known->second.found.free;
  }

  // The part of a path that is one drive or share: "Z:" or "//server/share",
  // and elsewhere the first folders, which is where drives are put
  // (/Volumes/Show, /media/me/Show, /mnt/show).
  static std::string driveOf(const std::string& path) {
    std::string p = path;
    std::replace(p.begin(), p.end(), '\\', '/');
    if (p.size() > 1 && p[1] == ':') return p.substr(0, 2);
    const bool share = p.rfind("//", 0) == 0;
    std::size_t at = share ? 1 : 0;
    const int parts = share ? 2 : 3;
    for (int i = 0; i < parts && at != std::string::npos; ++i) at = p.find('/', at + 1);
    return at == std::string::npos ? p.substr(0, p.find_last_of('/')) : p.substr(0, at);
  }

  static Found askDrive(const std::string& path) {
    Found found;
    std::error_code ec;
    dbfs::path at(path);
    found.there = dbfs::exists(at, ec);
    // A folder that has yet to be made: the nearest one above it says.
    while (!dbfs::exists(at, ec) && at.has_parent_path() && at != at.parent_path()) at = at.parent_path();
    const auto space = dbfs::space(at, ec);
    if (!ec) found.free = space.available;
    return found;
  }

 private:
  struct Round {
    std::mutex mutex;
    bool done = false;
    std::vector<std::pair<std::string, Found>> found;
  };
  struct Drive {
    std::shared_ptr<Round> round;   // out at the moment, if any
    double since = 0.0;
    std::set<std::string> wanted;   // for the next one
  };
  struct Known {
    Found found;
    double at = 0.0;
  };

  void collect(Drive& drive) {
    if (!drive.round) return;
    std::lock_guard<std::mutex> lock(drive.round->mutex);
    if (!drive.round->done) return;
    if (known_.size() > 8192) known_.clear();
    for (auto& [path, found] : drive.round->found) known_[path] = Known {found, drive.since};
    // The lock_guard holds the mutex inside *round: keep it alive to the end.
    finished_ = std::exchange(drive.round, nullptr);
  }

  void start(Drive& drive, double now) {
    drive.round = std::make_shared<Round>();
    drive.since = now;
    std::vector<std::string> paths(drive.wanted.begin(), drive.wanted.end());
    drive.wanted.clear();
    std::thread([round = drive.round, paths = std::move(paths), ask = ask_]() {
      std::vector<std::pair<std::string, Found>> found;
      for (const auto& path : paths) {
        try {
          found.emplace_back(path, ask(path));
        } catch (...) {
          found.emplace_back(path, Found {});
        }
      }
      std::lock_guard<std::mutex> lock(round->mutex);
      round->found = std::move(found);
      round->done = true;
    }).detach();
  }

  Ask ask_;
  std::map<std::string, Drive> drives_;
  std::map<std::string, Known> known_;
  std::shared_ptr<Round> finished_;
};

}  // namespace deckboy::core
