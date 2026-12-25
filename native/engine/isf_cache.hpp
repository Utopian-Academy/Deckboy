// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
#pragma once
// The cache owns publication, not parsing/compilation. Slow work is outside
// its lock, so the ticket names exactly the pending revision that may publish.
#include "isf.hpp"
#include <map>
#include <mutex>
#include <utility>

namespace deckboy::isf::detail {
class ShaderCache {
  struct Pending { std::size_t users = 0; std::uint64_t published = 0; };
  struct Entry {
    std::string stamp;
    std::shared_ptr<const Shader> shader;
    std::uint64_t used = 0, order = 0;
    std::size_t imageBytes = 0;
  };
 public:
  explicit ShaderCache(std::size_t imageBudget = 128u * 1024u * 1024u, std::size_t maxEntries = 64)
    : imageBudget_(imageBudget), maxEntries_(maxEntries) {}
  ShaderCache(const ShaderCache&) = delete;
  ShaderCache& operator=(const ShaderCache&) = delete;
  // C++17 guaranteed return-value elision: tickets cannot be copied or moved,
  // and an exception during the load will release its pending record.
  class Ticket {
   public:
    ~Ticket() { if (owner_) owner_->abandon(*this); }
    Ticket(const Ticket&) = delete;
    Ticket& operator=(const Ticket&) = delete;
    std::shared_ptr<const Shader> cachedShader() const { return cached_; }
   private:
    friend class ShaderCache;
    explicit Ticket(std::shared_ptr<const Shader> shader) : cached_(std::move(shader)) {}
    Ticket(ShaderCache* owner, std::string path, std::string stamp, std::shared_ptr<Pending> pending, std::uint64_t order)
      : owner_(owner), path_(std::move(path)), stamp_(std::move(stamp)), pending_(std::move(pending)), order_(order) {}
    ShaderCache* owner_ = nullptr;
    std::string path_, stamp_;
    std::shared_ptr<Pending> pending_;
    std::uint64_t order_ = 0;
    std::shared_ptr<const Shader> cached_;
  };

  Ticket begin(const std::string& path, const std::string& stamp) {
    std::lock_guard<std::mutex> hold(lock_);
    auto it = entries_.find(path);
    if (it != entries_.end() && it->second.stamp == stamp) {
      it->second.used = ++used_;
      auto cached = it->second.shader;  // keep this hit through trimming
      trimLocked();
      return Ticket(std::move(cached));
    }
    // Copy strings only on a miss, and before taking ownership of a pending
    // record, so the ordinary per-frame cache hit allocates nothing here.
    std::string ticketPath(path), ticketStamp(stamp);
    auto& pending = pending_[path];
    if (!pending) pending = std::make_shared<Pending>();
    ++pending->users;
    return Ticket(this, std::move(ticketPath), std::move(ticketStamp), pending, ++order_);
  }

  std::shared_ptr<const Shader> finish(Ticket& ticket, std::shared_ptr<Shader> shader) {
    std::lock_guard<std::mutex> hold(lock_);
    if (!shader || ticket.owner_ != this) return ticket.cached_;
    // A forget detaches the pending record. In-flight frames can still use
    // their own immutable shader, but must not publish it after a reload.
    const auto pending = pending_.find(ticket.path_);
    const bool current = ticket.owner_ == this && pending != pending_.end() && pending->second == ticket.pending_;
    auto it = entries_.find(ticket.path_);
    std::shared_ptr<const Shader> result = shader;
    const bool sameStamp = current && it != entries_.end() && it->second.stamp == ticket.stamp_;
    if (sameStamp && (it->second.shader->ok() || !shader->ok())) {
      // Concurrent loads of identical input use one published ID. A success
      // also wins over a concurrent transient failure for that same stamp.
      it->second.used = ++used_;
      result = it->second.shader;
    } else {
      shader->id = nextId_++;
      if (current && (sameStamp || ticket.order_ >= ticket.pending_->published) &&
          (it == entries_.end() || sameStamp || it->second.order <= ticket.order_)) {
        // A different newer stamp already committed by another load must
        // not be replaced by the older slow compile finishing afterwards.
        const std::size_t previousBytes = it == entries_.end() ? 0 : it->second.imageBytes;
        const std::size_t bytes = imageBytes(*shader);
        entries_.insert_or_assign(ticket.path_, Entry {ticket.stamp_, shader, ++used_, ticket.order_, bytes});
        imageBytes_ = imageBytes_ - previousBytes + bytes;
        if (ticket.pending_->published < ticket.order_) ticket.pending_->published = ticket.order_;
      }
    }
    releaseLocked(ticket);
    trimLocked();
    return result;
  }

