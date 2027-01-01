// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Experimental RAM-only shot/effect-group bake staging. Not linked to live
// playback or project serialization. See docs/prototypes/shot-bake-cache.md.
#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>
#include "shared_slot.hpp"

namespace deckboy::core::shotbake {

using Digest = std::array<std::uint8_t, 32>;
enum class Domain { Cue, EffectGroup };
enum class Inputs { Deterministic, FrozenExternal, LiveExternal };
enum class Quality { ExactPixels, PreviewOnly };
enum class Use { PreferFresh, AlwaysLive, HoldStalePreview };
enum class Purpose { Preview, Program, Export };
enum class Result { Live, Fresh, StalePreview };

constexpr std::size_t maxBytes = 256u * 1024u * 1024u;
constexpr std::uint32_t maxFrames = 3600;
constexpr std::uint32_t maxDimension = 8192;
constexpr std::size_t maxIdBytes = 96;
constexpr std::size_t metadataCharge = 4096;

inline bool specified(const Digest& d) {
  return std::any_of(d.begin(), d.end(), [](auto v) { return v != 0; });
}
inline bool validId(const std::string& s) {
  return !s.empty() && s.size() <= maxIdBytes &&
         std::none_of(s.begin(), s.end(), [](unsigned char c) { return c < 32 || c == 127; });
}

// Caller-provided canonical fingerprints, NOT inferred from path, display ID,
// pointer address or an output slot. Equal keys compare every field (no hash
// collision shortcut). Frozen external inputs describe the exact captured
// input sequence; an un-frozen live dependency cannot enter the cache.
struct Key {
  std::string projectId;
  std::string cueUuid;              // Cue::id, not operator-facing Cue::cueId
  std::string effectGroupUuid;      // staged scope only; never a GO group edit
  Domain domain = Domain::Cue;
  Inputs inputs = Inputs::LiveExternal;
  Digest sourceContent{};
  Digest orderedEffects{};          // ordered child/effect graph and enabled state
  Digest parameterValues{};         // canonical typed values + automation/time mapping
  Digest masksAndAssets{};          // actual content of connected masks/auxiliary media
  Digest inputSequence{};           // frozen clips/audio/remote input snapshot, if used
  Digest renderer{};                // backend, renderer version, shader version, color pipeline
  std::int64_t firstFrame = 0;
  std::uint32_t frameCount = 0;
  std::uint32_t fpsNumerator = 0;
  std::uint32_t fpsDenominator = 0;
  std::uint32_t width = 0;
  std::uint32_t height = 0;
  std::uint32_t formatVersion = 1;  // v1: tightly packed RGBA8, caller fingerprints color pipeline
  bool operator==(const Key&) const = default;
};

inline std::optional<std::size_t> payloadBytes(const Key& k) {
  if (!validId(k.projectId) || !validId(k.cueUuid) ||
      (k.domain != Domain::Cue && k.domain != Domain::EffectGroup) ||
      (k.domain == Domain::Cue ? !k.effectGroupUuid.empty() : !validId(k.effectGroupUuid)) ||
      (k.inputs != Inputs::Deterministic && k.inputs != Inputs::FrozenExternal) ||
      !specified(k.sourceContent) || !specified(k.orderedEffects) ||
      !specified(k.parameterValues) || !specified(k.masksAndAssets) ||
      !specified(k.inputSequence) || !specified(k.renderer) ||
      k.firstFrame < 0 || k.frameCount == 0 || k.frameCount > maxFrames ||
      k.firstFrame > std::numeric_limits<std::int64_t>::max() - k.frameCount ||
      k.fpsNumerator == 0 || k.fpsNumerator > 1000000 ||
      k.fpsDenominator == 0 || k.fpsDenominator > 1000000 ||
      k.width == 0 || k.height == 0 || k.width > maxDimension || k.height > maxDimension ||
      k.formatVersion != 1) return std::nullopt;
  // Fixed upper bounds make the intermediate multiplication safe even on
  // a 32-bit target; use uint64_t before comparing to the budget.
  const auto count = static_cast<std::uint64_t>(k.width) * k.height * 4u * k.frameCount;
  if (count > maxBytes || count > std::numeric_limits<std::size_t>::max()) return std::nullopt;
  return static_cast<std::size_t>(count);
}

inline bool samePreviewScope(const Key& a, const Key& b) {
  return a.projectId == b.projectId && a.cueUuid == b.cueUuid &&
         a.effectGroupUuid == b.effectGroupUuid && a.domain == b.domain &&
         a.firstFrame == b.firstFrame && a.frameCount == b.frameCount &&
         a.fpsNumerator == b.fpsNumerator && a.fpsDenominator == b.fpsDenominator &&
         a.width == b.width && a.height == b.height && a.formatVersion == b.formatVersion;
}

class Budget {
  std::atomic<std::size_t> used_{0};
  const std::size_t cap_;
public:
  explicit Budget(std::size_t n) : cap_(std::min(n, maxBytes)) {}
  bool reserve(std::size_t n) noexcept {
    auto now = used_.load(std::memory_order_relaxed);
    for (;;) {
      if (n > cap_ || now > cap_ - n) return false;
      if (used_.compare_exchange_weak(now, now + n, std::memory_order_acq_rel)) return true;
    }
  }
  void release(std::size_t n) noexcept { used_.fetch_sub(n, std::memory_order_acq_rel); }
  std::size_t used() const noexcept { return used_.load(std::memory_order_acquire); }
  std::size_t cap() const noexcept { return cap_; }
};

class Lease {
  std::shared_ptr<Budget> owner_;
  std::size_t bytes_ = 0;
public:
  Lease() = default;
  Lease(std::shared_ptr<Budget> owner, std::size_t bytes)
      : owner_(std::move(owner)), bytes_(bytes) {}
  ~Lease() { reset(); }
  Lease(const Lease&) = delete;
  Lease& operator=(const Lease&) = delete;
  Lease(Lease&& other) noexcept
      : owner_(std::move(other.owner_)), bytes_(std::exchange(other.bytes_, 0)) {}
  Lease& operator=(Lease&& other) noexcept {
    if (this != &other) {
      reset();
      owner_ = std::move(other.owner_);
      bytes_ = std::exchange(other.bytes_, 0);
    }
    return *this;
  }
  void reset() noexcept {
    if (owner_) owner_->release(bytes_);
    owner_.reset();
    bytes_ = 0;
  }
  const Budget* owner() const noexcept { return owner_.get(); }
};

class Cache;
class Stage {
  friend class Cache;
  Key key_;
  Quality quality_;
  std::uint64_t generation_;
  Lease lease_;
  std::vector<std::uint8_t> pixels_;
  std::vector<std::uint8_t> filled_;
  std::size_t count_ = 0;
  const std::size_t stride_;
  Stage(Key key, Quality quality, std::uint64_t generation, Lease lease, std::size_t bytes)
      : key_(std::move(key)), quality_(quality), generation_(generation),
        lease_(std::move(lease)), pixels_(bytes),
        filled_(key_.frameCount, 0), stride_(bytes / key_.frameCount) {}
public:
  Stage(const Stage&) = delete;
  Stage& operator=(const Stage&) = delete;
  Stage(Stage&&) noexcept = default;
  Stage& operator=(Stage&&) = delete;
  // Single worker owns a Stage. No concurrent writes to one stage.
  bool put(std::uint32_t index, std::span<const std::uint8_t> frame) {
    if (!lease_.owner() || index >= filled_.size() || filled_[index] || frame.size() != stride_) return false;
    std::copy(frame.begin(), frame.end(), pixels_.begin() + static_cast<std::size_t>(index) * stride_);
    filled_[index] = 1;
    ++count_;
    return true;
  }
  std::uint64_t generation() const noexcept { return generation_; }
  bool complete() const noexcept { return lease_.owner() && count_ == filled_.size(); }
};

class Clip {
  friend class Cache;
  const Key key_;
  const Quality quality_;
  const Lease lease_;
  const std::vector<std::uint8_t> pixels_;
  const std::size_t stride_;
  Clip(Key key, Quality quality, Lease lease, std::vector<std::uint8_t> pixels, std::size_t stride)
      : key_(std::move(key)), quality_(quality), lease_(std::move(lease)),
        pixels_(std::move(pixels)), stride_(stride) {}
public:
  const Key& key() const noexcept { return key_; }
  Quality quality() const noexcept { return quality_; }
  // Span remains valid only while caller retains the immutable Clip lease.
  std::span<const std::uint8_t> frame(std::uint32_t index) const noexcept {
    if (index >= key_.frameCount) return {};
    return {pixels_.data() + static_cast<std::size_t>(index) * stride_, stride_};
  }
};

struct Read {
  Result result = Result::Live;
  std::shared_ptr<const Clip> clip;
};

class Cache {
  const std::shared_ptr<Budget> budget_;
  std::mutex control_;              // only explicit bake/edit/cancel/commit; read never takes it
  std::optional<Key> desired_;
  std::uint64_t generation_ = 0;
  struct State {
    std::optional<Key> desired;
    std::shared_ptr<const Clip> clip;
  };
  SharedSlot<const State> state_;
  std::shared_ptr<const Clip> currentClip() const noexcept {
    const auto snapshot = state_.load(std::memory_order_acquire);
    return snapshot ? snapshot->clip : std::shared_ptr<const Clip>{};
  }
  bool updateState(std::shared_ptr<const Clip> clip) noexcept {
    try {
      state_.store(std::make_shared<const State>(State{desired_, std::move(clip)}),
                   std::memory_order_release);
      return true;
    } catch (...) {
      // Metadata allocation failure: fail closed, no old cache may be used.
      desired_.reset();
      state_.store({}, std::memory_order_release);
      return false;
    }
  }
  bool advance() noexcept {
    if (generation_ == std::numeric_limits<std::uint64_t>::max()) {
      desired_.reset(); // exhausted token space fails closed, never wraps
      return false;
    }
    ++generation_;
    return true;
  }
public:
  explicit Cache(std::size_t maxResidentBytes) : budget_(std::make_shared<Budget>(maxResidentBytes)) {}
  Cache(const Cache&) = delete;
  Cache& operator=(const Cache&) = delete;

