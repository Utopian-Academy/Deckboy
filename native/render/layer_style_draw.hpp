// SPDX-License-Identifier: GPL-3.0-or-later
// layer_style_draw.hpp -- drawing a picture with its layer styles (SDL).
//
// Shared by the desk (renderTextureWithCueGeometry, app_layer_style.ipp)
// and the engine's own draw (MediaEngine::drawTextureFitted), which is how
// Pocket shows a picture: before 2026-12-05 the styles lived in the desk
// only, and Pocket drew every styled cue plain.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <vector>

#include "core/layer_style.hpp"
#include "core/sdl_compat.hpp"

namespace deckboy::render {

struct LayerStyleCache {
  std::map<std::uint64_t, SDL_Texture*> soft;   // freed by the renderer with it
  std::vector<std::uint64_t> order;             // oldest first, for a small cap
  SDL_Texture* work = nullptr;
  int workW = 0, workH = 0;
  SDL_Texture* fade = nullptr;   // a whole styled layer, composed to be faded as one
  int fadeW = 0, fadeH = 0;
  // FOLLOWING THE SHAPE: the picture's alpha as a mask, a second mask (the
  // border's widened shape, or the inverse for the inner styles), and two
  // the blur ping-pongs between.
  SDL_Texture* shape[4] = {nullptr, nullptr, nullptr, nullptr};
  int shapeW[4] = {0, 0, 0, 0}, shapeH[4] = {0, 0, 0, 0};
};
inline const SDL_FPoint& pivotRel(const SDL_FRect& dst, SDL_FPoint pivot);

// A PICTURE MADE FROM DRAWING (2026-12-20): words, a lower third, drawn into
// `target` so effects and styles have a picture to work on; `stream` holds it
// again after effects that ran on the CPU. Kept on the renderer, as above.
struct CueLookCache {
  SDL_Texture* target = nullptr;
  int targetW = 0, targetH = 0;
  SDL_Texture* stream = nullptr;
  int streamW = 0, streamH = 0;
  std::vector<std::uint8_t> pixels;
};
inline void SDLCALL cueLookCacheGone(void* /*userdata*/, void* value) { delete static_cast<CueLookCache*>(value); }
inline CueLookCache& cueLookCacheFor(SDL_Renderer* renderer) {
  const SDL_PropertiesID props = SDL_GetRendererProperties(renderer);
  void* p = SDL_GetPointerProperty(props, "deckboy.cue_look", nullptr);
  if (!p) {
    p = new CueLookCache;
    SDL_SetPointerPropertyWithCleanup(props, "deckboy.cue_look", p, cueLookCacheGone, nullptr);
  }
  return *static_cast<CueLookCache*>(p);
}

inline void SDLCALL layerStyleCacheGone(void* /*userdata*/, void* value) { delete static_cast<LayerStyleCache*>(value); }

inline LayerStyleCache& layerStyleCacheFor(SDL_Renderer* renderer) {
  const SDL_PropertiesID props = SDL_GetRendererProperties(renderer);
  void* p = SDL_GetPointerProperty(props, "deckboy.layer_style", nullptr);
  if (!p) {
    p = new LayerStyleCache;
    SDL_SetPointerPropertyWithCleanup(props, "deckboy.layer_style", p, layerStyleCacheGone, nullptr);
  }
  return *static_cast<LayerStyleCache*>(p);
}

// A rounded rectangle of radius `r`, softened by `blur`, with `margin`
// pixels of room round it; `inverse` is everything outside it instead.
// White, its shape in the alpha: colour comes from the texture's colour mod.
// `interior` is how far inside the shape the corner piece reaches past
// the curve: the one stretched pixel must lie where the softening has
// finished, or the middle of the shape is half strength.
inline SDL_Texture* layerStyleSoftShape(SDL_Renderer* renderer, int r, int blur, int margin, bool inverse, int interior) {
  r = std::clamp(r, 0, 1024);
  blur = std::clamp(blur, 0, 512);
  margin = std::clamp(margin, 1, 1600);
  interior = std::clamp(interior, 0, 1024);
  LayerStyleCache& cache = layerStyleCacheFor(renderer);
  const std::uint64_t key = (static_cast<std::uint64_t>(r) << 50) | (static_cast<std::uint64_t>(interior) << 39) |
                            (static_cast<std::uint64_t>(blur) << 24) |
                            (static_cast<std::uint64_t>(margin) << 1) | (inverse ? 1u : 0u);
  if (const auto it = cache.soft.find(key); it != cache.soft.end()) return it->second;
  const int k = margin + r + interior;   // a corner piece, square
  const int T = 2 * k + 1;               // the corners and one pixel between
  SDL_Surface* surface = SDL_CreateSurface(T, T, SDL_PIXELFORMAT_RGBA32);
  if (!surface) return nullptr;
  const double c = (T - 1) / 2.0;        // the centre pixel
  const double half = r + interior + 0.5;
  const double soft = std::max(0.5, static_cast<double>(blur) * 0.5);
  for (int y = 0; y < T; ++y) {
    auto* row = static_cast<std::uint8_t*>(surface->pixels) + static_cast<std::size_t>(y) * surface->pitch;
    for (int x = 0; x < T; ++x) {
      const double qx = std::fabs(x - c) - (half - r), qy = std::fabs(y - c) - (half - r);
      const double outside = std::hypot(std::max(qx, 0.0), std::max(qy, 0.0)) + std::min(std::max(qx, qy), 0.0) - r;
      double a = blur <= 0 ? std::clamp(0.5 - outside, 0.0, 1.0) : 0.5 * std::erfc(outside / soft);
      if (inverse) a = 1.0 - a;
      row[x * 4] = row[x * 4 + 1] = row[x * 4 + 2] = 255;
      row[x * 4 + 3] = static_cast<std::uint8_t>(std::lround(std::clamp(a, 0.0, 1.0) * 255.0));
    }
  }
  SDL_Texture* texture = deckboyCreateTextureFromSurface(renderer, surface);
  SDL_DestroySurface(surface);
  if (!texture) return nullptr;
  // A few shapes per cue at most; a slider dragged through softness makes
  // many, so the oldest go.
  if (cache.order.size() >= 48) {
    const std::uint64_t oldest = cache.order.front();
    cache.order.erase(cache.order.begin());
    if (const auto it = cache.soft.find(oldest); it != cache.soft.end()) {
      SDL_DestroyTexture(it->second);
      cache.soft.erase(it);
    }
  }
  cache.soft[key] = texture;
  cache.order.push_back(key);
  return texture;
}

// Draw a soft shape: `shape` is the rounded rectangle itself; the texture's
// margin is laid round it. Turned by `degrees` about `pivot`.
inline void drawLayerStyleShape(SDL_Renderer* renderer, const SDL_FRect& shape, int r, int blur, int margin,
                         bool inverse, std::uint32_t rgb, double alpha, SDL_BlendMode blend,
                         double degrees, SDL_FPoint pivot) {
  if (alpha <= 0.0 || shape.w <= 0.0f || shape.h <= 0.0f) return;
  r = std::clamp(r, 0, static_cast<int>(std::min(shape.w, shape.h) / 2.0f));
  const int interior = std::clamp(2 * blur + 1, 0, std::max(0, static_cast<int>(std::min(shape.w, shape.h) / 2.0f) - r - 1));
  SDL_Texture* tex = layerStyleSoftShape(renderer, r, blur, margin, inverse, interior);
  if (!tex) return;
  SDL_SetTextureColorMod(tex, static_cast<Uint8>((rgb >> 16) & 255), static_cast<Uint8>((rgb >> 8) & 255),
                         static_cast<Uint8>(rgb & 255));
  SDL_SetTextureAlphaMod(tex, static_cast<Uint8>(std::lround(std::clamp(alpha, 0.0, 1.0) * 255.0)));
  SDL_SetTextureBlendMode(tex, blend);
  const float k = static_cast<float>(std::clamp(margin, 1, 1600) + r + interior);
  const float T = 2.0f * k + 1.0f;
  const SDL_FRect R {shape.x - static_cast<float>(margin), shape.y - static_cast<float>(margin),
                     shape.w + 2.0f * static_cast<float>(margin), shape.h + 2.0f * static_cast<float>(margin)};
  const float sx[3] = {0.0f, k, k + 1.0f}, sw[3] = {k, 1.0f, T - k - 1.0f};
  const float dx[3] = {R.x, R.x + k, R.x + R.w - (T - k - 1.0f)};
  const float dw[3] = {k, std::max(0.0f, R.w - k - (T - k - 1.0f)), T - k - 1.0f};
  const float dy[3] = {R.y, R.y + k, R.y + R.h - (T - k - 1.0f)};
  const float dh[3] = {k, std::max(0.0f, R.h - k - (T - k - 1.0f)), T - k - 1.0f};
  for (int j = 0; j < 3; ++j) {
    for (int i = 0; i < 3; ++i) {
      if (dw[i] <= 0.0f || dh[j] <= 0.0f) continue;
      const SDL_FRect src {sx[i], sx[j], sw[i], sw[j]};
      const SDL_FRect dst {dx[i], dy[j], dw[i], dh[j]};
      const SDL_FPoint centre {pivot.x - dst.x, pivot.y - dst.y};
      SDL_RenderTextureRotated(renderer, tex, &src, &dst, degrees, &centre, SDL_FLIP_NONE);
    }
  }
  SDL_SetTextureAlphaMod(tex, 255);
  SDL_SetTextureColorMod(tex, 255, 255, 255);
}

// The off-screen picture an inner style is put together on, at least w x h.
inline SDL_Texture* layerStyleFadeTarget(SDL_Renderer* renderer, int w, int h) {
  LayerStyleCache& cache = layerStyleCacheFor(renderer);
  if (cache.fade && cache.fadeW >= w && cache.fadeH >= h) return cache.fade;
  if (cache.fade) SDL_DestroyTexture(cache.fade);
  cache.fadeW = std::max(cache.fadeW, (w + 255) / 256 * 256);
  cache.fadeH = std::max(cache.fadeH, (h + 255) / 256 * 256);
  cache.fade = deckboyCreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET, cache.fadeW, cache.fadeH);
  if (!cache.fade) cache.fadeW = cache.fadeH = 0;
  return cache.fade;
}

