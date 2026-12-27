// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
#include "engine/frame_bounds.hpp"
#include <cmath>
#include <cstdio>
#include <limits>

namespace f = deckboy::engine::frame_bounds;
int main() {
  int failed = 0, checks = 0;
  const auto check = [&](bool ok, const char* label) {
    ++checks;
    if (!ok) ++failed;
    std::printf("%s %s\n", ok ? "ok" : "FAIL", label);
  };
  check(f::lastIndex(2.0,25.0)==49, "exclusive exact OUT 2s at25fps: last49");
  check(f::clampTarget(50,2,25)==49, "ordinary HOLD clamps50 to49");
  check(f::clampTarget(51,2,25)==49, "cadence overshoot same exclusive bound");
  check(f::clampTarget(42,2,25)==42, "valid running playhead unchanged");
  check(f::lastIndex(2.02,25)==50, "fractional OUT includes frame starting2s");
  check(f::lastIndex(1.999,25)==49, "fraction below exact boundary");
  check(f::lastIndex(std::nextafter(2.0,3.0),25)==49, "one ULP of exact boundary stays exact");
  check(f::lastIndex(std::nextafter(2.0,1.0),25)==49, "other ULP stays exact");
  check(f::lastIndex(.000000001,240)==0, "tiny positive trim has first frame");
  check(f::lastIndex(2.0,25.0,50)==99, "second seamless pass uses current base");
  check(f::clampTarget(100,2,25,50)==99, "second pass cannot present following pass until wrap");
  check(f::clampTarget(100,2,25,100)==100, "wrapped new pass frame0 unchanged");
  check(f::clampTarget(49,2,25,50)==49, "no invented new-pass frame while waiting");
  check(!f::lastIndex(0,25) && !f::lastIndex(-1,25), "unknown/nonpositive range unbounded");
  check(!f::lastIndex(2,0) && !f::lastIndex(2,-1), "invalid fps unbounded");
  check(!f::lastIndex(std::numeric_limits<double>::infinity(),25) &&
        !f::lastIndex(2,std::numeric_limits<double>::quiet_NaN()), "nonfinite range/fps unbounded");
  check(f::clampTarget(70,0,25)==70, "live or unknown duration untouched");
  check(!f::lastIndex(1e300,240) && !f::lastIndex(2,25,std::numeric_limits<std::uint64_t>::max()-10),
        "overflow safe, no impossible clamp");
  const auto exact=f::videoStart(7.0,2.0,2.0,25.0);
  check(exact.index==49 && std::abs(exact.mediaSeconds-6.96)<1e-10, "seek exact OUT with IN5 opens last video only");
  const auto fraction=f::videoStart(7.02,2.02,2.02,25);
  check(fraction.index==50 && std::abs(fraction.mediaSeconds-7.0)<1e-10, "fractional OUT seek opens containing last frame");
  const auto within=f::videoStart(6.95,1.95,2,25);
  check(within.index==48 && within.mediaSeconds==6.95, "ordinary in-range seek not snapped or retimed");
  const auto beyond=f::videoStart(7.3,2.3,2,25);
  check(beyond.index==49 && std::abs(beyond.mediaSeconds-6.96)<1e-10, "shortened trim beyond old playhead rescues correct video start");
  const auto invalid=f::videoStart(9.0,4.0,0,25);
  check(invalid.index==100 && invalid.mediaSeconds==9, "unknown/live decode start unchanged");
  const auto tiny=f::videoStart(5.00001,.00001,.00001,25);
  check(tiny.index==0 && std::abs(tiny.mediaSeconds-5)<1e-10, "tiny seek selects first frame at trim in");
  std::printf("outpoint frame bounds: %d checks, %d failures\n",checks,failed);
  return failed ? 1 : 0;
}
