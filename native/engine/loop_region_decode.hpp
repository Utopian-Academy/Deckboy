#pragma once
#include "core/loop_region.hpp"
#include "engine/libav_decoder.hpp"
#include <array>
#include <climits>
#include <mutex>
#include <new>
#include <vector>

#if DECKBOY_INPROC_DECODE
namespace deckboy::engine::region {
using namespace core::loop_region;
enum class Stream { Video = 0, Audio = 1 };
enum class ExitResult { Armed, Deferred, AlreadyPlanned, Invalid };

// Shared reservations ensure neither already-queued picture nor PCM changes
// meaning at DEVAMP. The caller limits the lead of one stream over the other
// to its real queue capacity. Wait, terminal EOF and failure are distinct: a
// worker must never treat bounded back-pressure as the end of a cue.
enum class ReserveState { Ready, Wait, End, Inactive, Cancelled, Failed, Invalid };
struct Reservation {
  ReserveState state = ReserveState::Invalid;
  std::optional<Span> span;
};
class Coordinator {
public:
  explicit Coordinator(Plan plan, Tick maxLeadTicks, bool video = true, bool audio = true)
      : plan_(plan), active_{video, audio}, lead_(std::clamp<Tick>(maxLeadTicks, 1, kLimit)) {}
  Reservation reserve(Stream stream, Tick maxTicks) {
    if (maxTicks <= 0) return {ReserveState::Invalid, {}};
    std::lock_guard lock(mutex_);
    if (failed_) return {ReserveState::Failed, {}};
    if (cancelled_) return {ReserveState::Cancelled, {}};
    const auto i = static_cast<std::size_t>(stream);
    if (!active_[i]) return {ReserveState::Inactive, {}};
    auto& next = next_[i];
    auto span = plan_.spanAt(next);
    if (!span) return {ReserveState::End, {}};
    Tick allowance = maxTicks;
    // next_[i] are exclusive, monotonic elapsed reservations, bounded by
    // kLimit. Never reserve more than the caller's real queue can accept.
    if (active_[1-i]) {
      const Tick skew = next - next_[1-i];
      if (skew >= lead_) return {ReserveState::Wait, {}};
      allowance = std::min(allowance, lead_ - skew);
    }
    span->count = std::min(span->count, allowance);
    next += span->count;
    return {ReserveState::Ready, span};
  }
  void cancel() { std::lock_guard lock(mutex_); cancelled_ = true; }
  // A reserved interval cannot be rewound safely once the other stream has
  // committed its matching samples. Abort both, rather than decode divergent
  // picture and sound. The owner decides how to stop/re-prime the cue.
  void fail() { std::lock_guard lock(mutex_); failed_ = true; }
  std::optional<Tick> duration() const {
    std::lock_guard lock(mutex_); return plan_.duration();
  }
  std::array<Tick,2> committed() const {
    std::lock_guard lock(mutex_); return next_;
  }
  ExitResult exit(Tick displayed) {
    std::lock_guard lock(mutex_);
    if (failed_ || cancelled_) return ExitResult::Invalid;
    const Tick committed = std::max({displayed, next_[0], next_[1]});
    auto result = plan_.requestExit(displayed, committed);
    if (result == Exit::RequiresQueueSplice) {
      result = plan_.requestExit(std::max(displayed, committed-1), committed);
      if (result == Exit::Armed || result == Exit::AlreadyPlanned) return ExitResult::Deferred;
    }
    if (result == Exit::Armed) return ExitResult::Armed;
    if (result == Exit::AlreadyPlanned) return ExitResult::AlreadyPlanned;
    return ExitResult::Invalid;
  }
private:
  mutable std::mutex mutex_;
  Plan plan_;
  std::array<bool,2> active_;
  Tick lead_;
  std::array<Tick,2> next_{};
  bool cancelled_ = false, failed_ = false;
};

// First integration slice is constant-frame-rate forward playback.
class VideoReader {
public:
  VideoReader(libav::VideoPipeline& decoder, double rate, Tick firstSource)
      : decoder_(decoder), rate_(rate), nextSource_(firstSource) {}
  bool read(const Span& span, DecodedFrame& frame) {
    if (span.step != 1 || span.count != 1 || span.sourceFirst < 0 ||
        span.sourceFirst >= kLimit || span.elapsed < 0 || !std::isfinite(rate_) || rate_ <= 0) return false;
    if (span.sourceFirst != nextSource_ &&
        !decoder_.seekTo(static_cast<double>(span.sourceFirst) / rate_)) return false;
    if (!decoder_.nextFrame(frame)) return false;
    // The decoder's PTS is source time. Preserve its origin for CFR
    // validation but publish monotonic elapsed PTS to the worker's queue.
    if (!std::isfinite(frame.presentationSeconds) || frame.presentationSeconds < 0.0)
      return false;
    const double sourceTime = static_cast<double>(span.sourceFirst) / rate_;
    if (!origin_) origin_ = frame.presentationSeconds - sourceTime;
    if (std::abs(frame.presentationSeconds - *origin_ - sourceTime) > 0.25/rate_)
      return false; // VFR and frame drops cannot use this fixed-grid reader.
    frame.index = static_cast<std::uint64_t>(span.elapsed);
    frame.presentationSeconds = static_cast<double>(span.elapsed) / rate_;
    nextSource_ = span.sourceFirst+1;
    return true;
  }
private:
  libav::VideoPipeline& decoder_;
  double rate_;
  Tick nextSource_;
  std::optional<double> origin_;
};

// Read the first region straight through, retaining bounded PCM in output
// domain. Repeating by demuxer timestamps is not sample-exact for containers
// with millisecond audio timebases; replay the actual first-pass samples.
// Original decoder remains positioned at the outro, without an extra seek.
class PcmReader {
public:
  PcmReader(libav::AudioPipeline& decoder, Range region, Tick firstSource,
            int samplesPerTick, int channels, std::size_t maxValues)
      : decoder_(decoder), region_(region), nextSource_(firstSource) {
    if (samplesPerTick <= 0 || channels <= 0 || firstSource < 0 ||
        region.first < firstSource || region.end <= region.first || region.end > kLimit ||
        samplesPerTick > INT_MAX/channels) return;
    width_ = static_cast<std::size_t>(samplesPerTick * channels);
    if (static_cast<std::uint64_t>(region.end-region.first) > maxValues/width_) return;
    expected_ = static_cast<std::size_t>(region.end-region.first)*width_;
    try { cache_.reserve(expected_); valid_=true; }
    catch (...) { valid_=false; }
  }
  bool valid() const { return valid_; }
  bool read(const Span& span, std::vector<std::int16_t>& out) {
    if (!valid_ || span.step != 1 || span.count <= 0 ||
        span.sourceFirst < 0 || span.sourceFirst >= kLimit ||
        span.count > kLimit-span.sourceFirst ||
        static_cast<std::uint64_t>(span.count) > static_cast<std::size_t>(INT_MAX)/width_) return false;
    const Tick end = span.sourceFirst+span.count;
    if ((span.sourceFirst < region_.first && end > region_.first) ||
        (span.sourceFirst < region_.end && end > region_.end)) return false;
    const auto values = static_cast<std::size_t>(span.count)*width_;
    try { out.resize(values); } catch (...) { return false; }
    if (span.sourceFirst == nextSource_) {
      std::size_t done=0;
      while (done<values) {
        int got=decoder_.read(out.data()+done, static_cast<int>(values-done));
        if (got<=0) return false;
        done+=static_cast<std::size_t>(got);
      }
      if (span.sourceFirst >= region_.first && end<=region_.end) {
        if (values > expected_-cache_.size()) return false;
        cache_.insert(cache_.end(),out.begin(),out.end());
      }
      nextSource_=end;
      return true;
    }
    if (nextSource_ != region_.end || cache_.size() != expected_ ||
        span.sourceFirst < region_.first || end > region_.end) return false;
    auto offset=static_cast<std::size_t>(span.sourceFirst-region_.first)*width_;
    std::copy_n(cache_.data()+offset,values,out.data());
    return true;
  }
private:
  libav::AudioPipeline& decoder_;
  Range region_;
  Tick nextSource_;
  std::size_t width_=0,expected_=0;
  bool valid_=false;
  std::vector<std::int16_t> cache_;
};
}
#endif
