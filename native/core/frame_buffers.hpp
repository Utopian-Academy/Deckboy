// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// The memory a recording's pictures are read back into, used again once the
// encoder has written them. A 4K picture is 25 to 33 MB that has never been
// touched, and making one where the picture is drawn costs a good part of a
// frame. So a worker makes them, several at once and before the last is out, and
// a worker gives back what a slow moment needed and nothing uses any more.
#pragma once

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <future>
#include <memory>
#include <utility>
#include <vector>

namespace deckboy::core {

class FrameBuffers {
 public:
  using Buffer = std::shared_ptr<std::vector<std::uint8_t>>;

  // One nobody holds, or null while none is ready. `keep`: how many there are
  // while all is well. `most`: how many there may be while an encoder is behind.
  Buffer get(std::size_t bytes, std::size_t keep, std::size_t most) {
    collect();
    std::size_t ofSize = 0, idle = 0;
    Buffer found;
    for (auto& one : all_) {
      if (one->size() != bytes) continue;
      ++ofSize;
      if (one.use_count() > 1) continue;
      ++idle;
      if (!found) found = one;
    }
    if (!working_.valid()) {
      if (ofSize == 0) {
        make(bytes, keep, takeIdle([&](const Buffer&) { return all_.size() > keep; }));
      } else if (idle < 4 && ofSize < most) {
        make(bytes, std::min<std::size_t>(8, most - ofSize), {});
      } else if (ofSize > keep && idle > keep) {
        std::size_t extra = std::min(ofSize, idle) - keep;
        std::vector<Buffer> back = takeIdle([&](const Buffer& one) {
          return one != found && one->size() == bytes && extra > 0 && extra-- > 0;
        }, found);
        make(bytes, 0, std::move(back));
      }
    }
    return found;
  }
  std::size_t count() const { return all_.size(); }
  void settle() {   // for a check: what the worker is at, finished
    if (working_.valid()) working_.wait();
    collect();
  }

 private:
  void collect() {
    if (!working_.valid() || working_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
    for (auto& one : working_.get()) all_.push_back(std::move(one));
  }
  // Out of the list, those that `wanted` picks among the ones nobody holds.
  template <typename Wanted>
  std::vector<Buffer> takeIdle(Wanted wanted, const Buffer& held = nullptr) {
    std::vector<Buffer> out;
    for (auto it = all_.begin(); it != all_.end();) {
      if (*it != held && it->use_count() == 1 && wanted(*it)) {
        out.push_back(std::move(*it));
        it = all_.erase(it);
      } else {
        ++it;
      }
    }
    return out;
  }
  void make(std::size_t bytes, std::size_t howMany, std::vector<Buffer> back) {
    if (howMany == 0 && back.empty()) return;
    working_ = std::async(std::launch::async, [bytes, howMany, back = std::move(back)]() mutable {
      back.clear();
      std::vector<Buffer> made;
      for (std::size_t i = 0; i < howMany; ++i) made.push_back(std::make_shared<std::vector<std::uint8_t>>(bytes));
      return made;
    });
  }

  std::vector<Buffer> all_;
  std::future<std::vector<Buffer>> working_;
};

}  // namespace deckboy::core