  void forget(const std::string& path) {
    std::lock_guard<std::mutex> hold(lock_);
    if (auto it = entries_.find(path); it != entries_.end()) {
      imageBytes_ -= it->second.imageBytes;
      entries_.erase(it);
    }
    pending_.erase(path);
  }
  void clear() {
    std::lock_guard<std::mutex> hold(lock_);
    entries_.clear();
    pending_.clear();
    imageBytes_ = 0;
  }

 private:
  std::mutex lock_;
  std::map<std::string, Entry> entries_;
  std::map<std::string, std::shared_ptr<Pending>> pending_;
  std::uint64_t nextId_ = 1, used_ = 0, order_ = 0;
  std::size_t imageBudget_, maxEntries_;
  std::size_t imageBytes_ = 0;

  void releaseLocked(Ticket& ticket) {
    if (ticket.owner_ != this || !ticket.pending_) return;
    const auto it = pending_.find(ticket.path_);
    if (--ticket.pending_->users == 0 && it != pending_.end() && it->second == ticket.pending_) pending_.erase(it);
    ticket.pending_.reset();
    ticket.owner_ = nullptr;
  }
  void abandon(Ticket& ticket) {
    std::lock_guard<std::mutex> hold(lock_);
    releaseLocked(ticket);
  }
  static std::size_t imageBytes(const Shader& sh) {
    std::size_t result = 0;
    for (const auto& image : sh.imported) result += image.rgba.size();
    return result;
  }
  void trimLocked() {
    // O(1) on an ordinary cache hit: only walk entries if an idle cache
    // resource budget is actually exceeded. Live frames remain pinned.
    while (imageBytes_ > imageBudget_ || entries_.size() > maxEntries_) {
      const bool countExceeded = entries_.size() > maxEntries_;
      auto oldest = entries_.end();
      for (auto it = entries_.begin(); it != entries_.end(); ++it) {
        if ((countExceeded || it->second.imageBytes) && it->second.shader.use_count() == 1 &&
            (oldest == entries_.end() || it->second.used < oldest->second.used)) oldest = it;
      }
      if (oldest == entries_.end()) break;
      imageBytes_ -= oldest->second.imageBytes;
      entries_.erase(oldest);
    }
  }
};
// Device-side compiled programs own native pipelines and constant buffers.
// Caller marks active slots, and releases only the selected inactive program.
// Called on new revisions or a slot release, not every shader dispatch.
inline constexpr std::size_t kProgramCacheLimit = 32;
template<class Programs, class IsActive, class Release>
void trimInactivePrograms(Programs& programs, std::uint64_t keep, IsActive active, Release release,
                          std::size_t limit = kProgramCacheLimit) {
  while (programs.size() > limit) {
    auto oldest = programs.end();
    for (auto it = programs.begin(); it != programs.end(); ++it) {
      if (it->first == keep || active(it->first)) continue;
      if (oldest == programs.end() || it->second.used < oldest->second.used) oldest = it;
    }
    if (oldest == programs.end()) break;  // active slots can exceed the idle limit
    release(oldest->second);
    programs.erase(oldest);
  }
}

}  // namespace deckboy::isf::detail
