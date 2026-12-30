// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <array>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <system_error>

namespace deckboy::incident {
// Numeric, intentionally closed event vocabulary. The recorder cannot take
// arbitrary strings, paths, command text, input names, network addresses,
// credentials, pixels or audio. It is NOT the existing persistent show log.
enum class Kind : std::uint8_t {
  Enabled, Frozen, Mark, ShowChanged, TakeAccepted, OverlayAccepted,
  TakeBlockedMedia, StopRequested, PanicOutputsOff, PanicArmed,
  PanicDeckAction, OutputHealth, OutputMissed, DecodeStall,
  AudioStartFailure, StillDecodeFailure, CaptureBackendFallback, MissingAudioPlugin,
  AudioPluginOverrun, BackupTakeover, BackupRearm,
  ControlRejected
};
inline const char* token(Kind kind) noexcept {
  switch (kind) {
    case Kind::Enabled: return "ENABLED";
    case Kind::Frozen: return "FROZEN";
    case Kind::Mark: return "MARK";
    case Kind::ShowChanged: return "SHOW_CHANGED";
    case Kind::TakeAccepted: return "TAKE_ACCEPTED";
    case Kind::OverlayAccepted: return "OVERLAY_ACCEPTED";
    case Kind::TakeBlockedMedia: return "TAKE_BLOCKED_MEDIA";
    case Kind::StopRequested: return "STOP_REQUESTED";
    case Kind::PanicOutputsOff: return "PANIC_OUTPUTS_OFF";
    case Kind::PanicArmed: return "PANIC_ARMED";
    case Kind::PanicDeckAction: return "PANIC_DECK_ACTION";
    case Kind::OutputHealth: return "OUTPUT_HEALTH";
    case Kind::OutputMissed: return "OUTPUT_MISSED";
    case Kind::DecodeStall: return "DECODE_STALL";
    case Kind::AudioStartFailure: return "AUDIO_START_FAILURE";
    case Kind::StillDecodeFailure: return "STILL_DECODE_FAILURE";
    case Kind::CaptureBackendFallback: return "CAPTURE_BACKEND_FALLBACK";
    case Kind::MissingAudioPlugin: return "MISSING_AUDIO_PLUGIN";
    case Kind::AudioPluginOverrun: return "AUDIO_PLUGIN_OVERRUN";
    case Kind::BackupTakeover: return "BACKUP_TAKEOVER";
    case Kind::BackupRearm: return "BACKUP_REARM";
    case Kind::ControlRejected: return "CONTROL_REJECTED";
  }
  return "UNKNOWN";
}
struct Event {
  std::uint64_t sequence = 0;
  std::uint64_t monotonicMs = 0;
  Kind kind = Kind::Mark;
  int a = 0, b = 0, c = 0; // closed numeric schema; see manual
};
struct Status {
  bool enabled = false;
  std::size_t size = 0, capacity = 0;
  std::uint64_t overwritten = 0, oldest = 0, newest = 0;
};
// Single desk/main-thread owner. Fixed storage and O(1) capture without
// blocking, heap allocation, string formatting, mutexes or disk/network I/O.
// Reads only on an explicit local command, bounded to 64 records.
template<std::size_t Capacity = 4096> class Trail {
  static_assert(Capacity > 0);
 public:
  static constexpr std::size_t kReadMax = 64;
  static constexpr std::size_t kCapacity = Capacity;
  bool enabled() const noexcept { return enabled_; }
  bool start(std::uint64_t ms) noexcept {
    if (enabled_) return false;
    enabled_ = true;
    record(ms, Kind::Enabled);
    return true;
  }
  bool freeze(std::uint64_t ms) noexcept {
    if (!enabled_) return false;
    record(ms, Kind::Frozen);
    enabled_ = false;
    return true;
  }
  // An explicit local clear only while frozen. Sequence remains monotonic,
  // so a reader who missed intervening history detects a sequence gap.
  bool clear() noexcept {
    if (enabled_) return false;
    next_ = size_ = 0;
    overwritten_ = 0;
    return true;
  }
  void record(std::uint64_t ms, Kind kind, int a = 0, int b = 0, int c = 0) noexcept {
    if (!enabled_) return;
    events_[next_] = {++sequence_, ms, kind, a, b, c};
    next_ = (next_ + 1) % Capacity;
    if (size_ == Capacity) ++overwritten_;
    else ++size_;
  }
  Status status() const noexcept {
    return {enabled_, size_, Capacity, overwritten_,
            size_ ? events_[oldestIndex()].sequence : 0,
            size_ ? events_[(next_ + Capacity - 1) % Capacity].sequence : 0};
  }
  template<class Sink> std::size_t readAfter(std::uint64_t after, std::size_t limit, Sink&& sink) const {
    if (!limit || !size_) return 0;
    if (limit > kReadMax) limit = kReadMax;
    const auto s = status();
    if (after >= s.newest) return 0;
    std::size_t offset = 0;
    if (after >= s.oldest) offset = static_cast<std::size_t>(after - s.oldest + 1);
    std::size_t count = 0;
    while (offset < size_ && count < limit) {
      sink(events_[(oldestIndex() + offset) % Capacity]);
      ++offset;
      ++count;
    }
    return count;
  }
 private:
  std::size_t oldestIndex() const noexcept { return (next_ + Capacity - size_) % Capacity; }
  std::array<Event, Capacity> events_{};
  std::size_t next_ = 0, size_ = 0;
  std::uint64_t sequence_ = 0, overwritten_ = 0;
  bool enabled_ = false;
};
// Only a direct request whose TCP connection is known to be local may run an
// incident command. No delayed scripts, OSC, hardware or nested wrappers,
// even if their previous network-caller context is no longer active.
inline bool directLocal(bool hasReplySocket, bool peer, bool phone, int dispatchDepth) noexcept {
  return hasReplySocket && !peer && !phone && dispatchDepth == 1;
}
inline bool parseUnsigned(std::string_view s, std::uint64_t& out) noexcept {
  if (s.empty()) return false;
  auto parsed = std::from_chars(s.data(), s.data() + s.size(), out);
  return parsed.ec == std::errc{} && parsed.ptr == s.data() + s.size();
}
} // namespace deckboy::incident