inline SDL_Texture* layerStyleWork(SDL_Renderer* renderer, int w, int h) {
  LayerStyleCache& cache = layerStyleCacheFor(renderer);
  if (cache.work && cache.workW >= w && cache.workH >= h) return cache.work;
  if (cache.work) SDL_DestroyTexture(cache.work);
  cache.workW = std::max(cache.workW, (w + 255) / 256 * 256);
  cache.workH = std::max(cache.workH, (h + 255) / 256 * 256);
  cache.work = deckboyCreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET,
                                    cache.workW, cache.workH);
  if (!cache.work) cache.workW = cache.workH = 0;
  return cache.work;
}

// ── FOLLOWING THE SHAPE (2026-12-20) ─────────────────────────────────────
//
// The box styles above are cut from a rounded rectangle, so on a title or a
// keyed clip they went round the picture's box, not round the letters or the
// figure. These cast them from the picture's own alpha instead, all on the
// card: the alpha copied into a white mask, softened by halving it down and
// running a few box passes there (shifted copies, added up), then drawn back
// up at full size in the style's colour. Custom blend modes do the copying;
// a renderer without them (SDL's software one) keeps the box.
inline SDL_Texture* layerStyleShapeTarget(SDL_Renderer* renderer, int slot, int w, int h) {
  LayerStyleCache& cache = layerStyleCacheFor(renderer);
  if (cache.shape[slot] && cache.shapeW[slot] >= w && cache.shapeH[slot] >= h) return cache.shape[slot];
  if (cache.shape[slot]) SDL_DestroyTexture(cache.shape[slot]);
  cache.shapeW[slot] = std::max(cache.shapeW[slot], (w + 255) / 256 * 256);
  cache.shapeH[slot] = std::max(cache.shapeH[slot], (h + 255) / 256 * 256);
  cache.shape[slot] = deckboyCreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET,
                                           cache.shapeW[slot], cache.shapeH[slot]);
  if (!cache.shape[slot]) {
    cache.shapeW[slot] = cache.shapeH[slot] = 0;
    return nullptr;
  }
  SDL_SetTextureScaleMode(cache.shape[slot], SDL_SCALEMODE_LINEAR);
  return cache.shape[slot];
}