  // Explicit content edit or change to live input invalidates any in-flight
  // generation. Retain the previously published snapshot for explicit preview
  // compare only; read(expected) never substitutes it into program/export.
  void desire(const Key& key) {
    std::lock_guard lock(control_);
    if (desired_ && *desired_ == key) return;
    auto clip = currentClip();
    if (!advance() || !payloadBytes(key)) {
      desired_.reset();
      updateState(std::move(clip));
      return;
    }
    try { desired_ = key; }
    catch (...) { desired_.reset(); }
    updateState(std::move(clip));
  }

  // Call only on explicit offline bake request, never from playback. The
  // budget charges stage/published/reader-pinned generations until destruction.
  // A failed allocation publishes nothing, and supersedes older workers.
  std::optional<Stage> begin(const Key& key, Quality quality) {
    const auto bytes = payloadBytes(key);
    if (!bytes || (quality != Quality::ExactPixels && quality != Quality::PreviewOnly)) return std::nullopt;
    std::uint64_t token = 0;
    {
      std::lock_guard lock(control_);
      if (!advance()) {
        updateState(currentClip());
        return std::nullopt;
      }
      try { desired_ = key; }
      catch (...) { desired_.reset(); updateState({}); return std::nullopt; }
      if (!updateState(currentClip())) return std::nullopt;
      token = generation_;
    }
    const auto charge = *bytes + static_cast<std::size_t>(key.frameCount) + metadataCharge;
    if (!budget_->reserve(charge)) return std::nullopt;
    Lease lease(budget_, charge);
    try {
      return Stage(key, quality, token, std::move(lease), *bytes);
    } catch (...) {
      return std::nullopt; // Lease releases on failed construction
    }
  }

