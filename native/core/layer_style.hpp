// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy contributors
//
// LAYER STYLES (James 2026-12-04: "the photoshop basics. And for video cues as
// well"): what a picture cue wears around and over itself -- a border, a drop
// shadow, an outer glow, rounded corners, an inner shadow, an inner glow, a
// bevel, a colour overlay and a gradient overlay. Each has its own switch.
//
// Every SIZE is a share of the picture's SHORT SIDE as it is drawn, so a style
// looks the same on a thumbnail-sized PiP and a full-screen picture, on the
// preview and on a 4K output. Drawn by the desk's compositor
// (app/app_layer_style.ipp). SDL-free: the show file and Pocket read this.
#pragma once

#include "core/finite_number.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <sstream>
#include <string>

namespace deckboy::style {

struct LayerStyle {
  bool border = false;
  double borderSize = 0.02;           // share of the short side
  std::uint32_t borderColour = 0xFFFFFF;

  bool shadow = false;
  double shadowDistance = 0.04;       // share of the short side
  double shadowAngle = 45.0;          // degrees the shadow falls toward: 0 right, 90 down
  double shadowSoftness = 0.05;       // share of the short side
  double shadowOpacity = 0.6;
  std::uint32_t shadowColour = 0x000000;

  bool glow = false;
  double glowSize = 0.06;
  double glowOpacity = 0.7;
  std::uint32_t glowColour = 0xFFE680;

  bool rounded = false;
  double radius = 0.1;                // share of the short side, at most half

  bool innerShadow = false;
  double innerDistance = 0.02;
  double innerSoftness = 0.04;
  double innerOpacity = 0.6;

  bool innerGlow = false;
  double innerGlowSize = 0.05;
  double innerGlowOpacity = 0.6;
  std::uint32_t innerGlowColour = 0xFFFFFF;

  bool bevel = false;
  double bevelSize = 0.03;
  double bevelStrength = 0.6;

  bool overlay = false;
  double overlayOpacity = 0.3;
  std::uint32_t overlayColour = 0xFF3030;

  bool gradient = false;
  double gradientAngle = 90.0;        // degrees: 90 runs top to bottom
  double gradientOpacity = 0.4;
  std::uint32_t gradientFrom = 0x000000;
  std::uint32_t gradientTo = 0xFFFFFF;

  // FOLLOW THE SHAPE (2026-12-20): whether the border, the glow, the shadows
  // and the bevel go round the picture's box or round what is actually in it
  // -- the letters of a title, the edge of a keyed clip or a PNG. 0 picks by
  // the picture: the shape where it has see-through parts, the box where it
  // has none (an opaque picture's shape IS its box). 1 the box, 2 the shape.
  int shape = 0;
  // Not saved: set where the style is read for drawing (layerStyleNow), from
  // whether the cue's picture can have see-through parts.
  bool pictureHasAlpha = false;
  bool followsShape() const {
    // DECKBOY_OLD_ALPHA_LOOK=1: round the box, as before 2026-12-20 (and see
    // effects::detail::oldAlphaLook).
    static const bool old = [] {
#if defined(_MSC_VER)
      char* buf = nullptr;
      std::size_t len = 0;
      const bool on = _dupenv_s(&buf, &len, "DECKBOY_OLD_ALPHA_LOOK") == 0 && buf && *buf && *buf != '0';
      std::free(buf);
      return on;
#else
      const char* v = std::getenv("DECKBOY_OLD_ALPHA_LOOK");
      return v && *v && *v != '0';
#endif
    }();
    return !old && (shape == 2 || (shape == 0 && pictureHasAlpha));
  }