// The colour left as it is, the alpha worked on: a copy, an add, a cut to
// what the picture does not cover, the larger of two.
inline SDL_BlendMode shapeBlendCopyAlpha() {
  static const SDL_BlendMode m = SDL_ComposeCustomBlendMode(SDL_BLENDFACTOR_ZERO, SDL_BLENDFACTOR_ONE, SDL_BLENDOPERATION_ADD,
                                                            SDL_BLENDFACTOR_ONE, SDL_BLENDFACTOR_ZERO, SDL_BLENDOPERATION_ADD);
  return m;
}
inline SDL_BlendMode shapeBlendAddAlpha() {
  static const SDL_BlendMode m = SDL_ComposeCustomBlendMode(SDL_BLENDFACTOR_ZERO, SDL_BLENDFACTOR_ONE, SDL_BLENDOPERATION_ADD,
                                                            SDL_BLENDFACTOR_ONE, SDL_BLENDFACTOR_ONE, SDL_BLENDOPERATION_ADD);
  return m;
}
inline SDL_BlendMode shapeBlendCutOutside() {
  static const SDL_BlendMode m = SDL_ComposeCustomBlendMode(SDL_BLENDFACTOR_ZERO, SDL_BLENDFACTOR_ONE, SDL_BLENDOPERATION_ADD,
                                                            SDL_BLENDFACTOR_ZERO, SDL_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
                                                            SDL_BLENDOPERATION_ADD);
  return m;
}
inline SDL_BlendMode shapeBlendMaxAlpha() {
  static const SDL_BlendMode m = SDL_ComposeCustomBlendMode(SDL_BLENDFACTOR_ONE, SDL_BLENDFACTOR_ONE, SDL_BLENDOPERATION_MAXIMUM,
                                                            SDL_BLENDFACTOR_ONE, SDL_BLENDFACTOR_ONE, SDL_BLENDOPERATION_MAXIMUM);
  return m;
}
// The picture's alpha times what is already there: the cut that keeps an
// inner style inside the picture's shape (and the rounded corners' cut).
// The same for a premultiplied picture: its colour is cut with its alpha.
inline SDL_BlendMode shapeBlendKeepInsidePremultiplied() {
  static const SDL_BlendMode m = SDL_ComposeCustomBlendMode(SDL_BLENDFACTOR_ZERO, SDL_BLENDFACTOR_SRC_ALPHA, SDL_BLENDOPERATION_ADD,
                                                            SDL_BLENDFACTOR_ZERO, SDL_BLENDFACTOR_SRC_ALPHA,
                                                            SDL_BLENDOPERATION_ADD);
  return m;
}
inline SDL_BlendMode shapeBlendKeepInside() {
  static const SDL_BlendMode m = SDL_ComposeCustomBlendMode(SDL_BLENDFACTOR_ZERO, SDL_BLENDFACTOR_ONE, SDL_BLENDOPERATION_ADD,
                                                            SDL_BLENDFACTOR_ZERO, SDL_BLENDFACTOR_SRC_ALPHA,
                                                            SDL_BLENDOPERATION_ADD);
  return m;
}

// The renderer's target, viewport, clip, draw colour and blend, put back
// when it goes out of scope.
struct RenderStateKeep {
  SDL_Renderer* r;
  SDL_Texture* target;
  SDL_Rect view {}, clip {};
  bool hadClip;
  Uint8 cr = 0, cg = 0, cb = 0, ca = 0;
  SDL_BlendMode blend = SDL_BLENDMODE_NONE;
  explicit RenderStateKeep(SDL_Renderer* renderer) : r(renderer), target(SDL_GetRenderTarget(renderer)),
                                                     hadClip(SDL_RenderClipEnabled(renderer)) {
    SDL_GetRenderViewport(r, &view);
    if (hadClip) SDL_GetRenderClipRect(r, &clip);
    SDL_GetRenderDrawColor(r, &cr, &cg, &cb, &ca);
    SDL_GetRenderDrawBlendMode(r, &blend);
  }
  ~RenderStateKeep() {
    SDL_SetRenderTarget(r, target);
    SDL_SetRenderViewport(r, &view);
    SDL_SetRenderClipRect(r, hadClip ? &clip : nullptr);
    SDL_SetRenderDrawColor(r, cr, cg, cb, ca);
    SDL_SetRenderDrawBlendMode(r, blend);
  }
};

// Point the renderer at `target` and fill it all with white at alpha `a`.
inline bool shapeBegin(SDL_Renderer* renderer, SDL_Texture* target, Uint8 a) {
  if (!SDL_SetRenderTarget(renderer, target)) return false;
  SDL_SetRenderViewport(renderer, nullptr);
  SDL_SetRenderClipRect(renderer, nullptr);
  SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_NONE);
  SDL_SetRenderDrawColor(renderer, 255, 255, 255, a);
  SDL_RenderClear(renderer);
  return true;
}

// The picture's shape in slot `slot`: a W x H white mask whose alpha is the
// picture's, drawn pw x ph at (m, m) -- or, `inverse`, everything it does not
// cover. False where the renderer cannot.
inline bool buildShapeMask(SDL_Renderer* renderer, SDL_Texture* texture, const SDL_FRect& src, SDL_FlipMode flip,
                           float pw, float ph, float m, int W, int H, bool inverse, int slot) {
  SDL_Texture* into = layerStyleShapeTarget(renderer, slot, W, H);
  if (!into) return false;
  RenderStateKeep keep(renderer);
  if (!shapeBegin(renderer, into, inverse ? 255 : 0)) return false;
  SDL_BlendMode had = SDL_BLENDMODE_BLEND;
  SDL_GetTextureBlendMode(texture, &had);
  float hadAlpha = 1.0f;
  SDL_GetTextureAlphaModFloat(texture, &hadAlpha);
  const bool ok = SDL_SetTextureBlendMode(texture, inverse ? shapeBlendCutOutside() : shapeBlendCopyAlpha());
  if (ok) {
    SDL_SetTextureAlphaModFloat(texture, 1.0f);
    const SDL_FRect at {m, m, pw, ph};
    SDL_RenderTextureRotated(renderer, texture, &src, &at, 0.0, nullptr, flip);
  }
  SDL_SetTextureBlendMode(texture, had);
  SDL_SetTextureAlphaModFloat(texture, hadAlpha);
  return ok;
}