  bool cancel(std::uint64_t token) {
    std::lock_guard lock(control_);
    if (token == 0 || token != generation_) return false;
    if (advance()) return true;
    updateState(currentClip());
    return false;
  }

  bool publish(Stage&& stage) {
    std::lock_guard lock(control_);
    if (stage.lease_.owner() != budget_.get() || stage.generation_ != generation_ ||
        !desired_ || stage.key_ != *desired_ || !stage.complete()) return false;
    // Consume the single-use generation before allocating the snapshot.
    // A newer request/edit cannot race between token check and store.
    if (!advance()) {
      updateState(currentClip());
      return false;
    }
    try {
      // Copy the possibly allocating identity before transferring the lease
      // and payload; a failed copy cannot uncharge an allocated stage buffer.
      Key publishedKey = stage.key_;
      auto snapshot = std::shared_ptr<const Clip>(
          new Clip(std::move(publishedKey), stage.quality_, std::move(stage.lease_),
                   std::move(stage.pixels_), stage.stride_));
      return updateState(std::move(snapshot));
    } catch (...) {
      return false;
    }
  }

  // The caller must supply the current validated identity (and exact frame
  // index when reading Clip::frame). No control lock, disk/encode/upload on
  // this path. The slot holds its lock for a pointer copy.
  Read read(const Key& expected, Use use, Purpose purpose) const {
    if (use == Use::AlwaysLive || !payloadBytes(expected) ||
        (use != Use::PreferFresh && use != Use::HoldStalePreview) ||
        (purpose != Purpose::Preview && purpose != Purpose::Program && purpose != Purpose::Export)) return {};
    const auto state = state_.load(std::memory_order_acquire);
    if (!state || !state->desired || *state->desired != expected || !state->clip) return {};
    const auto& snapshot = state->clip;
    if (snapshot->key() == expected) {
      if (purpose != Purpose::Preview && snapshot->quality() != Quality::ExactPixels) return {};
      return {Result::Fresh, snapshot};
    }
    if (purpose == Purpose::Preview && use == Use::HoldStalePreview &&
        samePreviewScope(snapshot->key(), expected)) return {Result::StalePreview, snapshot};
    return {};
  }

  // Explicit discard of the currently published reference. Outstanding reader
  // leases stay alive/charged until they are dropped.
  void discard() {
    std::lock_guard lock(control_);
    advance();
    desired_.reset();
    state_.store({}, std::memory_order_release);
  }
  std::size_t residentBytes() const noexcept { return budget_->used(); }
  std::size_t limitBytes() const noexcept { return budget_->cap(); }
};

} // namespace deckboy::core::shotbake
