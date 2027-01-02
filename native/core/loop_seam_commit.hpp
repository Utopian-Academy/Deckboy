// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <optional>

namespace deckboy::core::loop_seam {
enum class Stream { Video, Audio };

// A whole-cue worker claims a pass BEFORE seeking or staging its first
// frame/sample. DEVAMP uses the same lock: if either decoder has committed
// the next pass, let the other reach that same safe seam, not an independent
// cut. No IO under this lock; frame/sample queue sizes remain unchanged.
class CommitFence {
public:
  void reset(std::optional<std::uint64_t> exitAt = {}) {
    std::lock_guard lock(mutex_);
    committed_ = {};
    exitAt_ = exitAt;
    failed_.store(false, std::memory_order_release);
    armed_.store(exitAt_.has_value(), std::memory_order_release);
  }
  bool claim(Stream stream, std::uint64_t nextPass) {
    std::lock_guard lock(mutex_);
    auto& previous = committed_[static_cast<std::size_t>(stream)];
    if (failed_.load(std::memory_order_acquire) || nextPass == 0 || nextPass - 1 != previous ||
        (exitAt_ && nextPass > *exitAt_)) return false;
    previous = nextPass;
    return true;
  }
  // Before DEVAMP, a finite repeat count also bounds worker reservations.
  // After DEVAMP, a live count edit cannot revoke its committed pass.
  void setLimit(std::optional<std::uint64_t> lastPass) {
    std::lock_guard lock(mutex_);
    if (!armed_.load(std::memory_order_relaxed)) exitAt_ = lastPass;
  }
  std::uint64_t armExit(std::uint64_t displayedPass) {
    std::lock_guard lock(mutex_);
    if (!armed_.load(std::memory_order_relaxed)) {
      exitAt_ = std::max({displayedPass, committed_[0], committed_[1]});
      armed_.store(true, std::memory_order_release);
    }
    return *exitAt_;
  }
  std::uint64_t committedPass() const {
    std::lock_guard lock(mutex_);
    return std::max(committed_[0], committed_[1]);
  }
  bool armed() const { return armed_.load(std::memory_order_acquire); }
  // A reservation was made before a seek which failed. Do not retract it
  // while the operator/other decoder might already rely on it; stop new
  // reservations and let the transport's existing reopen fallback take over.
  void fail() { std::lock_guard lock(mutex_); failed_.store(true, std::memory_order_release); }
  bool failed() const { return failed_.load(std::memory_order_acquire); }
private:
  mutable std::mutex mutex_;
  std::array<std::uint64_t,2> committed_{};
  std::optional<std::uint64_t> exitAt_;
  std::atomic<bool> armed_{false}, failed_{false};
};
}