// THE BORDER, ROUND THE SHAPE: the mask in slot `from` widened by `w`
// pixels into slot `into`, by laying it down sixteen times round a circle
// and keeping the larger alpha.
inline bool widenShapeMask(SDL_Renderer* renderer, int from, int into, int W, int H, float w) {
  LayerStyleCache& cache = layerStyleCacheFor(renderer);
  SDL_Texture* src = cache.shape[from];
  SDL_Texture* dst = layerStyleShapeTarget(renderer, into, W, H);
  if (!src || !dst) return false;
  RenderStateKeep keep(renderer);
  if (!shapeBegin(renderer, dst, 0)) return false;
  if (!SDL_SetTextureBlendMode(src, shapeBlendMaxAlpha())) return false;
  SDL_SetTextureAlphaModFloat(src, 1.0f);
  const SDL_FRect whole {0.0f, 0.0f, static_cast<float>(W), static_cast<float>(H)};
  const int rings = w > 3.0f ? 2 : 1;
  for (int ring = 1; ring <= rings; ++ring) {
    const float r = w * ring / rings;
    for (int k = 0; k < 16; ++k) {
      const double a = k * 3.14159265358979 / 8.0;
      const SDL_FRect at {static_cast<float>(r * std::cos(a)), static_cast<float>(r * std::sin(a)),
                          static_cast<float>(W), static_cast<float>(H)};
      SDL_RenderTexture(renderer, src, &whole, &at);
    }
  }
  SDL_RenderTexture(renderer, src, &whole, &whole);
  SDL_SetTextureBlendMode(src, SDL_BLENDMODE_BLEND);
  return true;
}

// THE SOFTENING: the W x H mask in slot `from`, blurred by about `radius`
// pixels with its alpha times `gain`. Returns the texture holding it at a
// reduced size (outW x outH, top left), to be drawn stretched over W x H.
inline SDL_Texture* blurShapeMask(SDL_Renderer* renderer, int from, int W, int H, double radius, double gain,
                                  int& outW, int& outH) {
  LayerStyleCache& cache = layerStyleCacheFor(renderer);
  SDL_Texture* cur = cache.shape[from];
  if (!cur) return nullptr;
  RenderStateKeep keep(renderer);
  int f = 1;
  while (f < 16 && f * 2 <= radius / 1.5) f *= 2;
  int cw = W, ch = H;
  int slot = 2;
  SDL_SetTextureScaleMode(cur, SDL_SCALEMODE_LINEAR);
  for (int step = f; step > 1; step /= 2) {
    const int nw = std::max(1, cw / 2), nh = std::max(1, ch / 2);
    SDL_Texture* dst = layerStyleShapeTarget(renderer, slot, nw, nh);
    if (!dst || !shapeBegin(renderer, dst, 0)) return nullptr;
    SDL_SetTextureBlendMode(cur, shapeBlendCopyAlpha());
    SDL_SetTextureAlphaModFloat(cur, 1.0f);
    const SDL_FRect s {0.0f, 0.0f, static_cast<float>(nw * 2), static_cast<float>(nh * 2)};
    const SDL_FRect d {0.0f, 0.0f, static_cast<float>(nw), static_cast<float>(nh)};
    SDL_RenderTexture(renderer, cur, &s, &d);
    cur = dst;
    cw = nw;
    ch = nh;
    slot = slot == 2 ? 3 : 2;
  }
  const double r = radius / f;
  const int k = std::clamp(static_cast<int>(std::lround(r * 0.6)), 1, 6);
  const int passes = 4;   // across, down, across, down
  for (int pass = 0; pass < passes; ++pass) {
    SDL_Texture* dst = layerStyleShapeTarget(renderer, slot, cw, ch);
    if (!dst || dst == cur || !shapeBegin(renderer, dst, 0)) return nullptr;
    SDL_SetTextureBlendMode(cur, shapeBlendAddAlpha());
    const double weight = (pass == passes - 1 ? gain : 1.0) / (2 * k + 1);
    SDL_SetTextureAlphaModFloat(cur, static_cast<float>(std::min(1.0, weight)));
    const int repeat = weight > 1.0 ? static_cast<int>(std::ceil(weight)) : 1;
    if (repeat > 1) SDL_SetTextureAlphaModFloat(cur, static_cast<float>(weight / repeat));
    const SDL_FRect s {0.0f, 0.0f, static_cast<float>(cw), static_cast<float>(ch)};
    for (int t = -k; t <= k; ++t) {
      const SDL_FRect d {pass % 2 == 0 ? static_cast<float>(t) : 0.0f, pass % 2 == 0 ? 0.0f : static_cast<float>(t),
                         static_cast<float>(cw), static_cast<float>(ch)};
      for (int n = 0; n < repeat; ++n) SDL_RenderTexture(renderer, cur, &s, &d);
    }
    SDL_SetTextureAlphaModFloat(cur, 1.0f);
    SDL_SetTextureBlendMode(cur, SDL_BLENDMODE_BLEND);
    cur = dst;
    slot = slot == 2 ? 3 : 2;
  }
  outW = cw;
  outH = ch;
  return cur;
}

// Draw a softened mask (or, `blurred` null, the mask in `slot` itself) in a
// colour over `box`, turned `degrees` about `pivot`.
inline void drawShapeMask(SDL_Renderer* renderer, SDL_Texture* tex, int tw, int th, const SDL_FRect& box,
                          std::uint32_t rgb, double alpha, SDL_BlendMode blend, double degrees, SDL_FPoint pivot) {
  if (!tex || alpha <= 0.0) return;
  SDL_SetTextureColorMod(tex, static_cast<Uint8>((rgb >> 16) & 255), static_cast<Uint8>((rgb >> 8) & 255),
                         static_cast<Uint8>(rgb & 255));
  SDL_SetTextureAlphaModFloat(tex, static_cast<float>(std::clamp(alpha, 0.0, 1.0)));
  SDL_SetTextureBlendMode(tex, blend);
  const SDL_FRect s {0.0f, 0.0f, static_cast<float>(tw), static_cast<float>(th)};
  const SDL_FPoint centre {pivot.x - box.x, pivot.y - box.y};
  SDL_RenderTextureRotated(renderer, tex, &s, &box, degrees, &centre, SDL_FLIP_NONE);
  SDL_SetTextureColorMod(tex, 255, 255, 255);
  SDL_SetTextureAlphaModFloat(tex, 1.0f);
  SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
}