  bool any() const {
    return border || shadow || glow || rounded || innerShadow || innerGlow || bevel || overlay || gradient;
  }
  // Drawn outside the picture's own rectangle.
  bool anyOuter() const { return border || shadow || glow; }
  // Drawn into the picture (and so need it put together off screen first).
  bool anyInner() const { return rounded || innerShadow || innerGlow || bevel || overlay || gradient; }
};

// The nine switches, in the order the inspector lists them. The id is what
// the remote, the toggle action's parameter and the show file use.
enum class StyleKind : int {
  Border = 0, Shadow, Glow, Rounded, InnerShadow, InnerGlow, Bevel, Overlay, Gradient, Count
};
inline const char* styleToken(StyleKind k) {
  switch (k) {
    case StyleKind::Border: return "border";
    case StyleKind::Shadow: return "shadow";
    case StyleKind::Glow: return "glow";
    case StyleKind::Rounded: return "corners";
    case StyleKind::InnerShadow: return "inner-shadow";
    case StyleKind::InnerGlow: return "inner-glow";
    case StyleKind::Bevel: return "bevel";
    case StyleKind::Overlay: return "overlay";
    case StyleKind::Gradient: return "gradient";
    default: return "";
  }
}
inline const char* styleLabel(StyleKind k) {
  switch (k) {
    case StyleKind::Border: return "border";
    case StyleKind::Shadow: return "drop shadow";
    case StyleKind::Glow: return "outer glow";
    case StyleKind::Rounded: return "rounded corners";
    case StyleKind::InnerShadow: return "inner shadow";
    case StyleKind::InnerGlow: return "inner glow";
    case StyleKind::Bevel: return "bevel";
    case StyleKind::Overlay: return "colour overlay";
    case StyleKind::Gradient: return "gradient overlay";
    default: return "";
  }
}
inline bool* styleSwitch(LayerStyle& s, StyleKind k) {
  switch (k) {
    case StyleKind::Border: return &s.border;
    case StyleKind::Shadow: return &s.shadow;
    case StyleKind::Glow: return &s.glow;
    case StyleKind::Rounded: return &s.rounded;
    case StyleKind::InnerShadow: return &s.innerShadow;
    case StyleKind::InnerGlow: return &s.innerGlow;
    case StyleKind::Bevel: return &s.bevel;
    case StyleKind::Overlay: return &s.overlay;
    case StyleKind::Gradient: return &s.gradient;
    default: return nullptr;
  }
}
inline bool styleOn(const LayerStyle& s, StyleKind k) {
  return *styleSwitch(const_cast<LayerStyle&>(s), k);
}

// The seven colours a style can pick. The id is the colour chip's parameter.
enum class StyleColour : int {
  Border = 0, Shadow, Glow, InnerGlow, Overlay, GradientFrom, GradientTo, Count
};
inline std::uint32_t* styleColourField(LayerStyle& s, StyleColour c) {
  switch (c) {
    case StyleColour::Border: return &s.borderColour;
    case StyleColour::Shadow: return &s.shadowColour;
    case StyleColour::Glow: return &s.glowColour;
    case StyleColour::InnerGlow: return &s.innerGlowColour;
    case StyleColour::Overlay: return &s.overlayColour;
    case StyleColour::GradientFrom: return &s.gradientFrom;
    case StyleColour::GradientTo: return &s.gradientTo;
    default: return nullptr;
  }
}
inline const char* styleColourToken(StyleColour c) {
  switch (c) {
    case StyleColour::Border: return "border";
    case StyleColour::Shadow: return "shadow";
    case StyleColour::Glow: return "glow";
    case StyleColour::InnerGlow: return "inner-glow";
    case StyleColour::Overlay: return "overlay";
    case StyleColour::GradientFrom: return "gradient-from";
    case StyleColour::GradientTo: return "gradient-to";
    default: return "";
  }
}

// The three ways the outside styles can go round a picture, as the inspector
// and the remote name them.
inline const char* styleShapeToken(int shape) { return shape == 1 ? "box" : shape == 2 ? "shape" : "auto"; }
inline const char* styleShapeLabel(int shape) {
  return shape == 1 ? "the box" : shape == 2 ? "the shape" : "auto";
}

// The show file: "key=value;..." with only what differs from a fresh style,
// so a cue with none writes nothing and a style added later reads as off.
inline std::string serialize(const LayerStyle& s) {
  const LayerStyle d;
  std::ostringstream out;
  bool first = true;
  auto put = [&](const char* key, const std::string& value) {
    out << (first ? "" : ";") << key << '=' << value;
    first = false;
  };
  auto num = [&](const char* key, double v, double dv) {
    if (v != dv) { std::ostringstream t; t << v; put(key, t.str()); }
  };
  auto flag = [&](const char* key, bool v, bool dv) { if (v != dv) put(key, v ? "1" : "0"); };
  auto rgb = [&](const char* key, std::uint32_t v, std::uint32_t dv) {
    if (v != dv) { char t[8]; std::snprintf(t, sizeof(t), "%06x", static_cast<unsigned>(v & 0xFFFFFF)); put(key, t); }
  };
  flag("border", s.border, d.border); num("bs", s.borderSize, d.borderSize); rgb("bc", s.borderColour, d.borderColour);
  flag("shadow", s.shadow, d.shadow); num("sd", s.shadowDistance, d.shadowDistance); num("sa", s.shadowAngle, d.shadowAngle);
  num("ss", s.shadowSoftness, d.shadowSoftness); num("so", s.shadowOpacity, d.shadowOpacity); rgb("sc", s.shadowColour, d.shadowColour);
  flag("glow", s.glow, d.glow); num("gs", s.glowSize, d.glowSize); num("go", s.glowOpacity, d.glowOpacity); rgb("gc", s.glowColour, d.glowColour);
  flag("corners", s.rounded, d.rounded); num("r", s.radius, d.radius);
  flag("ishadow", s.innerShadow, d.innerShadow); num("id", s.innerDistance, d.innerDistance);
  num("is", s.innerSoftness, d.innerSoftness); num("io", s.innerOpacity, d.innerOpacity);
  flag("iglow", s.innerGlow, d.innerGlow); num("igs", s.innerGlowSize, d.innerGlowSize);
  num("igo", s.innerGlowOpacity, d.innerGlowOpacity); rgb("igc", s.innerGlowColour, d.innerGlowColour);
  flag("bevel", s.bevel, d.bevel); num("vs", s.bevelSize, d.bevelSize); num("vo", s.bevelStrength, d.bevelStrength);
  flag("overlay", s.overlay, d.overlay); num("oo", s.overlayOpacity, d.overlayOpacity); rgb("oc", s.overlayColour, d.overlayColour);
  flag("gradient", s.gradient, d.gradient); num("ga", s.gradientAngle, d.gradientAngle);
  num("gro", s.gradientOpacity, d.gradientOpacity); rgb("gf", s.gradientFrom, d.gradientFrom); rgb("gt", s.gradientTo, d.gradientTo);
  if (s.shape != d.shape) put("shape", s.shape == 1 ? "box" : "shape");
  return out.str();
}

inline LayerStyle parse(const std::string& text) {
  LayerStyle s;
  std::size_t at = 0;
  while (at < text.size()) {
    std::size_t end = text.find(';', at);
    if (end == std::string::npos) end = text.size();
    const std::string item = text.substr(at, end - at);
    at = end + 1;
    const std::size_t eq = item.find('=');
    if (eq == std::string::npos) continue;
    const std::string key = item.substr(0, eq), value = item.substr(eq + 1);
    const double v = deckboy::core::utils::finiteAtofD(value.c_str());
    const std::uint32_t c = static_cast<std::uint32_t>(std::strtoul(value.c_str(), nullptr, 16)) & 0xFFFFFF;
    const bool on = value == "1";
    auto frac = [&](double x, double hi) { return std::clamp(x, 0.0, hi); };
    if (key == "border") s.border = on;
    else if (key == "bs") s.borderSize = frac(v, 0.5);
    else if (key == "bc") s.borderColour = c;
    else if (key == "shadow") s.shadow = on;
    else if (key == "sd") s.shadowDistance = frac(v, 1.0);
    else if (key == "sa") s.shadowAngle = std::fmod(std::fmod(v, 360.0) + 360.0, 360.0);
    else if (key == "ss") s.shadowSoftness = frac(v, 0.5);
    else if (key == "so") s.shadowOpacity = frac(v, 1.0);
    else if (key == "sc") s.shadowColour = c;
    else if (key == "glow") s.glow = on;
    else if (key == "gs") s.glowSize = frac(v, 0.5);
    else if (key == "go") s.glowOpacity = frac(v, 1.0);
    else if (key == "gc") s.glowColour = c;
    else if (key == "corners") s.rounded = on;
    else if (key == "r") s.radius = frac(v, 0.5);
    else if (key == "ishadow") s.innerShadow = on;
    else if (key == "id") s.innerDistance = frac(v, 0.5);
    else if (key == "is") s.innerSoftness = frac(v, 0.5);
    else if (key == "io") s.innerOpacity = frac(v, 1.0);
    else if (key == "iglow") s.innerGlow = on;
    else if (key == "igs") s.innerGlowSize = frac(v, 0.5);
    else if (key == "igo") s.innerGlowOpacity = frac(v, 1.0);
    else if (key == "igc") s.innerGlowColour = c;
    else if (key == "bevel") s.bevel = on;
    else if (key == "vs") s.bevelSize = frac(v, 0.25);
    else if (key == "vo") s.bevelStrength = frac(v, 1.0);
    else if (key == "overlay") s.overlay = on;
    else if (key == "oo") s.overlayOpacity = frac(v, 1.0);
    else if (key == "oc") s.overlayColour = c;
    else if (key == "gradient") s.gradient = on;
    else if (key == "ga") s.gradientAngle = std::fmod(std::fmod(v, 360.0) + 360.0, 360.0);
    else if (key == "gro") s.gradientOpacity = frac(v, 1.0);
    else if (key == "gf") s.gradientFrom = c;
    else if (key == "gt") s.gradientTo = c;
    else if (key == "shape") s.shape = value == "box" ? 1 : value == "shape" ? 2 : 0;
  }
  return s;
}

}  // namespace deckboy::style
