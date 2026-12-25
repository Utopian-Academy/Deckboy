// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "core/render_budget.hpp"

namespace deckboy::gpu::timing {

enum class PassKind : std::size_t { Effects, Source, Transition, Count };
struct Tag {
  PassKind kind = PassKind::Effects;
  int slot = 0, width = 0, height = 0;
};

enum class QueryState { Pending, Ready, Invalid };
struct QueryResult {
  QueryState state = QueryState::Pending;
  std::uint64_t first = 0, last = 0, frequency = 0;   // ticks and Hz, NOT CPU ticks
  bool disjoint = false;
};
inline std::optional<double> milliseconds(const QueryResult& q) {
  if (q.state != QueryState::Ready || q.disjoint || q.frequency == 0 || q.last < q.first) return std::nullopt;
  return static_cast<double>(q.last - q.first) * 1000.0 / static_cast<double>(q.frequency);
}

struct PassStats {
  budget::Distribution ms;
  Tag latest;
};
struct Snapshot {
  bool enabled = false, supported = false;
  std::uint64_t accepted = 0, dropped = 0, invalid = 0;
  std::array<PassStats, static_cast<std::size_t>(PassKind::Count)> passes {};
};

// Backend contract: begin(index), end(index), poll(index), reset(). Poll is
// nonblocking, never flushes or waits. Query slots are NOT reused until the
// previous result is done, even after a failed draw. No allocations or sorts
// in this generic ring's per-pass path. Caller confines it to the render thread.
template<class Backend, std::size_t Depth = 8> class Ring {
  static_assert(Depth > 0);
 public:
  explicit Ring() = default;
  Ring(const Ring&) = delete;
  Ring& operator=(const Ring&) = delete;
  Backend& backend() { return backend_; }
  void setEnabled(bool on) { enabled_ = on; }

  class Scope {
   public:
    Scope(Ring& ring, Tag tag, bool measure = true) : ring_(ring), slot_(measure ? ring.start(tag) : Depth) {}
    ~Scope() { if (slot_ < Depth) ring_.finish(slot_, success_); }
    Scope(const Scope&) = delete;
    Scope& operator=(const Scope&) = delete;
    void complete() { success_ = true; }
   private:
    Ring& ring_;
    std::size_t slot_ = Depth;
    bool success_ = false;
  };

  void poll() {
    for (std::size_t i = 0; i < Depth; ++i) {
      auto& s = slots_[i];
      if (!s.pending) continue;
      const QueryResult q = backend_.poll(i);
      if (q.state == QueryState::Pending) continue;
      s.pending = false;
      const auto ms = milliseconds(q);
      if (!s.success || !ms) {
        ++invalid_;
        continue;
      }
      const auto k = static_cast<std::size_t>(s.tag.kind);
      if (k >= history_.size() || !history_[k].push(*ms)) {
        ++invalid_;
        continue;
      }
      latest_[k] = s.tag;
      ++accepted_;
    }
  }

  Snapshot snapshot(bool supported = true) {
    if (enabled_ && supported) poll();
    return cachedSnapshot(supported);
  }
  Snapshot cachedSnapshot(bool supported = true) const {
    Snapshot s;
    s.enabled = enabled_;
    s.supported = supported;
    s.accepted = accepted_;
    s.dropped = dropped_;
    s.invalid = invalid_;
    for (std::size_t i = 0; i < history_.size(); ++i) s.passes[i] = {history_[i].summarize(), latest_[i]};
    return s;
  }

  void reset() {
    // A render-context teardown only, with no Scope alive; outstanding query
    // handles can be released without synchronously waiting for their result.
    backend_.reset();
    slots_ = {};
    history_ = {};
    latest_ = {};
    next_ = 0;
    active_ = false;
    accepted_ = dropped_ = invalid_ = 0;
  }
 private:
  struct Slot { Tag tag; bool pending = false, success = false; };

  std::size_t start(Tag tag) {
    if (!enabled_) return Depth;
    if (active_) { ++dropped_; return Depth; }   // no overlapping disjoint queries
    poll();
    for (std::size_t n = 0; n < Depth; ++n) {
      const std::size_t i = (next_ + n) % Depth;
      if (slots_[i].pending) continue;
      if (!backend_.begin(i)) { ++invalid_; return Depth; }
      slots_[i].tag = tag;
      active_ = true;
      next_ = (i + 1) % Depth;
      return i;
    }
    ++dropped_;
    return Depth;
  }
  void finish(std::size_t slot, bool success) {
    backend_.end(slot);
    slots_[slot].success = success;
    slots_[slot].pending = true;
    active_ = false;
  }

  Backend backend_;
  std::array<Slot, Depth> slots_ {};
  std::array<budget::Window<120>, static_cast<std::size_t>(PassKind::Count)> history_ {};
  std::array<Tag, static_cast<std::size_t>(PassKind::Count)> latest_ {};
  std::size_t next_ = 0;
  bool enabled_ = false, active_ = false;
  std::uint64_t accepted_ = 0, dropped_ = 0, invalid_ = 0;
};

}  // namespace deckboy::gpu::timing