// THE OUTSIDE STYLES, CAST BY THE SHAPE: the glow, the shadow and the border
// round what is in the picture. False when the renderer cannot (the caller
// then draws them round the box).
inline bool drawShapeOutside(SDL_Renderer* renderer, SDL_Texture* texture, const SDL_FRect& src, const SDL_FRect& dst,
                             double degrees, SDL_FlipMode flip, const deckboy::style::LayerStyle& st, double opacity,
                             double S) {
  const double light = st.shadowAngle * 3.14159265358979 / 180.0;
  const float bw = st.border ? static_cast<float>(st.borderSize * S) : 0.0f;
  const double g = st.glow ? st.glowSize * S : 0.0;
  const double sd = st.shadow ? st.shadowDistance * S : 0.0;
  const double sb = st.shadow ? st.shadowSoftness * S : 0.0;
  const float m = static_cast<float>(std::ceil(std::max({static_cast<double>(bw) + 2.0 * g, static_cast<double>(bw) + sd + 2.0 * sb}) + 4.0));
  const int W = (static_cast<int>(std::ceil(dst.w + 2.0f * m)) + 15) / 16 * 16;
  const int H = (static_cast<int>(std::ceil(dst.h + 2.0f * m)) + 15) / 16 * 16;
  if (W > 8192 || H > 8192) return false;
  if (!buildShapeMask(renderer, texture, src, flip, dst.w, dst.h, m, W, H, false, 0)) return false;
  int caster = 0;
  if (st.border) {
    if (!widenShapeMask(renderer, 0, 1, W, H, bw)) return false;
    caster = 1;   // the glow and the shadow are cast by the picture and its border
  }
  const SDL_FPoint pivot {dst.x + dst.w / 2.0f, dst.y + dst.h / 2.0f};
  const SDL_FRect box {dst.x - m, dst.y - m, static_cast<float>(W), static_cast<float>(H)};
  if (st.glow) {
    int tw = 0, th = 0;
    SDL_Texture* soft = blurShapeMask(renderer, caster, W, H, g, 2.0, tw, th);
    if (!soft) return false;
    drawShapeMask(renderer, soft, tw, th, box, st.glowColour, st.glowOpacity * opacity, SDL_BLENDMODE_BLEND, degrees, pivot);
  }
  if (st.shadow) {
    int tw = 0, th = 0;
    SDL_Texture* soft = blurShapeMask(renderer, caster, W, H, std::max(1.0, sb), 1.6, tw, th);
    if (!soft) return false;
    const float ox = static_cast<float>(sd * std::cos(light)), oy = static_cast<float>(sd * std::sin(light));
    const SDL_FRect at {box.x + ox, box.y + oy, box.w, box.h};
    drawShapeMask(renderer, soft, tw, th, at, st.shadowColour, st.shadowOpacity * opacity, SDL_BLENDMODE_BLEND, degrees,
                  SDL_FPoint {pivot.x + ox, pivot.y + oy});
  }
  if (st.border) {
    LayerStyleCache& cache = layerStyleCacheFor(renderer);
    drawShapeMask(renderer, cache.shape[1], W, H, box, st.borderColour, opacity, SDL_BLENDMODE_BLEND, degrees, pivot);
  }
  return true;
}

// THE INNER STYLES, ROUND THE SHAPE, onto the W x H picture now being put
// together (the renderer's target): the inner glow, the inner shadow and the
// bevel come in from the edge of what is in the picture, not from its box.
inline bool drawShapeInside(SDL_Renderer* renderer, SDL_Texture* texture, const SDL_FRect& src, SDL_FlipMode flip,
                            int pw, int ph, const deckboy::style::LayerStyle& st, double S) {
  const double light = st.shadowAngle * 3.14159265358979 / 180.0;
  const double reach = std::max({st.innerGlow ? 2.0 * st.innerGlowSize * S : 0.0,
                                 st.innerShadow ? st.innerDistance * S + 2.0 * st.innerSoftness * S : 0.0,
                                 st.bevel ? 4.0 * st.bevelSize * S : 0.0});
  const float m = static_cast<float>(std::ceil(reach + 4.0));
  const int W = (static_cast<int>(std::ceil(pw + 2.0f * m)) + 15) / 16 * 16;
  const int H = (static_cast<int>(std::ceil(ph + 2.0f * m)) + 15) / 16 * 16;
  if (W > 8192 || H > 8192) return false;
  if (!buildShapeMask(renderer, texture, src, flip, static_cast<float>(pw), static_cast<float>(ph), m, W, H, true, 1)) {
    return false;
  }
  const SDL_FRect box {-m, -m, static_cast<float>(W), static_cast<float>(H)};
  const SDL_FPoint mid {pw / 2.0f, ph / 2.0f};
  if (st.innerGlow) {
    int tw = 0, th = 0;
    SDL_Texture* soft = blurShapeMask(renderer, 1, W, H, std::max(1.0, st.innerGlowSize * S), 1.0, tw, th);
    if (!soft) return false;
    drawShapeMask(renderer, soft, tw, th, box, st.innerGlowColour, st.innerGlowOpacity, SDL_BLENDMODE_ADD, 0.0, mid);
  }
  if (st.innerShadow) {
    int tw = 0, th = 0;
    SDL_Texture* soft = blurShapeMask(renderer, 1, W, H, std::max(1.0, st.innerSoftness * S), 1.0, tw, th);
    if (!soft) return false;
    const float d = static_cast<float>(st.innerDistance * S);
    const SDL_FRect at {box.x + d * static_cast<float>(std::cos(light)), box.y + d * static_cast<float>(std::sin(light)),
                        box.w, box.h};
    drawShapeMask(renderer, soft, tw, th, at, 0x000000, st.innerOpacity, SDL_BLENDMODE_BLEND, 0.0, mid);
  }
  if (st.bevel) {
    int tw = 0, th = 0;
    const double s = std::max(1.0, st.bevelSize * S);
    SDL_Texture* soft = blurShapeMask(renderer, 1, W, H, s, 1.0, tw, th);
    if (!soft) return false;
    const float lx = -static_cast<float>(s * std::cos(light)), ly = -static_cast<float>(s * std::sin(light));
    drawShapeMask(renderer, soft, tw, th, SDL_FRect {box.x - lx, box.y - ly, box.w, box.h}, 0xFFFFFF,
                  st.bevelStrength * 0.8, SDL_BLENDMODE_ADD, 0.0, mid);
    drawShapeMask(renderer, soft, tw, th, SDL_FRect {box.x + lx, box.y + ly, box.w, box.h}, 0x000000,
                  st.bevelStrength * 0.8, SDL_BLENDMODE_BLEND, 0.0, mid);
  }
  return true;
}

