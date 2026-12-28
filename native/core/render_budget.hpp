// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <optional>

namespace deckboy::budget {

// Startup diagnostic only. Regular shows do not accumulate samples.
inline bool telemetryEnabled() {
  static const bool enabled = [] {
#if defined(_MSC_VER)
    char* value = nullptr;
    std::size_t len = 0;
    const bool on = _dupenv_s(&value, &len, "DECKBOY_GPU_TIMING") == 0 && value && *value == '1';
    std::free(value);
    return on;
#else
    const char* value = std::getenv("DECKBOY_GPU_TIMING");
    return value && *value == '1';
#endif
  }();
  return enabled;
}

struct Distribution {
  std::size_t samples = 0;
  double p50Ms = 0, p95Ms = 0, p99Ms = 0, maxMs = 0;
};

// A bounded history; no per-frame allocation and no sorting on append.
// Nearest-rank quantiles, not averages that can hide deadline misses.
template<std::size_t Capacity = 120> class Window {
  static_assert(Capacity > 0);
 public:
  bool push(double ms) {
    if (!std::isfinite(ms) || ms < 0) return false;
    values_[next_] = ms;
    next_ = (next_ + 1) % Capacity;
    size_ = std::min(size_ + 1, Capacity);
    return true;
  }
  void clear() { size_ = next_ = 0; }
  Distribution summarize() const {
    Distribution out;
    out.samples = size_;
    if (!size_) return out;
    auto copy = values_;
    std::sort(copy.begin(), copy.begin() + static_cast<std::ptrdiff_t>(size_));
    auto at = [&](double q) {
      const std::size_t rank = static_cast<std::size_t>(std::ceil(q * static_cast<double>(size_)));
      return copy[std::max<std::size_t>(1, rank)-1];
    };
    out.p50Ms = at(0.50);
    out.p95Ms = at(0.95);
    out.p99Ms = at(0.99);
    out.maxMs = copy[size_-1];
    return out;
  }
 private:
  std::array<double, Capacity> values_ {};
  std::size_t next_ = 0, size_ = 0;
};

enum class Verdict { Unknown, Amber, Green, Red };
struct CapacityAnswer {
  Verdict verdict = Verdict::Unknown;
  std::optional<double> headroom;
};

// A whole-output measurement only. A compute shader's timings, a CPU submit
// time, or an uncalibrated device cannot become an estimate for the show.
// CPU and GPU work can overlap; max is meaningful only when both are measured
// critical paths of the SAME scenario, including all simultaneous outputs on
// the device. Actual missed frames are an independent hard signal.
struct CapacityInput {
  double targetHz = 0;
  Distribution cpuCritical, gpuCritical;
  bool wholeScenario = false;   // same scenario, full path and queue coverage
  bool freshProfile = false;    // same show/device/configuration
  bool presentationMeasured = false;
  std::uint64_t missed = 0;
};
inline CapacityAnswer capacity(const CapacityInput& in) {
  if (in.presentationMeasured && in.missed != 0) return {Verdict::Red, std::nullopt};
  if (!in.wholeScenario || !in.freshProfile || !in.presentationMeasured ||
      !std::isfinite(in.targetHz) || in.targetHz <= 0 ||
      in.cpuCritical.samples < 30 || in.gpuCritical.samples < 30 ||
      !std::isfinite(in.cpuCritical.p99Ms) || !std::isfinite(in.gpuCritical.p99Ms) ||
      in.cpuCritical.p99Ms < 0 || in.gpuCritical.p99Ms < 0) return {};
  const double period = 1000.0 / in.targetHz;
  const double headroom = 1.0 - std::max(in.cpuCritical.p99Ms, in.gpuCritical.p99Ms) / period;
  if (headroom < 0) return {Verdict::Red, headroom};
  return {headroom >= 0.25 ? Verdict::Green : Verdict::Amber, headroom};
}

}  // namespace deckboy::budget
