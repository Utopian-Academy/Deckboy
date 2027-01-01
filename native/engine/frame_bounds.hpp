// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>

namespace deckboy::engine::frame_bounds {

// OUT is exclusive. Use the same sub-millionth-of-a-frame rounding allowance
// as seamless loopPassFrames_ so an exact frame boundary stays exact, even
// after floating point conversion. A positive sub-frame range still shows
// its first picture. The index base belongs to the CURRENT pass, not the file.
inline std::optional<std::uint64_t> lastIndex(double range, double fps,
                                             std::uint64_t base = 0) {
  if (!(range > 0.0) || !(fps > 0.0) || !std::isfinite(range) || !std::isfinite(fps))
    return std::nullopt;
  const double count = std::max(1.0, std::ceil(range * fps - 1e-6));
  const double offset = count - 1.0;
  if (!std::isfinite(count) || offset >= std::ldexp(1.0, 64)) return std::nullopt;
  const auto last = static_cast<std::uint64_t>(offset);
  if (last > std::numeric_limits<std::uint64_t>::max() - base) return std::nullopt;
  return base + last;
}

inline std::uint64_t clampTarget(std::uint64_t wanted, double range, double fps,
                                  std::uint64_t base = 0) {
  if (const auto last = lastIndex(range, fps, base)) return std::min(wanted, *last);
  return wanted;
}

struct VideoStart {
  double mediaSeconds;
  std::uint64_t index;
};

// The transport/audio can seek to OUT itself, but the picture must decode the
// last in-range frame. Keep the requested audio start/time unchanged at the
// caller. Pass the integer video index to the worker: recomputing floor from
// last/fps can round down a second time. Unknown/live ranges remain unchanged.
inline VideoStart videoStart(double mediaSeconds, double cueSeconds,
                             double range, double fps) {
  const double wanted = std::floor(cueSeconds * fps);
  const std::uint64_t index = !std::isfinite(wanted) || wanted <= 0.0 ? 0 :
    wanted >= std::ldexp(1.0, 64) ? std::numeric_limits<std::uint64_t>::max() :
    static_cast<std::uint64_t>(wanted);
  if (const auto last = lastIndex(range, fps); last && cueSeconds >= range &&
      std::isfinite(mediaSeconds) && std::isfinite(cueSeconds)) {
    const double start = std::max(0.0, mediaSeconds - cueSeconds +
                                     static_cast<double>(*last) / fps);
    return {start, *last};
  }
  return {mediaSeconds, index};
}

} // namespace deckboy::engine::frame_bounds