// THE ROUNDED CORNERS WITHOUT A CUSTOM BLEND: the top-left w x h of `tex`
// drawn into `dst` as a rounded rectangle of triangles (8 steps a corner),
// turned `degrees` about `pivot`. Every SDL renderer draws geometry, the
// software one included, which has no custom blend modes for the cut above.
inline bool drawRoundedTexture(SDL_Renderer* renderer, SDL_Texture* tex, int w, int h, const SDL_FRect& dst,
                               int radius, double degrees, SDL_FPoint pivot) {
  float tw = 0.0f, th = 0.0f;
  if (!SDL_GetTextureSize(tex, &tw, &th) || tw <= 0.0f || th <= 0.0f) return false;
  const float r = std::min({static_cast<float>(radius), dst.w / 2.0f, dst.h / 2.0f});
  const float c = static_cast<float>(std::cos(degrees * 3.14159265358979 / 180.0));
  const float sn = static_cast<float>(std::sin(degrees * 3.14159265358979 / 180.0));
  float am = 1.0f;
  SDL_GetTextureAlphaModFloat(tex, &am);
  auto vertex = [&](float lx, float ly) {   // lx, ly: inside dst, from its top left
    const float x = dst.x + lx - pivot.x, y = dst.y + ly - pivot.y;
    SDL_Vertex v;
    v.position = SDL_FPoint {pivot.x + x * c - y * sn, pivot.y + x * sn + y * c};
    v.color = SDL_FColor {1.0f, 1.0f, 1.0f, am};   // geometry takes its fade from the vertices
    v.tex_coord = SDL_FPoint {lx / dst.w * static_cast<float>(w) / tw, ly / dst.h * static_cast<float>(h) / th};
    return v;
  };
  std::vector<SDL_Vertex> verts;
  verts.push_back(vertex(dst.w / 2.0f, dst.h / 2.0f));
  const float cxs[4] = {dst.w - r, r, r, dst.w - r}, cys[4] = {dst.h - r, dst.h - r, r, r};
  for (int k = 0; k < 4; ++k) {   // bottom right, bottom left, top left, top right
    for (int step = 0; step <= 8; ++step) {
      const double a = (k * 90.0 + step * 90.0 / 8.0) * 3.14159265358979 / 180.0;
      verts.push_back(vertex(cxs[k] + r * static_cast<float>(std::cos(a)), cys[k] + r * static_cast<float>(std::sin(a))));
    }
  }
  std::vector<int> idx;
  const int ring = static_cast<int>(verts.size()) - 1;
  for (int i = 1; i <= ring; ++i) {
    idx.push_back(0);
    idx.push_back(i);
    idx.push_back(i == ring ? 1 : i + 1);
  }
  return SDL_RenderGeometry(renderer, tex, verts.data(), static_cast<int>(verts.size()), idx.data(),
                            static_cast<int>(idx.size()));
}

