// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <atomic>
#include <memory>
#include <mutex>
#include <utility>
namespace deckboy {
// One shared_ptr that a writer replaces while readers take copies of it: what
// std::atomic<std::shared_ptr<T>> is, which Apple's library doesn't have. The
// lock is held for a pointer's copy, and the old value is let go outside it.
template <class T>
class SharedSlot {
 public:
  SharedSlot() = default;
  SharedSlot(const SharedSlot&) = delete;
  SharedSlot& operator=(const SharedSlot&) = delete;
  std::shared_ptr<T> load(std::memory_order = std::memory_order_seq_cst) const {
    std::lock_guard<std::mutex> hold(mutex_);
    return value_;
  }
  void store(std::shared_ptr<T> next, std::memory_order = std::memory_order_seq_cst) {
    {
      std::lock_guard<std::mutex> hold(mutex_);
      value_.swap(next);
    }
    // `next` holds the old value here, and lets go of it unlocked.
  }

 private:
  mutable std::mutex mutex_;
  std::shared_ptr<T> value_;
};
}  // namespace deckboy
