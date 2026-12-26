#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>

namespace deckboy::core::loop_region {
using Tick = std::int64_t;
constexpr Tick kLimit = std::numeric_limits<Tick>::max() / 4;
struct Range { Tick first = 0, end = 0; };
struct Region { Range source; Tick passes = 0; }; // zero = infinite
struct Span { Tick elapsed, sourceFirst, count; int step; };
enum class Exit { Armed, AlreadyPlanned, RequiresQueueSplice, NoRegion, InvalidPosition };

// All source ranges are half-open; elapsed is monotonically increasing even
// when source frames repeat. This model never mutates or seeks a decoder.
class Plan {
public:
  static std::optional<Plan> make(Range trim, std::optional<Region> region,
                                 bool reverse = false) {
    if (trim.first < 0 || trim.first >= trim.end || trim.end > kLimit)
      return std::nullopt;
    Plan result(trim, reverse);
    if (!region) return result;
    const auto r = region->source;
    if (r.first < trim.first || r.end > trim.end || r.first >= r.end ||
        region->passes < 0 || region->passes > kLimit) return std::nullopt;
    result.prefix_ = reverse ? trim.end - r.end : r.first - trim.first;
    result.length_ = r.end - r.first;
    result.passes_ = region->passes;
    result.region_ = true;
    if (result.passes_ && !result.fits(result.passes_)) return std::nullopt;
    return result;
  }
  std::optional<Tick> duration() const {
    if (!region_) return trim_.end - trim_.first;
    if (!passes_) return std::nullopt;
    return trim_.end - trim_.first + (passes_ - 1) * length_;
  }
  Tick passes() const { return passes_; }
  std::optional<Span> spanAt(Tick elapsed) const {
    const auto total = duration();
    if (elapsed < 0 || elapsed >= kLimit || (total && elapsed >= *total)) return std::nullopt;
    Tick directed = elapsed, count = total ? *total - elapsed : kLimit - elapsed;
    if (region_) {
      if (elapsed < prefix_) count = prefix_ - elapsed;
      else {
        const Tick offset = elapsed - prefix_;
        if (!passes_ || offset / length_ < passes_) {
          const Tick within = offset % length_;
          directed = prefix_ + within;
          count = length_ - within;
        } else directed = prefix_ + length_ + (offset - passes_ * length_);
      }
    }
    return Span{elapsed, reverse_ ? trim_.end - 1 - directed : trim_.first + directed,
                std::min(count, kLimit - elapsed), reverse_ ? -1 : 1};
  }
  Exit requestExit(Tick playing, Tick committedThrough) {
    if (!region_) return Exit::NoRegion;
    const auto total = duration();
    if (playing < 0 || playing >= kLimit || committedThrough < playing ||
        committedThrough > kLimit || (total && playing >= *total)) return Exit::InvalidPosition;
    const Tick exitAfter = playing < prefix_ ? 1 : (playing - prefix_) / length_ + 1;
    if (passes_ && exitAfter >= passes_) return Exit::AlreadyPlanned;
    if (!fits(exitAfter)) return Exit::InvalidPosition;
    if (committedThrough > prefix_ + exitAfter * length_) return Exit::RequiresQueueSplice;
    passes_ = exitAfter;
    return Exit::Armed;
  }
private:
  Plan(Range trim, bool reverse) : trim_(trim), reverse_(reverse) {}
  bool fits(Tick passes) const {
    return passes >= 1 && passes - 1 <= (kLimit - (trim_.end - trim_.first)) / length_;
  }
  Range trim_;
  bool reverse_, region_ = false;
  Tick prefix_ = 0, length_ = 1, passes_ = 1;
};

inline std::optional<Tick> outputBoundary(Tick elapsed, double sourceRate,
                                         double outputRate, double speed) {
  if (elapsed < 0 || elapsed >= kLimit || !std::isfinite(sourceRate) || sourceRate <= 0 ||
      !std::isfinite(outputRate) || outputRate <= 0 || !std::isfinite(speed) || speed <= 0)
    return std::nullopt;
  const auto exact = static_cast<long double>(elapsed) * outputRate / sourceRate / speed;
  if (!std::isfinite(exact) || exact > kLimit - 1) return std::nullopt;
  return static_cast<Tick>(std::llround(exact));
}
}