// The picture with its styles, in place. False when it could not be done
// (the caller then draws the plain picture).
inline bool drawStyledLayer(SDL_Renderer* renderer, SDL_Texture* texture, const SDL_FRect& src, const SDL_FRect& dst,
                     double degrees, SDL_FlipMode flip, SDL_BlendMode blendMode,
                     const deckboy::style::LayerStyle& st, double opacity = 1.0) {
  // `opacity`: the whole layer's, for a picture fading in or out (the
  // engine's crossfade). The outside styles fade with it, and the picture
  // is put together at full strength and faded as one.
  opacity = std::clamp(opacity, 0.0, 1.0);
  const double S = std::max(1.0, static_cast<double>(std::min(dst.w, dst.h)));
  // A FADING LAYER IS FADED AS ONE. The border, glow and shadow are filled
  // shapes under the picture: faded each on its own, the half-clear picture
  // showed the half-strong shape through it, and a styled cell going off air
  // turned the border's colour (a group's mosaic, 2026-12-06). So the whole
  // layer is put together at full strength off screen, then drawn once at
  // the fade. Only while it fades; a layer at full strength draws direct.
  if (opacity < 0.999 && opacity > 0.0 && blendMode == SDL_BLENDMODE_BLEND) {
    const double reach = (st.border ? st.borderSize * S : 0.0) +
                         (st.glow ? 2.0 * st.glowSize * S + 2.0 : 0.0) +
                         (st.shadow ? st.shadowDistance * S + 2.0 * st.shadowSoftness * S + 2.0 : 0.0) + 4.0;
    const double span = std::hypot(dst.w, dst.h) + 2.0 * reach;   // room for any turn
    const int side = static_cast<int>(std::ceil(span));
    if (SDL_Texture* layer = side <= 8192 ? layerStyleFadeTarget(renderer, side, side) : nullptr) {
      SDL_Texture* before = SDL_GetRenderTarget(renderer);
      SDL_Rect clip {};
      const bool hadClip = SDL_RenderClipEnabled(renderer);
      if (hadClip) SDL_GetRenderClipRect(renderer, &clip);
      SDL_Rect view {};
      SDL_GetRenderViewport(renderer, &view);
      if (SDL_SetRenderTarget(renderer, layer)) {
        SDL_SetRenderViewport(renderer, nullptr);
        SDL_SetRenderClipRect(renderer, nullptr);
        Uint8 cr = 0, cg = 0, cb = 0, ca = 0;
        SDL_GetRenderDrawColor(renderer, &cr, &cg, &cb, &ca);
        SDL_BlendMode drawBlend = SDL_BLENDMODE_NONE;
        SDL_GetRenderDrawBlendMode(renderer, &drawBlend);
        SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_NONE);
        SDL_SetRenderDrawColor(renderer, 0, 0, 0, 0);
        const SDL_FRect box {0.0f, 0.0f, static_cast<float>(side), static_cast<float>(side)};
        SDL_RenderFillRect(renderer, &box);
        SDL_SetRenderDrawColor(renderer, cr, cg, cb, ca);
        SDL_SetRenderDrawBlendMode(renderer, drawBlend);
        const SDL_FRect local {static_cast<float>(side / 2.0 - dst.w / 2.0), static_cast<float>(side / 2.0 - dst.h / 2.0),
                               dst.w, dst.h};
        // into a clear target the colours land multiplied by their alpha
        const bool drawn = drawStyledLayer(renderer, texture, src, local, degrees, flip, SDL_BLENDMODE_BLEND, st, 1.0);
        SDL_SetRenderTarget(renderer, before);
        SDL_SetRenderViewport(renderer, &view);
        SDL_SetRenderClipRect(renderer, hadClip ? &clip : nullptr);
        if (drawn) {
          const float op = static_cast<float>(opacity);
          SDL_SetTextureBlendMode(layer, SDL_BLENDMODE_BLEND_PREMULTIPLIED);
          SDL_SetTextureColorModFloat(layer, op, op, op);
          SDL_SetTextureAlphaModFloat(layer, op);
          const SDL_FPoint centre {dst.x + dst.w / 2.0f, dst.y + dst.h / 2.0f};
          const SDL_FRect at {centre.x - side / 2.0f, centre.y - side / 2.0f, static_cast<float>(side), static_cast<float>(side)};
          SDL_RenderTexture(renderer, layer, &box, &at);
          SDL_SetTextureColorModFloat(layer, 1.0f, 1.0f, 1.0f);
          SDL_SetTextureAlphaModFloat(layer, 1.0f);
          return true;
        }
      }
    }
  }
  const int radius = st.rounded ? static_cast<int>(std::lround(std::clamp(st.radius, 0.0, 0.5) * S)) : 0;
  const SDL_FPoint pivot {dst.x + dst.w / 2.0f, dst.y + dst.h / 2.0f};
  const double light = st.shadowAngle * 3.14159265358979 / 180.0;   // the one light: shadows fall this way

  // ---- outside, first --------------------------------------------------
  // THE GLOW AND THE SHADOW ARE CAST BY THE WHOLE SHAPE, the border included:
  // cast by the bare picture, the glow sat under the border and was gone,
  // and the shadow began inside it (seen 2026-12-05).
  const float bw = st.border ? static_cast<float>(st.borderSize * S) : 0.0f;
  const SDL_FRect outer {dst.x - bw, dst.y - bw, dst.w + 2.0f * bw, dst.h + 2.0f * bw};
  const int outerRadius = radius > 0 ? radius + static_cast<int>(std::lround(bw)) : 0;
  // Round the picture's shape where it is to follow it (followsShape), and
  // round the box where the renderer cannot.
  const bool shapeOutside = st.followsShape() && st.anyOuter() &&
                            drawShapeOutside(renderer, texture, src, dst, degrees, flip, st, opacity, S);
  if (shapeOutside) {
  } else if (st.glow) {
    const int g = static_cast<int>(std::lround(st.glowSize * S));
    drawLayerStyleShape(renderer, outer, outerRadius, g, 2 * g + 2, false, st.glowColour, st.glowOpacity * opacity,
                        SDL_BLENDMODE_BLEND, degrees, pivot);
  }
  if (st.shadow && !shapeOutside) {
    const float d = static_cast<float>(st.shadowDistance * S);
    const SDL_FRect at {outer.x + d * static_cast<float>(std::cos(light)), outer.y + d * static_cast<float>(std::sin(light)),
                        outer.w, outer.h};
    const int b = static_cast<int>(std::lround(st.shadowSoftness * S));
    drawLayerStyleShape(renderer, at, outerRadius, b, 2 * b + 2, false, st.shadowColour, st.shadowOpacity * opacity,
                        SDL_BLENDMODE_BLEND, degrees, SDL_FPoint {pivot.x + (at.x - outer.x), pivot.y + (at.y - outer.y)});
  }
  if (st.border && !shapeOutside) {
    const float w = static_cast<float>(st.borderSize * S);
    const SDL_FRect around {dst.x - w, dst.y - w, dst.w + 2.0f * w, dst.h + 2.0f * w};
    drawLayerStyleShape(renderer, around, radius > 0 ? radius + static_cast<int>(std::lround(w)) : 0, 0, 1, false,
                        st.borderColour, opacity, SDL_BLENDMODE_BLEND, degrees, pivot);
  }

  // ---- the picture ------------------------------------------------------
  if (!st.anyInner()) {
    float had = 1.0f;
    SDL_GetTextureAlphaModFloat(texture, &had);
    SDL_SetTextureAlphaModFloat(texture, had * static_cast<float>(opacity));
    SDL_SetTextureBlendMode(texture, blendMode);
    SDL_RenderTextureRotated(renderer, texture, &src, &dst, degrees, &pivotRel(dst, pivot), flip);
    SDL_SetTextureAlphaModFloat(texture, had);
    return true;
  }
  const int W = std::max(1, static_cast<int>(std::lround(dst.w)));
  const int H = std::max(1, static_cast<int>(std::lround(dst.h)));
  SDL_Texture* work = layerStyleWork(renderer, W, H);
  if (!work) return false;
  SDL_Texture* before = SDL_GetRenderTarget(renderer);
  if (!SDL_SetRenderTarget(renderer, work)) return false;
  SDL_SetRenderViewport(renderer, nullptr);
  SDL_SetRenderClipRect(renderer, nullptr);
  Uint8 cr = 0, cg = 0, cb = 0, ca = 0;
  SDL_GetRenderDrawColor(renderer, &cr, &cg, &cb, &ca);
  SDL_BlendMode drawBlend = SDL_BLENDMODE_NONE;
  SDL_GetRenderDrawBlendMode(renderer, &drawBlend);
  SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_NONE);
  SDL_SetRenderDrawColor(renderer, 0, 0, 0, 0);
  SDL_RenderClear(renderer);
  const SDL_FRect whole {0.0f, 0.0f, static_cast<float>(W), static_cast<float>(H)};
  const SDL_FPoint mid {W / 2.0f, H / 2.0f};
  // The picture, copied in alpha and all.
  SDL_BlendMode texBlend = SDL_BLENDMODE_BLEND;
  SDL_GetTextureBlendMode(texture, &texBlend);
  SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_NONE);
  float pictureAlpha = 1.0f;
  SDL_GetTextureAlphaModFloat(texture, &pictureAlpha);
  SDL_SetTextureAlphaModFloat(texture, 1.0f);   // composed whole; faded below, as one
  SDL_RenderTextureRotated(renderer, texture, &src, &whole, 0.0, nullptr, flip);
  SDL_SetTextureAlphaModFloat(texture, pictureAlpha);
  SDL_SetTextureBlendMode(texture, texBlend);
  SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
  if (st.overlay) {
    const std::uint32_t c = st.overlayColour;
    SDL_SetRenderDrawColor(renderer, static_cast<Uint8>((c >> 16) & 255), static_cast<Uint8>((c >> 8) & 255),
                           static_cast<Uint8>(c & 255), static_cast<Uint8>(std::lround(st.overlayOpacity * 255.0)));
    SDL_RenderFillRect(renderer, &whole);
  }
  if (st.gradient) {
    // A linear gradient is affine, so its four corners' colours, shaded
    // across two triangles, draw it exactly.
    const double a = st.gradientAngle * 3.14159265358979 / 180.0;
    const double ux = std::cos(a), uy = std::sin(a);
    const double half = (std::fabs(W * ux) + std::fabs(H * uy)) / 2.0;
    auto colourAt = [&](float x, float y) {
      const double t = std::clamp(0.5 + ((x - mid.x) * ux + (y - mid.y) * uy) / (2.0 * std::max(1.0, half)), 0.0, 1.0);
      auto ch = [&](int shift) {
        const double f = static_cast<double>((st.gradientFrom >> shift) & 255), g = static_cast<double>((st.gradientTo >> shift) & 255);
        return static_cast<float>((f + (g - f) * t) / 255.0);
      };
      return SDL_FColor {ch(16), ch(8), ch(0), static_cast<float>(st.gradientOpacity)};
    };
    const SDL_FPoint p[4] = {{0, 0}, {static_cast<float>(W), 0}, {static_cast<float>(W), static_cast<float>(H)},
                             {0, static_cast<float>(H)}};
    SDL_Vertex v[4];
    for (int i = 0; i < 4; ++i) v[i] = SDL_Vertex {p[i], colourAt(p[i].x, p[i].y), SDL_FPoint {0, 0}};
    const int idx[6] = {0, 1, 2, 0, 2, 3};
    SDL_RenderGeometry(renderer, nullptr, v, 4, idx, 6);
  }
  const bool shapeInside = st.followsShape() && (st.innerGlow || st.innerShadow || st.bevel) &&
                           drawShapeInside(renderer, texture, src, flip, W, H, st, S);
  if (st.innerGlow && !shapeInside) {
    const int g = static_cast<int>(std::lround(st.innerGlowSize * S));
    drawLayerStyleShape(renderer, whole, radius, g, 2 * g + 2, true, st.innerGlowColour, st.innerGlowOpacity,
                        SDL_BLENDMODE_ADD, 0.0, mid);
  }
  if (st.innerShadow && !shapeInside) {
    const float d = static_cast<float>(st.innerDistance * S);
    const float ox = d * static_cast<float>(std::cos(light)), oy = d * static_cast<float>(std::sin(light));
    const int b = static_cast<int>(std::lround(st.innerSoftness * S));
    const SDL_FRect at {ox, oy, whole.w, whole.h};
    drawLayerStyleShape(renderer, at, radius, b, 2 * b + static_cast<int>(std::ceil(std::max(std::fabs(ox), std::fabs(oy)))) + 2,
                        true, 0x000000, st.innerOpacity, SDL_BLENDMODE_BLEND, 0.0, mid);
  }
  if (st.bevel && !shapeInside) {
    // Lit from where the shadows come from: the edge facing the light
    // brightens, the far edge darkens.
    const float s = static_cast<float>(std::max(1.0, st.bevelSize * S));
    const float lx = -s * static_cast<float>(std::cos(light)), ly = -s * static_cast<float>(std::sin(light));
    const int b = static_cast<int>(std::lround(s));
    const int m = 3 * b + 2;
    drawLayerStyleShape(renderer, SDL_FRect {-lx, -ly, whole.w, whole.h}, radius, b, m, true, 0xFFFFFF,
                        st.bevelStrength * 0.8, SDL_BLENDMODE_ADD, 0.0, mid);
    drawLayerStyleShape(renderer, SDL_FRect {lx, ly, whole.w, whole.h}, radius, b, m, true, 0x000000,
                        st.bevelStrength * 0.8, SDL_BLENDMODE_BLEND, 0.0, mid);
  }
  // FOLLOWING THE SHAPE, what was laid over the picture stays inside it: the
  // overlay, the gradient and the inner styles were drawn over the whole box,
  // and the picture's own alpha now cuts them back to what is in it.
  if (st.followsShape() &&
      SDL_SetTextureBlendMode(texture, blendMode == SDL_BLENDMODE_BLEND_PREMULTIPLIED ? shapeBlendKeepInsidePremultiplied()
                                                                                    : shapeBlendKeepInside())) {
    float a = 1.0f;
    SDL_GetTextureAlphaModFloat(texture, &a);
    SDL_SetTextureAlphaModFloat(texture, 1.0f);
    SDL_RenderTextureRotated(renderer, texture, &src, &whole, 0.0, nullptr, flip);
    SDL_SetTextureAlphaModFloat(texture, a);
    SDL_SetTextureBlendMode(texture, texBlend);
  }
  bool cornersCut = radius <= 0;
  if (radius > 0) {
    // The corners: the picture's alpha times the rounded shape's, its colour
    // left alone. A renderer that cannot blend this way (SDL's software
    // renderer has no custom blend modes) is drawn as a rounded shape below.
    static const SDL_BlendMode kCut = SDL_ComposeCustomBlendMode(
      SDL_BLENDFACTOR_ZERO, SDL_BLENDFACTOR_ONE, SDL_BLENDOPERATION_ADD,
      SDL_BLENDFACTOR_ZERO, SDL_BLENDFACTOR_SRC_ALPHA, SDL_BLENDOPERATION_ADD);
    const int inner = std::clamp(1, 0, std::max(0, std::min(W, H) / 2 - radius - 1));
    if (SDL_Texture* mask = layerStyleSoftShape(renderer, std::min(radius, std::min(W, H) / 2), 0, 1, false, inner);
        mask && SDL_SetTextureBlendMode(mask, kCut)) {
      drawLayerStyleShape(renderer, whole, radius, 0, 1, false, 0xFFFFFF, 1.0, kCut, 0.0, mid);
      cornersCut = true;
    }
  }
  SDL_SetRenderDrawColor(renderer, cr, cg, cb, ca);
  SDL_SetRenderDrawBlendMode(renderer, drawBlend);
  SDL_SetRenderTarget(renderer, before);
  SDL_SetTextureBlendMode(work, blendMode);
  SDL_SetTextureAlphaModFloat(work, pictureAlpha * static_cast<float>(opacity));
  if (!cornersCut && drawRoundedTexture(renderer, work, W, H, dst, radius, degrees, pivot)) {
    SDL_SetTextureAlphaModFloat(work, 1.0f);
    return true;
  }
  SDL_RenderTextureRotated(renderer, work, &whole, &dst, degrees, &pivotRel(dst, pivot), SDL_FLIP_NONE);
  SDL_SetTextureAlphaModFloat(work, 1.0f);
  return true;
}

inline const SDL_FPoint& pivotRel(const SDL_FRect& dst, SDL_FPoint pivot) {
  thread_local SDL_FPoint rel;
  rel = SDL_FPoint {pivot.x - dst.x, pivot.y - dst.y};
  return rel;
}

}  // namespace deckboy::render
