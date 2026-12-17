// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
#pragma once

// NUMBERS READ FROM A FILE ARE FINITE. std::stod, std::stof, std::atof and
// std::strtod all read "nan" and "inf", and std::clamp passes NaN through, so
// a value that once went NaN at runtime was saved and came back NaN on every
// load (the 2026-12-17 audit: damaged shows loaded nan/inf into cue offset,
// rotation and pause points). These refuse NaN and infinity the way the plain
// readers refuse text. Header-only and SDL-free, for every parser in core.

#include <cmath>
#include <cstdlib>
#include <stdexcept>
#include <string>

namespace deckboy::core::utils {

// THROW std::invalid_argument on NaN or infinity, as std::stod does on text,
// so a caller's existing catch takes its fallback.
inline double finiteStod(const std::string& text) {
  const double value = std::stod(text);
  if (!std::isfinite(value)) throw std::invalid_argument("not a finite number: " + text);
  return value;
}

inline float finiteStof(const std::string& text) {
  const float value = std::stof(text);
  if (!std::isfinite(value)) throw std::invalid_argument("not a finite number: " + text);
  return value;
}

// `fallback` for NaN, infinity or a value too big for the type (atof's own
// answer to text is 0, and stays 0).
inline double finiteAtofD(const char* text, double fallback = 0.0) {
  const double value = std::atof(text);
  return std::isfinite(value) ? value : fallback;
}

inline float finiteAtof(const char* text, float fallback = 0.0f) {
  const double value = std::atof(text);
  return std::isfinite(value) && std::fabs(value) <= 3.4e38 ? static_cast<float>(value) : fallback;
}

}  // namespace deckboy::core::utils
