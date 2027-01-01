// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// gpu_effects.hlsl -- picture effects on the graphics card (engine/gpu_effects.cpp).
//
// THE CPU VERSION IS THE REFERENCE. Every kernel here is core/cue_effects.hpp's
// effect of the same name, step for step, in float where that is in double;
// tools/check_gpu_effects.py runs both on the same pictures and fails on a
// difference. Anything an effect works out once per frame (a table, a matrix,
// a hash seed) is worked out on the CPU by the same code and passed in, so the
// GPU only does the per-pixel part.
//
// One source, three targets, as gpu_scopes.hlsl: Direct3D 11 compiles it at
// run time (cs_5_0); SDL_GPU's Direct3D 12 and Vulkan take DXIL and SPIR-V
// from tools/build_effects_shaders.py; Metal's copy is gpu_effects.metal, line
// for line. Edit both, then run the script.
//
// Bindings, in SDL_GPU's compute order: two sampled textures (the picture, and
// an auxiliary one: a reduced copy, tile averages), the read-write output, the
// uniforms. Every kernel declares the whole layout so one set fits them all.
#if defined(__spirv__)
#define BINDING(slot, set) [[vk::binding(slot, set)]]
#define COMBINED [[vk::combinedImageSampler]]
#define SPACE(n)
#define RGBA8 [[vk::image_format("rgba8")]]
#elif defined(SDL_GPU_D3D12)
#define BINDING(slot, set)
#define COMBINED
#define SPACE(n) , space##n
#define RGBA8
#else
#define BINDING(slot, set)
#define COMBINED
#define SPACE(n)
#define RGBA8
#endif

COMBINED BINDING(0, 0) Texture2D<float4> src : register(t0 SPACE(0));
COMBINED BINDING(0, 0) SamplerState srcSampler : register(s0 SPACE(0));
COMBINED BINDING(1, 0) Texture2D<float4> aux : register(t1 SPACE(0));
COMBINED BINDING(1, 0) SamplerState auxSampler : register(s1 SPACE(0));
// A THIRD sampled texture, for Mega Ripple's three kernels only (their
// pipelines are made with three; every other kernel's with two, and never
// reads it): the water grid, RGBA32F.
COMBINED BINDING(2, 0) Texture2D<float4> table : register(t2 SPACE(0));
COMBINED BINDING(2, 0) SamplerState tableSampler : register(s2 SPACE(0));
RGBA8 BINDING(0, 1) RWTexture2D<unorm float4> dst : register(u0 SPACE(1));
BINDING(0, 2) cbuffer Params : register(b0 SPACE(2)) {
  uint kind; uint width; uint height; uint frame;   // width/height: the OUTPUT
  uint srcW; uint srcH; uint auxW; uint auxH;
  int i0; int i1; int i2; int i3;
  float amt; float pA; float pB; float pC;
  float pD; float f0; float f1; float f2;
  float f3; float f4; float f5; float f6;
  float f7; float f8; float f9; float f10;
  float f11; float f12; float f13; float f14;
  uint4 lut[48];      // 768 bytes: three 256-entry channel tables
  float4 tab[64];     // 256 floats: glow's knee (kept small: 9 KB of uniforms
                      // a pass came through Vulkan cut short)
};

// Kinds (gpu_effects.cpp, GpuKind).
#define K_LUT 1
#define K_THRESHOLD 2
#define K_COLOUR 3
#define K_COLOUR_REPLACE 4
#define K_VIGNETTE 5
#define K_GRAIN 6
#define K_CHANNEL_OFFSET 7
#define K_MIRROR 8
#define K_LUMA_KEY 9
#define K_EDGES 10
#define K_WARP 11
#define K_MOSAIC 12
#define K_MIX 13
#define K_BREATH 14

uint lutByte(uint i) {
  const uint word = lut[i >> 4][(i >> 2) & 3];
  return (word >> ((i & 3) * 8)) & 255;
}
float tabAt(uint i) { return tab[i >> 2][i & 3]; }
uint4 texel(int x, int y) { return uint4(src.Load(int3(x, y, 0)) * 255.0 + 0.5); }
uint4 auxTexel(int x, int y) { return uint4(aux.Load(int3(x, y, 0)) * 255.0 + 0.5); }
// detail::clamp8: clamp, then TRUNCATE (static_cast), as the CPU does.
float clamp8(float v) { return floor(clamp(v, 0.0, 255.0)); }
void put(uint2 at, float4 bytes) { dst[at] = bytes / 255.0; }
float smoothstep01(float e0, float e1, float x) {
  const float t = clamp((x - e0) / (e1 - e0), 0.0, 1.0);
  return t * t * (3.0 - 2.0 * t);
}
uint xorshift(uint h) { h ^= h << 13; h ^= h >> 17; h ^= h << 5; return h; }
// Lightspeed's two radial tables, one entry each, as the CPU builds them
// (1024 entries, i / 1023 of the way out): where the light came from, and its
// Doppler gain. f6 beta, f7 gamma, f8 half the field of view, f2 maxR.
float boostRadius(int i) {
  const float cosSeen = cos(float(i) / 1023.0 * f8);
  const float denom = 1.0 - f6 * cosSeen;
  const float cosRest = clamp((cosSeen - f6) / (abs(denom) < 1e-6 ? 1e-6 : denom), -1.0, 1.0);
  return acos(cosRest) / f8 * f2;
}
float boostGain(int i) {
  const float cosSeen = cos(float(i) / 1023.0 * f8);
  const float doppler = 1.0 / max(1e-6, f7 * (1.0 - f6 * cosSeen));
  return tanh((doppler - 1.0) * 1.2) * pB;
}
// std::lround: halves away from zero (HLSL's round() goes to even).
int lroundf(float v) { return int(sign(v) * floor(abs(v) + 0.5)); }

// ---- one output pixel from the picture ------------------------------------
[numthreads(8, 8, 1)]
void pointMain(uint3 id : SV_DispatchThreadID) {
  if (id.x >= width || id.y >= height) return;
  const int x = int(id.x), y = int(id.y);
  const uint4 p = texel(x, y);
  float4 o = float4(p);
  if (kind == K_LUT) {
    // i0 > 0: scanlines -- only every other band of i0 / 2 rows.
    if (i0 <= 0 || ((y / (i0 / 2)) & 1) != 0) {
      o.r = lutByte(p.r); o.g = lutByte(256 + p.g); o.b = lutByte(512 + p.b);
    }
  } else if (kind == K_THRESHOLD) {
    const float luma = p.r * 0.299 + p.g * 0.587 + p.b * 0.114;
    const float3 v = float3(p.rgb);
    const float3 lit = floor(clamp(v * (1.0 - amt) + 255.0 * amt, 0.0, 255.0));
    const float3 dark = floor(clamp(v * (1.0 - amt), 0.0, 255.0));
    if (f1 <= 0.5) {
      if (luma >= f0) o.rgb = lit; else o.rgb = dark;
    } else {
      const float t = clamp((luma - (f0 - f1)) / (2.0 * f1), 0.0, 1.0);
      const float eased = t * t * (3.0 - 2.0 * t);
      o.rgb = floor(clamp(dark * (1.0 - eased) + lit * eased, 0.0, 255.0));
    }
  } else if (kind == K_COLOUR) {
    const float3 c0 = float3(p.rgb) / 255.0;
    float3 c = float3(f0 * c0.r + f1 * c0.g + f2 * c0.b,
                      f3 * c0.r + f4 * c0.g + f5 * c0.b,
                      f6 * c0.r + f7 * c0.g + f8 * c0.b);
    const float luma = 0.2126 * c.r + 0.7152 * c.g + 0.0722 * c.b;
    c = luma + (c - luma) * f12;
    if (f13 > 0.0) {
      const float reach = clamp(min(luma, 1.0 - luma) * 2.0, 0.0, 1.0);
      c += (luma + float3(f9, f10, f11) * reach - c) * f13;
    }
    o.rgb = floor(clamp((c0 + (c - c0) * amt) * 255.0 + 0.5, 0.0, 255.0));
  } else if (kind == K_COLOUR_REPLACE) {
    const int r = int(p.r), g = int(p.g), b = int(p.b);
    const int mx = max(r, max(g, b));
    const int mn = min(r, min(g, b));
    const int c = mx - mn;
    if (c >= 6) {
      const float inv = 1.0 / float(c);
      float h = mx == r ? float(g - b) * inv : mx == g ? 2.0 + float(b - r) * inv : 4.0 + float(r - g) * inv;
      h *= 1.0 / 6.0;
      if (h < 0.0) h += 1.0;
      float d = abs(h - f0);
      if (d > 0.5) d = 1.0 - d;
      if (d < f2 + f3) {
        float weight = smoothstep01(6.0, 40.0, float(c)) * amt;
        if (d > f2) {
          const float t = (d - f2) / f3;
          weight *= 1.0 - t * t * (3.0 - 2.0 * t);
        }
        float turned = h + f1;
        turned -= floor(turned);
        const float sector = turned * 6.0;
        const int i = min(5, int(sector));
        const float rise = float(mn) + float(c) * (sector - float(i));
        const float fall = float(mx) + float(mn) - rise;
        const float hi = float(mx), lo = float(mn);
        const float nr = i == 0 || i == 5 ? hi : i == 1 ? fall : i == 4 ? rise : lo;
        const float ng = i == 1 || i == 2 ? hi : i == 0 ? rise : i == 3 ? fall : lo;
        const float nb = i == 3 || i == 4 ? hi : i == 2 ? rise : i == 5 ? fall : lo;
        o.r = floor(float(r) + (nr - float(r)) * weight + 0.5);
        o.g = floor(float(g) + (ng - float(g)) * weight + 0.5);
        o.b = floor(float(b) + (nb - float(b)) * weight + 0.5);
      }
    }
  } else if (kind == K_VIGNETTE) {
    const float dx = x - f0, dy = y - f1;
    const float r = sqrt(dx * dx + dy * dy) / f2 / f3;
    const float shaped = f4 == 2.0 ? r * r : pow(clamp(r, 0.0, 4.0), f4);
    const float gain = 1.0 - amt * clamp(shaped, 0.0, 1.0);
    o.rgb = floor(clamp(float3(p.rgb) * gain, 0.0, 255.0));
  } else if (kind == K_GRAIN) {
    const uint cell = i1 == 1 ? uint(y) * width + uint(x) : uint(y / i1) * width + uint(x / i1);
    uint h = cell ^ uint(i0);
    h = xorshift(h);
    const float n = (float(h & 0xFFFF) / 32768.0 - 1.0) * f0;
    if (pB <= 0.0005) {
      o.rgb = floor(clamp(float3(p.rgb) + n, 0.0, 255.0));
    } else {
      [unroll] for (uint c = 0; c < 3; ++c) {
        const uint hc = xorshift(h ^ (c * 0x9E3779B9u));
        const float nc = (float(hc & 0xFFFF) / 32768.0 - 1.0) * f0;
        o[c] = floor(clamp(float(p[c]) + n * (1.0 - pB) + nc * pB, 0.0, 255.0));
      }
    }
  } else if (kind == K_CHANNEL_OFFSET) {
    // Byte 2 from one side, byte 0 from the other, as the CPU does.
    if (i2 != 0) {
      o.b = texel(clamp(x + i0, 0, int(width) - 1), y).b;
      o.r = texel(clamp(x - i0, 0, int(width) - 1), y).r;
    } else {
      const int ox = lroundf(f0), oy = lroundf(f1);
      o.b = texel(clamp(x + ox, 0, int(width) - 1), clamp(y + oy, 0, int(height) - 1)).b;
      o.r = texel(clamp(x - ox, 0, int(width) - 1), clamp(y - oy, 0, int(height) - 1)).r;
      if (i1 != 0) {
        o.g = texel(clamp(x + lroundf(f1 * pB), 0, int(width) - 1),
                    clamp(y - lroundf(f0 * pB), 0, int(height) - 1)).g;
      }
    }
  } else if (kind == K_MIRROR) {
    const int w = int(width), hh = int(height);
    int sx = x, sy = y;
    const float lineEndX = w * f0, lineEndY = hh * f0;
    const float lineStartX = w * (1.0 - f0), lineStartY = hh * (1.0 - f0);
    if (i0 == 0 || i0 == 2) sx = w - 1 - x;
    if (i0 == 1 || i0 == 2) sy = hh - 1 - y;
    if (i0 == 3 && x + 0.5 < lineStartX) sx = clamp(int(floor(2.0 * lineStartX - x - 0.5)), 0, w - 1);
    if ((i0 == 4 || i0 >= 7) && x + 0.5 > lineEndX) sx = clamp(int(floor(2.0 * lineEndX - x - 0.5)), 0, w - 1);
    if (i0 == 5 && y + 0.5 < lineStartY) sy = clamp(int(floor(2.0 * lineStartY - y - 0.5)), 0, hh - 1);
    if ((i0 == 6 || i0 >= 7) && y + 0.5 > lineEndY) sy = clamp(int(floor(2.0 * lineEndY - y - 0.5)), 0, hh - 1);
    const float4 q = float4(texel(sx, sy));
    o = floor(clamp(float4(p) + (q - float4(p)) * amt + 0.5, 0.0, 255.0));
  } else if (kind == K_LUMA_KEY) {
    const uint l = (54 * p.r + 183 * p.g + 19 * p.b) >> 8;
    o.a = float((p.a * lutByte(l) + 127) / 255);
  } else if (kind == K_EDGES) {
    const int w = int(width), hh = int(height);
    const int l = max(0, x - 1), r = min(w - 1, x + 1);
    const int u = max(0, y - 1), d = min(hh - 1, y + 1);
    #define LUMA(X, Y) int((54 * texel(X, Y).r + 183 * texel(X, Y).g + 19 * texel(X, Y).b) >> 8)
    const int gx = (LUMA(r, u) + 2 * LUMA(r, y) + LUMA(r, d)) - (LUMA(l, u) + 2 * LUMA(l, y) + LUMA(l, d));
    const int gy = (LUMA(l, d) + 2 * LUMA(x, d) + LUMA(r, d)) - (LUMA(l, u) + 2 * LUMA(x, u) + LUMA(r, u));
    #undef LUMA
    const float e = min(1.0, sqrt(float(gx * gx + gy * gy)) * f0 / 255.0);
    const float brightest = float(max(max(p.r, p.g), max(p.b, 1u)));
    const float3 line0 = float3(f1, f2, f3);
    [unroll] for (uint k = 0; k < 3; ++k) {
      const float own = p[k] * 255.0 / brightest;
      const float ln = line0[k] + (own - line0[k]) * pC;
      const float behind = p[k] * pB;
      const float outv = behind + (ln - behind) * e;
      o[k] = floor(clamp(p[k] + (outv - p[k]) * amt + 0.5, 0.0, 255.0));
    }
  } else if (kind == K_WARP) {
    // i0: 0 polar, 1 luma displace, 2 relativistic, 3 ripple, 4 kaleidoscope.
    // f0 cx, f1 cy, f2 maxR, f3 t (frame * 0.08), f4 pixelScale.
    float sxf = x, syf = y;
    if (i0 == 0) {
      const float nx = (x - f0) / max(1.0, f0);
      const float ny = (y - f1) / max(1.0, f1);
      const float r = sqrt(nx * nx + ny * ny);
      float a = atan2(ny, nx);
      if (a < 0.0) a += 6.283185307179586;
      a += (pA - 0.5) * 2.0 * r * 6.283185307179586;
      const float u = (a / 6.283185307179586) * width;
      const float v = r * height * (1.0 + pB * 2.0);
      sxf = x * (1.0 - amt) + u * amt;
      syf = y * (1.0 - amt) + v * amt;
    } else if (i0 == 1) {
      const float luma = (p.r * 0.299 + p.g * 0.587 + p.b * 0.114) / 255.0;
      const float push = (luma - (0.5 + pB * 0.5)) * amt * width * 0.25;
      sxf = x + push;
      syf = y + push * (0.35 + (pA - 0.5) * 2.0 * 0.65);
    } else if (i0 == 2) {
      const float ax = x - (f0 + f5), ay = y - f1;
      const float ar = sqrt(ax * ax + ay * ay);
      if (ar >= 0.5 && f2 >= 1.0) {
        const float slot = clamp(ar / f2, 0.0, 1.0) * 1023.0;
        const int s0 = int(slot);
        const int s1 = min(1023, s0 + 1);
        const float fr = slot - s0;
        const float srcR = boostRadius(s0) * (1.0 - fr) + boostRadius(s1) * fr;
        sxf = f0 + ax / ar * srcR;
        syf = f1 + ay / ar * srcR;
      }
    } else if (i0 == 3) {
      const float dx = x - f0, dy = y - f1;
      const float r = sqrt(dx * dx + dy * dy);
      const float wave = sin(r / f4 * (0.06 * pA * 2.0) - f3 * (3.0 + pB * 9.0)) * amt * 24.0 * f4;
      const float inv = r > 0.001 ? 1.0 / r : 0.0;
      sxf = x + dx * inv * wave;
      syf = y + dy * inv * wave;
    } else {
      const float nx = x - f0, ny = y - f1;
      const float r = sqrt(nx * nx + ny * ny);
      const float seg = 6.283185307179586 / i1;
      float a = atan2(ny, nx) + pB * 6.283185307179586;
      a = abs(fmod(a + seg * 0.5, seg) - seg * 0.5);   // a + seg/2 >= -pi + seg/2: C fmod's sign
      const float fx2 = f0 + cos(a) * r;
      const float fy2 = f1 + sin(a) * r;
      sxf = x * (1.0 - amt) + fx2 * amt;
      syf = y * (1.0 - amt) + fy2 * amt;
    }
    // std::lround: halves away from zero.
    const int sx = clamp(lroundf(sxf), 0, int(width) - 1);
    const int sy = clamp(lroundf(syf), 0, int(height) - 1);
    const uint4 s = texel(sx, sy);
    o.rgb = float3(s.rgb);
    if (i0 == 2 && pB > 0.0005) {
      const float bx = x - f0, by = y - f1;
      const float br = clamp(sqrt(bx * bx + by * by) / max(1.0, f2), 0.0, 1.0);
      const float shift = boostGain(int(br * 1023.0));
      const float gain = 1.0 + shift * 0.6;
      o.r = floor(clamp(s.r * gain * (1.0 - shift * 0.55), 0.0, 255.0));
      o.g = floor(clamp(s.g * gain, 0.0, 255.0));
      o.b = floor(clamp(s.b * gain * (1.0 + shift * 0.55), 0.0, 255.0));
    }
  } else if (kind == K_BREATH) {
    // BREATH (cue_effects.hpp, line for line): f0/f1 the swell's centre, f2
    // swell, f3 flow, f5 kx, f6 ky, f7 d1, f8 d2. Read bilinearly in 1/256
    // steps, as the CPU effect reads, alpha included.
    const float rA = sin(f6 * y - f8), rB = cos(f6 * 0.8 * y + f7);
    const float cA = sin(f5 * x + f7), cB = cos(f5 * 0.7 * x - f8);
    const float sxf = clamp(f0 + (x - f0) * (1.0 - f2) + f3 * rA * cB, 0.0, width - 1.001);
    const float syf = clamp(f1 + (y - f1) * (1.0 - f2) + f3 * cA * rB, 0.0, height - 1.001);
    const int x0 = int(sxf), y0 = int(syf);
    const int fx = int((sxf - x0) * 256.0), fy = int((syf - y0) * 256.0);
    const int4 a = int4(texel(x0, y0)), b = int4(texel(x0 + 1, y0));
    const int4 c = int4(texel(x0, y0 + 1)), d = int4(texel(x0 + 1, y0 + 1));
    const int4 top = a * (256 - fx) + b * fx;
    const int4 bot = c * (256 - fx) + d * fx;
    o = float4((top * (256 - fy) + bot * fy + 32768) >> 16);
  } else if (kind == K_MOSAIC) {
    // i0 tile; aux holds each tile's average. f0 half, f1 corner, i1 rounded.
    const int ty = y / i0, tx = x / i0;
    const uint4 a = auxTexel(tx, ty);
    float c = 1.0;
    if (i1 != 0) {
      const float u = x - tx * i0, v = y - ty * i0;
      const float qx = abs(u + 0.5 - i0 * 0.5) - (f0 - f1);
      const float qy = abs(v + 0.5 - i0 * 0.5) - (f0 - f1);
      const float outside = sqrt(max(qx, 0.0) * max(qx, 0.0) + max(qy, 0.0) * max(qy, 0.0));
      const float sd = outside + min(max(qx, qy), 0.0) - f1;
      c = clamp(0.5 - sd, 0.0, 1.0);
    }
    o.rgb = floor(clamp(float3(p.rgb) + (float3(a.rgb) * c - float3(p.rgb)) * amt + 0.5, 0.0, 255.0));
    o.a = floor(clamp(p.a + (float(a.a) - p.a) * amt + 0.5, 0.0, 255.0));
  } else if (kind == K_MIX) {
    // aux, read back up bilinearly (detail::upsampleRgb), laid over the picture.
    // i0: 0 blur (mix by amt), 1 glow (screen, strength f0), 2 sharpen (lift:
    // gain f0, threshold f1; aux is the softened copy at full size).
    float3 rgb;
    if (auxW == width && auxH == height) {
      rgb = float3(auxTexel(x, y).rgb);
    } else {
      const float fx = clamp((x + 0.5) * (float(auxW) / width) - 0.5, 0.0, auxW - 1.0);
      const float fy = clamp((y + 0.5) * (float(auxH) / height) - 0.5, 0.0, auxH - 1.0);
      const int x0 = int(fx), y0 = int(fy);
      const int x1 = min(int(auxW) - 1, x0 + 1), y1 = min(int(auxH) - 1, y0 + 1);
      const float tx = fx - floor(fx), ty = fy - y0;
      const float3 a = float3(auxTexel(x0, y0).rgb), b = float3(auxTexel(x1, y0).rgb);
      const float3 c = float3(auxTexel(x0, y1).rgb), d = float3(auxTexel(x1, y1).rgb);
      const float3 top = a + (b - a) * tx;
      const float3 bottom = c + (d - c) * tx;
      rgb = top + (bottom - top) * ty;
    }
    const float3 pv = float3(p.rgb);
    if (i0 == 0) {
      o.rgb = floor(clamp(pv + (rgb - pv) * amt + 0.5, 0.0, 255.0));
    } else if (i0 == 1) {
      const float3 light = min(255.0, rgb * f0);
      o.rgb = floor(clamp(255.0 - (255.0 - pv) * (255.0 - light) / 255.0 + 0.5, 0.0, 255.0));
    } else {
      const float3 diff = pv - rgb;
      const float3 over = abs(diff) - f1;
      const float3 lift = float3(over > 0.0) * sign(diff) * over * f0;
      o.rgb = floor(clamp(pv + lift + 0.5, 0.0, 255.0));
    }
  }
  put(id.xy, o);
}

// ---- a box-averaged copy 1/i0 the size (detail::downsampleRgba) -------------
// i1 = 1: then each pixel kept by its brightness through tab[0..255] (glow's knee).
// i0 = 0: Neon desk-only arbitrary-ratio resample of the finished RGBA8 image.
[numthreads(8, 8, 1)]
void downMain(uint3 id : SV_DispatchThreadID) {
  if (id.x >= width || id.y >= height) return;
  if (i0 == 0) {
    if (srcW == 0 || srcH == 0) return;
    const float2 q = clamp((float2(id.xy) + 0.5) * float2(srcW, srcH) / float2(width, height) - 0.5,
                           float2(0.0, 0.0), float2(srcW - 1, srcH - 1));
    const int2 a = int2(floor(q));
    const int2 b = min(a + 1, int2(srcW - 1, srcH - 1));
    const float2 f = q - float2(a);
    const float4 top = lerp(float4(texel(a.x, a.y)), float4(texel(b.x, a.y)), f.x);
    const float4 bot = lerp(float4(texel(a.x, b.y)), float4(texel(b.x, b.y)), f.x);
    put(id.xy, floor(lerp(top, bot, f.y) + 0.5));
    return;
  }
  const int x0 = int(id.x) * i0, y0 = int(id.y) * i0;
  const int x1 = min(int(srcW), x0 + i0), y1 = min(int(srcH), y0 + i0);
  uint4 sum = uint4(0, 0, 0, 0);
  for (int y = y0; y < y1; ++y) {
    for (int x = x0; x < x1; ++x) sum += texel(x, y);
  }
  const uint n = uint((y1 - y0) * (x1 - x0));
  float4 o = float4(sum / n);
  if (i1 == 1) {
    const uint luma = (54 * uint(o.r) + 183 * uint(o.g) + 19 * uint(o.b)) >> 8;
    o.rgb = floor(o.rgb * tabAt(luma));
  }
  put(id.xy, o);
}

// ---- one box pass along one axis (detail::boxBlurRgb): i0 radius, i1 axis --
[numthreads(8, 8, 1)]
void boxMain(uint3 id : SV_DispatchThreadID) {
  if (id.x >= width || id.y >= height) return;
  const int x = int(id.x), y = int(id.y);
  uint3 sum = uint3(0, 0, 0);
  for (int k = -i0; k <= i0; ++k) {
    const int sx = i1 == 0 ? clamp(x + k, 0, int(width) - 1) : x;
    const int sy = i1 == 0 ? y : clamp(y + k, 0, int(height) - 1);
    sum += texel(sx, sy).rgb;
  }
  const uint span = uint(2 * i0 + 1);
  float4 o = float4(texel(x, y));
  o.rgb = float3((sum * 2 + span) / (span * 2));
  put(id.xy, o);
}

// ---- the blur's streak along an angle (f0 stepX, f1 stepY, i0 taps) -------
[numthreads(8, 8, 1)]
void streakMain(uint3 id : SV_DispatchThreadID) {
  if (id.x >= width || id.y >= height) return;
  const int x = int(id.x), y = int(id.y);
  float3 acc = float3(0, 0, 0);
  for (int t = 0; t < i0; ++t) {
    const float u = -1.0 + 2.0 * (t + 0.5) / i0;
    const float atX = clamp(x + f0 * u, 0.0, width - 1.0);
    const float atY = clamp(y + f1 * u, 0.0, height - 1.0);
    const int x0 = int(atX), y0 = int(atY);
    const int x1 = min(int(width) - 1, x0 + 1), y1 = min(int(height) - 1, y0 + 1);
    const float tx = atX - x0, ty = atY - y0;
    const float3 a = float3(texel(x0, y0).rgb), b = float3(texel(x1, y0).rgb);
    const float3 c = float3(texel(x0, y1).rgb), d = float3(texel(x1, y1).rgb);
    const float3 top = a + (b - a) * tx;
    const float3 bottom = c + (d - c) * tx;
    acc += top + (bottom - top) * ty;
  }
  float4 o = float4(texel(x, y));
  o.rgb = floor(clamp(acc / i0 + 0.5, 0.0, 255.0));
  put(id.xy, o);
}

// ---- mosaic: each tile's average (i0 tile) --------------------------------
[numthreads(8, 8, 1)]
void tileMain(uint3 id : SV_DispatchThreadID) {
  if (id.x >= width || id.y >= height) return;
  const int x0 = int(id.x) * i0, y0 = int(id.y) * i0;
  const int x1 = min(int(srcW), x0 + i0), y1 = min(int(srcH), y0 + i0);
  uint4 sum = uint4(0, 0, 0, 0);
  for (int y = y0; y < y1; ++y) {
    for (int x = x0; x < x1; ++x) sum += texel(x, y);
  }
  put(id.xy, float4(sum / uint((y1 - y0) * (x1 - x0))));
}

// ---- the decoder's NV12 picture, as RGB, reduced by i0 ----------------------
// src: the luma plane (R8), aux: the chroma plane (R8G8), both straight off
// the decode. f0/f1: luma and chroma offsets; f2: luma scale; f3 Cr->R,
// f4 Cb->G, f5 Cr->G, f6 Cb->B (the frame's own matrix and range, from
// gpu_effects.cpp). Each output pixel averages its i0 x i0 block, each sample
// with its own chroma, as the CPU path's conversion then reduction does.
[numthreads(8, 8, 1)]
void nv12Main(uint3 id : SV_DispatchThreadID) {
  if (id.x >= width || id.y >= height) return;
  float3 acc = float3(0, 0, 0);
  for (int j = 0; j < i0; ++j) {
    for (int i = 0; i < i0; ++i) {
      const int x = min(int(id.x) * i0 + i, int(srcW) - 1);
      const int y = min(int(id.y) * i0 + j, int(srcH) - 1);
      const float luma = src.Load(int3(x, y, 0)).r;
      const float2 chroma = aux.Load(int3(x / 2, y / 2, 0)).rg + f1;
      const float yv = (luma + f0) * f2;
      acc += saturate(float3(yv + f3 * chroma.y, yv - f4 * chroma.x - f5 * chroma.y, yv + f6 * chroma.x));
    }
  }
  put(id.xy, float4(floor(acc / float(i0 * i0) * 255.0 + 0.5), 255.0));
}

// ---- portal, shatter, clouds and ghastly: the outgoing layer ----------------
// engine/media_engine.cpp's transition builders, per pixel. kind: 1 portal,
// 2 shatter, 3 clouds, 4 ghastly. aux: each frame's small inputs
// (MediaEngine::planGpuTransition) as one flat array of floats, four to a
// texel and auxW texels to a row. The output is the layer with its alpha,
// drawn over the incoming cue.
float auxAt(int i) {
  const int t = i >> 2;
  const float4 v = aux.Load(int3(t % int(auxW), t / int(auxW), 0));
  const int c = i & 3;
  return c == 0 ? v.x : (c == 1 ? v.y : (c == 2 ? v.z : v.w));
}
// Shatter's roundHalfAway: std::lround, half away from zero.
int roundHalfAway(float v) {
  const float whole = trunc(v);
  const float frac = v - whole;
  return int(whole) + (frac >= 0.5 ? 1 : (frac <= -0.5 ? -1 : 0));
}

[numthreads(8, 8, 1)]
void transMain(uint3 id : SV_DispatchThreadID) {
  if (id.x >= width || id.y >= height) return;
  const int x = int(id.x), y = int(id.y);
  const int W = int(width), H = int(height);
  float4 o = float4(0, 0, 0, 0);
  if (kind == 1) {
    // PORTAL. i0 the grid step, i1/i2 its size; aux: the field, its hue, the
    // edge's profile (2048 x core, hot, light, space), the wheel (256 x RGB).
    // f0/f1: where the light has gone outside and inside; f2 the profile's scale.
    const int step = i0, gw = i1, gh = i2;
    const float invStep = 1.0 / float(step);
    const float gyf = float(y) * invStep;
    const int gy = min(gh - 2, int(gyf));
    const float fy = gyf - float(gy);
    const int cgx = min(gw - 2, x / step);
    const float fx = float(x) * invStep - float(cgx);
    const int a = gy * gw + cgx;
    const float d0 = auxAt(a) + (auxAt(a + 1) - auxAt(a)) * fx;
    const float d1 = auxAt(a + gw) + (auxAt(a + gw + 1) - auxAt(a + gw)) * fx;
    const float d = d0 + (d1 - d0) * fy;
    if (d > f0) {
      o = float4(texel(x, y));   // untouched old picture
    } else if (d >= -f1) {
      const int hb = gw * gh;
      const float h0 = auxAt(hb + a) + (auxAt(hb + a + 1) - auxAt(hb + a)) * fx;
      const float h1 = auxAt(hb + a + gw) + (auxAt(hb + a + gw + 1) - auxAt(hb + a + gw)) * fx;
      float hu = h0 + (h1 - h0) * fy;
      hu -= floor(hu);
      const int pb = hb * 2;
      const int wb = pb + 2048 * 4 + min(255, int(hu * 256.0)) * 3;
      const float3 wc = float3(auxAt(wb), auxAt(wb + 1), auxAt(wb + 2));
      const int pi = pb + clamp(int((d + f1) * f2 + 0.5), 0, 2047) * 4;
      const float core = auxAt(pi), hot = auxAt(pi + 1), light = auxAt(pi + 2), space = auxAt(pi + 3);
      const float3 rim = wc + (255.0 - wc) * hot;
      if (d >= 0.0) {
        const float3 s = float3(texel(x, y).rgb);
        o = float4(floor(min(255.0, s + (rim - s) * core + rim * light * 0.6)), 255.0);
      } else {
        const float alpha = light + space * (1.0 - light);
        if (alpha > 0.002) {
          const float under = space * (1.0 - light);
          const float inv = 1.0 / alpha;
          o = float4(floor(min(255.0, (rim * light + float3(12.0, 10.0, 58.0) * under) * inv)),
                     floor(clamp(alpha * 255.0, 0.0, 255.0)));
        }
      }
    }
  } else if (kind == 2) {
    // SHATTER. i0 the shard size, i1 shards across; aux: eight floats a shard
    // (gone, offset x/y, cos, sin, centre x/y). f0: the glint's falloff.
    const int shard = i0;
    const int gx = x / shard, gy = y / shard;
    const int b = (gy * i1 + gx) * 8;
    const float gone = auxAt(b);
    if (gone <= 0.0) {
      o = float4(float3(texel(x, y).rgb), 255.0);
    } else if (gone < 1.0) {
      const float ox = auxAt(b + 1), oy = auxAt(b + 2), ca = auxAt(b + 3), sa = auxAt(b + 4);
      const float ccx = auxAt(b + 5), ccy = auxAt(b + 6);
      const float rx = float(x) - ccx, ry = float(y) - ccy;
      const int sx = roundHalfAway(ccx + rx * ca - ry * sa - ox);
      const int sy = roundHalfAway(ccy + rx * sa + ry * ca - oy);
      if (sx >= 0 && sx < W && sy >= 0 && sy < H) {
        const float3 s = float3(texel(sx, sy).rgb);
        const int edgeY = min(y - gy * shard, (gy + 1) * shard - 1 - y);
        const int edge = min(edgeY, min(x - gx * shard, (gx + 1) * shard - 1 - x));
        const float glint = clamp(1.0 - float(edge) / f0, 0.0, 1.0) * (0.55 * gone);
        o = float4(floor(min(255.0, s + (255.0 - s) * glint)), floor(clamp((1.0 - gone) * 255.0, 0.0, 255.0)));
      }
    }
  } else if (kind == 3) {
    // CLOUDS. i0 the lattice step, i1 its width; aux: the field. f0 the cut,
    // f1 the band.
    const int step = i0, gw = i1;
    const float invStep = 1.0 / float(step);
    const float fy = float(y) * invStep;
    const int gy = int(fy);
    const float wy = fy - float(gy);
    const float fx = float(x) * invStep;
    const int gx = int(fx);
    const float wx = fx - float(gx);
    const int at = gy * gw + gx;
    const float c0 = auxAt(at), c1 = auxAt(at + 1), c2 = auxAt(at + gw), c3 = auxAt(at + gw + 1);
    const float top = c0 + (c1 - c0) * wx;
    const float bot = c2 + (c3 - c2) * wx;
    const float density = top + (bot - top) * wy;
    const float open = clamp((f0 - density) / f1 + 0.5, 0.0, 1.0);
    const float keep = 1.0 - open;
    if (keep > 0.0) {
      const float3 s = float3(texel(x, y).rgb);
      const float fringe = 4.0 * open * (1.0 - open) * 0.55;
      o = float4(floor(min(255.0, s + (255.0 - s) * fringe)), floor(clamp(keep * 255.0, 0.0, 255.0)));
    }
  } else if (kind == 4) {
    // GHASTLY. aux: the wisp line per column. f0 the lift, f1 the drain,
    // f2 the thinning, f3 the wisp's soft edge.
    const float wisp = auxAt(x);
    const float keep = clamp((wisp - float(y)) / f3, 0.0, 1.0);
    const int sy = lroundf(float(y) + f0);
    if (keep > 0.0 && sy < H) {
      const float3 s = float3(texel(x, clamp(sy, 0, H - 1)).rgb);
      const float luma = 0.299 * s.r + 0.587 * s.g + 0.114 * s.b;
      const float3 cold = float3(luma * 0.82, luma * 0.90, min(255.0, luma * 1.12 + 10.0));
      float3 c = s + (cold - s) * f1;
      const float bite = 4.0 * keep * (1.0 - keep) * 0.5;
      c += (float3(235.0, 240.0, 255.0) - c) * bite;
      o = float4(floor(clamp(c, 0.0, 255.0)), floor(clamp(keep * f2 * 255.0, 0.0, 255.0)));
    }
  } else if (kind == 5) {
    // MATTE. Output-space source/field are straight RGBA8. Rational
    // pixel-centre aspect mapping, 16-bit luma and retained alpha match
    // core/matte_wipe.hpp exactly; the auxiliary float table is not used.
    const int mw = int(auxW), mh = int(auxH);
    const int layout = (i3 >> 1) & 3;
    const bool invert = (i3 & 1) != 0;
    const bool builtin = (i3 & 8) != 0;
    uint4 m = uint4(0u,0u,0u,0u);
    if (builtin) {
      const uint u = uint((2*x+1)*4096/(2*W));
      const uint v = uint((2*y+1)*4096/(2*H));
      const uint stripe = (u*3u+v*2u+((frame*23u)&4095u))&4095u;
      const uint tri = stripe<2048u?stripe:4095u-stripe;
      const uint level = (tri*255u+1023u)/2047u;
      m=uint4(level,level,level,255u);
    } else {
      int mx=(2*x+1)*mw/(2*W), my=(2*y+1)*mh/(2*H);
      bool inside=true;
      const bool wide=W*mh>H*mw;
      if (W*mh!=H*mw && layout==1) {
        if (wide) {
          const int n=(2*x+1-W)*mh+H*mw;
          inside=n>=0 && n<2*H*mw; mx=inside?n/(2*H):0;
        } else {
          const int n=(2*y+1-H)*mw+W*mh;
          inside=n>=0 && n<2*W*mh; my=inside?n/(2*W):0;
        }
      } else if (W*mh!=H*mw && layout==2) {
        if (wide) my=clamp((mh*W-mw*H+mw*(2*y+1))/(2*W),0,mh-1);
        else mx=clamp((mw*H-mh*W+mh*(2*x+1))/(2*H),0,mw-1);
      }
      if (inside) m=auxTexel(mx,my);
    }
    const uint luma=(13933u*m.r+46871u*m.g+4731u*m.b+127u)/255u;
    const uint black=(luma*m.a+127u)/255u;
    const uint k=invert?65535u-black:black;
    // Inverse affine projection of the outgoing picture into output pixel
    // centres. No intermediate SDL renderer target (its commands may still
    // be unsubmitted when the compute pass runs). Match the ordinary
    // compositor's crop, rotation, flips and nearest/linear scale mode.
    const float dx=f4,dy=f5,dw=f6,dh=f7;
    const float rx=float(x)+0.5-(dx+dw*0.5), ry=float(y)+0.5-(dy+dh*0.5);
    float ux=(rx*f8+ry*f9)/dw+0.5;
    float uy=(-rx*f9+ry*f8)/dh+0.5;
    uint4 q=uint4(0u,0u,0u,(i3&16)!=0?255u:0u);
    if(ux>=0.0 && ux<1.0 && uy>=0.0 && uy<1.0) {
      if((i3&32)!=0) ux=1.0-ux;
      if((i3&64)!=0) uy=1.0-uy;
      const float sx=f0+ux*f2,sy=f1+uy*f3;
      const int sw=int(srcW),sh=int(srcH);
      if((i3&128)!=0) q=texel(clamp(int(sx),0,sw-1),clamp(int(sy),0,sh-1));
      else {
        const float fx=clamp(sx-0.5,0.0,float(sw-1)),fy=clamp(sy-0.5,0.0,float(sh-1));
        const int x0=int(fx),y0=int(fy),x1=min(x0+1,sw-1),y1=min(y0+1,sh-1);
        const float4 a=lerp(float4(texel(x0,y0)),float4(texel(x1,y0)),fx-float(x0));
        const float4 b=lerp(float4(texel(x0,y1)),float4(texel(x1,y1)),fx-float(x0));
        q=uint4(clamp(floor(lerp(a,b,fy-float(y0))+0.5),0.0,255.0));
      }
    }

    if (i2==2) q.a=0u;
    else if (i2!=0) {
      const int distance=int(k)-i0;
      if(i1==0) q.a=distance>=0?q.a:0u;
      else {
        const int span=2*i1;
        const int kept=clamp(distance+i1,0,span);
        q.a=uint((int(q.a)*kept+span/2)/span);
      }
    }
    o=float4(q);
  }
  put(id.xy, o);
}

// ---- stereogram: one workgroup per row -------------------------------------
// core/cue_effects.hpp's Stereogram, step for step. A row is a chain of links
// worked left to right, so it cannot be split by pixel: each group takes one
// row, holds its links and colours in group memory, reads and writes the
// pixels across all its threads and checks hidden surfaces (independent per
// pixel) across them too; one thread walks the links. i0 the dot size, i1 the
// dot roll; f0 mu (depth of field), f1 the eye separation, f2 colour; amt.
// Rows up to STEREO_MAX pixels; gpu_effects.cpp leaves wider ones to the CPU.
#define STEREO_MAX 3840
#define STEREO_THREADS 64
groupshared uint sLink[STEREO_MAX];
groupshared uint sCol[STEREO_MAX];
groupshared uint sHidden[STEREO_MAX / 32];

[numthreads(STEREO_THREADS, 1, 1)]
void stereoMain(uint3 group : SV_GroupID, uint3 local : SV_GroupThreadID) {
  const int y = int(group.y);
  const int W = int(width);
  const int lane = int(local.x);
  for (int x = lane; x < W; x += STEREO_THREADS) {
    const uint4 q = texel(x, y);
    sCol[x] = (54 * q.r + 183 * q.g + 19 * q.b) >> 8;
    sLink[x] = uint(x);
  }
  for (int b = lane; b < STEREO_MAX / 32; b += STEREO_THREADS) sHidden[b] = 0;
  GroupMemoryBarrierWithGroupSync();
  // Hidden surfaces: a point one eye cannot see past a nearer edge stays unlinked.
  if (f0 > 0.0) {
    for (int x = lane; x < W; x += STEREO_THREADS) {
      const float v = float(sCol[x]);
      const float rise = 255.0 * 2.0 * (2.0 - f0 * v / 255.0) / (f0 * f1);
      bool visible = true;
      float zt = v + rise;
      for (int t = 1; visible && zt < 255.0; ++t) {
        visible = (x - t < 0 || float(sCol[x - t]) < zt) && (x + t >= W || float(sCol[x + t]) < zt);
        zt += rise;
      }
      if (!visible) InterlockedOr(sHidden[x >> 5], 1u << uint(x & 31));
    }
  }
  GroupMemoryBarrierWithGroupSync();
  if (lane == 0) {
    for (int x = 0; x < W; ++x) {
      const float z = float(sCol[x]) / 255.0;
      const int sep = int(floor((1.0 - f0 * z) * f1 / (2.0 - f0 * z) + 0.5));
      int left = x - sep / 2;
      int right = left + sep;
      if (left < 0 || right >= W) continue;
      if (((sHidden[x >> 5] >> uint(x & 31)) & 1u) != 0) continue;
      int k = int(sLink[left]);
      while (k != left && k != right) {
        if (k < right) {
          left = k;
        } else {
          sLink[left] = uint(right);
          left = right;
          right = k;
        }
        k = int(sLink[left]);
      }
      sLink[left] = uint(right);
    }
    const uint cy = uint(y / i0);
    for (int x = W - 1; x >= 0; --x) {
      const int link = int(sLink[x]);
      if (link != x) {
        sCol[x] = sCol[link];
        continue;
      }
      uint h = (uint(x / i0) * 0x9E3779B1u) ^ (cy * 0x85EBCA77u) ^ (uint(i1) * 0xC2B2AE3Du);
      h ^= h >> 15;
      h *= 0x2C1B3C6Du;
      h ^= h >> 12;
      h *= 0x297A2D39u;
      h ^= h >> 15;
      const float grey = (h & 1u) != 0 ? 235.0 : 20.0;
      const float3 c = floor(grey + (float3(float((h >> 8) & 255u), float((h >> 16) & 255u), float((h >> 24) & 255u)) - grey) * f2);
      sCol[x] = uint(c.r) | (uint(c.g) << 8) | (uint(c.b) << 16);
    }
  }
  GroupMemoryBarrierWithGroupSync();
  const int a = int(floor(amt * 256.0 + 0.5));
  for (int x = lane; x < W; x += STEREO_THREADS) {
    const uint c = sCol[x];
    const int3 o = int3(int(c & 255u), int((c >> 8) & 255u), int((c >> 16) & 255u));
    const uint4 px = texel(x, y);
    int3 d = int3(px.rgb);
    d = amt >= 0.9995 ? o : d + (((o - d) * a) >> 8);
    put(uint2(x, y), float4(float3(d), float(px.a)));
  }
}

// ---- TAPE: VHS from its causes (cue_effects.hpp, CueEffectKind::Tape) ------
// The CPU effect's own arithmetic, a pixel at a time. Each line's timing
// error, its luma box (and the two either side, for the ring), its colour box
// late and drifted, then noise, dropouts, interference, hum. The numbers it
// cannot work out per pixel come from the plan: i0 blurY, i1 ringOff,
// i2 blurC, i3 lag; f0 ring, f1 noiseY, f2/f3 hue cos/sin, f4 bandY,
// f5 bandH, f6 hum, f7 t, f8 scale, f9 deck, f10 wear, f11 speedK, f12 age,
// f13 gen, f14 track; tab[0] = gens, interference, noiseCell, noiseCell2.
float tapeHash(uint n) {
  n = (n ^ 61u) ^ (n >> 16); n = n + (n << 3); n = n ^ (n >> 4); n *= 0x27d4eb2du; n = n ^ (n >> 15);
  return float(n) / 4294967296.0;
}
float tapeLuma(int x, int y) {
  const uint4 q = texel(x, y);
  return (0.299 * q.r + 0.587 * q.g + 0.114 * q.b) / 255.0;
}
float tapeBoxY(int xc, int y, float sh, int blur) {
  const int W = int(width);
  const int x0 = clamp(xc - blur, 0, W - 1), x1 = clamp(xc + blur, 0, W - 1);
  float a = 0.0;
  for (int x = x0; x <= x1; ++x) a += tapeLuma(clamp(int(round(float(x) - sh)), 0, W - 1), y);
  return a / float(x1 - x0 + 1);
}
[numthreads(8, 8, 1)]
void tapeMain(uint3 id : SV_DispatchThreadID) {
  if (id.x >= width || id.y >= height) return;
  const int x = int(id.x), y = int(id.y);
  const int W = int(width), H = int(height);
  const float s = f8, t = f7;
  const int gens = int(tab[0].x), interference = int(tab[0].y);
  const int noiseCell = int(tab[0].z), noiseCell2 = int(tab[0].w);
  // Timebase: this line lands early or late.
  const float wobble = sin(t * 2.1 + float(y) * 0.03 / s) * 0.6 + sin(t * 0.7 + float(y) * 0.011 / s) * 0.8;
  float sh = wobble * (0.3 + f9 * 2.5) * f11;
  const float top = max(0.0, 1.0 - float(y) / (float(H) * 0.12));
  sh += top * top * (2.0 + f9 * 14.0) * sin(t * 0.9);
  if (float(y) > float(H) - 7.0 * s) sh += (6.0 + f10 * 18.0) * (0.5 + 0.5 * tapeHash(frame * 31u + uint(y)));
  sh *= s;
  // Brightness on its carrier: soft, rung at the edges.
  const float yb = tapeBoxY(x, y, sh, i0);
  const float yl = tapeBoxY(max(0, x - i1), y, sh, i0);
  const float yr = tapeBoxY(min(W - 1, x + i1), y, sh, i0);
  float yy = yb + (yb - (yl + yr) * 0.5) * f0 * 2.0;
  // Colour under: a wide box, late, its hue turned.
  const int cx = int(round(float(x) - sh - float(i3)));
  const int c0 = clamp(cx - i2, 0, W - 1), c1 = clamp(cx + i2, 0, W - 1);
  float ia = 0.0, qa = 0.0;
  for (int k = c0; k <= c1; ++k) {
    const float3 c = float3(texel(k, y).rgb) / 255.0;
    ia += 0.596 * c.r - 0.274 * c.g - 0.322 * c.b;
    qa += 0.211 * c.r - 0.523 * c.g + 0.312 * c.b;
  }
  ia /= float(c1 - c0 + 1);
  qa /= float(c1 - c0 + 1);
  const float inBand = max(0.0, 1.0 - abs(float(y) - f4) / f5) * f14;
  const float keep = (1.0 - inBand * 0.8) * (1.0 - float(gens) * 0.08);
  float ii = (ia * f2 - qa * f3) * keep, qq = (ia * f3 + qa * f2) * keep;
  const float humK = 1.0 - f6 * (0.5 + 0.5 * sin(float(y) / float(H) * 6.2831853 * 1.5 - t * 1.2));
  const uint p = uint(y) * uint(W) + uint(x);
  // Tape noise streaks along the line, with a little fine snow.
  const float n1 = (tapeHash(frame * 7919u + uint(y) * 1009u + uint(x / noiseCell)) - 0.5) * 0.55 +
                   (tapeHash(frame * 7919u + uint(y) * 1009u + uint(x / noiseCell2) + 50000u) - 0.5) * 0.3 +
                   (tapeHash(frame * 131u + p * 3u) - 0.5) * 0.15;
  yy += n1 * f1 * 2.0 + n1 * inBand * 0.9;
  const float cn = (tapeHash(frame * 104729u + (p >> 2)) - 0.5) * (0.02 + f12 * 0.06) * f11 * f13;
  ii += cn; qq -= cn * 0.7;
  // Dropouts: the line above, with a bright flick at the start.
  const bool drop = tapeHash(frame * 977u + uint(y) * 131u) < f12 * f12 * 0.25 * f11;
  const int dStart = int(tapeHash(frame * 13u + uint(y) * 7u) * float(W));
  const int dLen = int((6.0 + tapeHash(frame * 3u + uint(y)) * 60.0 * (0.3 + f12)) * s);
  if (drop && x >= dStart && x < dStart + dLen) {
    yy = tapeLuma(x, max(0, y - 1));
    if (float(x) < float(dStart) + 3.0 * s) yy = 1.0;
  }
  if (interference == 1) {
    const float burst = sin(t * 3.0) > 0.6 ? 1.0 : 0.0;
    yy += burst * 0.12 * sin(float(x) * 0.9 / s + float(y) * 2.3 / s + t * 90.0) *
          (tapeHash(uint(float(y) / max(1.0, 2.0 * s)) + frame) > 0.4 ? 1.0 : 0.0);
  } else if (interference == 2) {
    yy += 0.05 * sin((float(x) + float(y) * 1.7) * 0.55 / s + t * 40.0) * sin(float(y) * 0.2 / s);
  } else if (interference == 3) {
    yy += 0.07 * sin(float(x) * 0.3 / s + t * 8.0 + sin(float(y) * 0.05 / s + t) * 4.0);
  }
  yy *= humK;
  const float3 rgb = float3(yy + 0.956 * ii + 0.621 * qq, yy - 0.272 * ii - 0.647 * qq, yy - 1.106 * ii + 1.703 * qq);
  const int3 v = int3(clamp(rgb * 255.0, 0.0, 255.0));   // truncated, as clamp8 does
  const uint4 o = texel(x, y);
  const int a256 = int(round(amt * 256.0));
  const int3 d = int3(o.rgb) + (((v - int3(o.rgb)) * a256) >> 8);
  put(id.xy, float4(float3(d), float(o.a)));
}

// ---- CIRCUIT BEND (cue_effects.hpp, CueEffectKind::CircuitBend), line for line.
// i0 bands, i1 colour block, i2 tap spacing, i3 tear band height; f0 hue phase,
// f1 ringing, f2 ringing's hue turn, f3 tear chance, f4 tear width; tab 0-15 taps.
int bendShift(int y) {
  const uint band = uint(y / i3);
  const uint tf = frame / 4u;
  if (tapeHash(tf * 7919u + band * 31u) >= f3) return 0;
  return int(round((tapeHash(tf * 104729u + band * 17u + 1u) - 0.5) * f4));
}
float bendLuma(int x, int y, int sh) {
  const uint4 q = texel(clamp(x - sh, 0, int(width) - 1), y);
  return (0.299 * q.r + 0.587 * q.g + 0.114 * q.b) / 255.0;
}
[numthreads(8, 8, 1)]
void bendMain(uint3 id : SV_DispatchThreadID) {
  if (id.x >= width || id.y >= height) return;
  const int x = int(id.x), y = int(id.y);
  const int W = int(width), H = int(height);
  const int sh = bendShift(y);
  float ring = 0.0;
  for (int k = 1; k <= 16; ++k) {
    const int xa = clamp(x - k * i2, 0, W - 1);
    const int xb = clamp(x - (k + 1) * i2, 0, W - 1);
    ring += (bendLuma(xa, y, sh) - bendLuma(xb, y, sh)) * tabAt(uint(k - 1));
  }
  const int by = min(H - 1, (y / i1) * i1 + i1 / 2);
  const int bx = min(W - 1, (x / i1) * i1 + i1 / 2);
  const float yb = bendLuma(bx, by, bendShift(by));
  const float yf = clamp(bendLuma(x, y, sh) + f1 * ring, 0.0, 1.0);
  const int band = min(i0 - 1, int(floor(yb * float(i0))));
  float hue = float(band) * 0.618034 + f0 + ring * f2;
  hue -= floor(hue);
  const float h6 = hue * 6.0;
  const int sector = min(5, int(floor(h6)));
  const float fr = h6 - float(sector);
  const float lo = 1.0 - 0.9, dn = 1.0 - 0.9 * fr, up = 1.0 - 0.9 * (1.0 - fr);
  float3 c = float3(1.0, lo, dn);
  if (sector == 0) c = float3(1.0, up, lo);
  else if (sector == 1) c = float3(dn, 1.0, lo);
  else if (sector == 2) c = float3(lo, 1.0, up);
  else if (sector == 3) c = float3(lo, dn, 1.0);
  else if (sector == 4) c = float3(up, lo, 1.0);
  const float bright = 0.6 + 0.5 * yf;
  const float white = 0.35 * yf * yf;
  const float3 rgb = c * bright * (1.0 - white) + white;
  const int3 v = int3(clamp(rgb * 255.0, 0.0, 255.0));   // truncated, as clamp8 does
  const uint4 o = texel(x, y);
  const int a256 = int(round(amt * 256.0));
  const int3 d = int3(o.rgb) + (((v - int3(o.rgb)) * a256) >> 8);
  put(id.xy, float4(float3(d), float(o.a)));
}

// ---- MELT: the picture holds and drips run out of it ------------------------
// (cue_effects.hpp, CueEffectKind::Melt). What has run is KEPT between frames
// in a half-size buffer the run loop owns (Pass::kept): meltInit seeds it from
// the picture, meltStep drips it one frame on (aux = last frame's, dst = this
// frame's), meltShow lights it over the picture. The CPU keeps 16 bits; this
// keeps 8 with a dithered rounding, so a slow fade still moves on average.
// Step: width/height = the kept size, srcW/srcH = the picture's; i0 dir, i1
// whole picture, i2 along, i3 across; f1 t, f2 unitAlong, f3 freq, f4 pinch,
// f5 hold, f6 channel floor, f7 surge step. Show: auxW/auxH = the kept size,
// f0 sheen.
float meltSpeed(int b) {
  const float fb = float(b);
  const float n = 0.5 + 0.5 * (sin(fb * f3 + f1 * 0.03) * 0.5 + sin(fb * f3 * 2.31 + 1.7 - f1 * 0.02) * 0.3 +
                               sin(fb * f3 * 5.17 + 4.2 + f1 * 0.01) * 0.2);
  const float ch = pow(max(0.0, (n - f6) / (1.0 - f6)), 2.0);
  const float surge = 0.45 + 0.55 * max(0.0, sin(f1 * 1.7 + fb * f7));
  return pA * (0.03 + ch * 4.0 * surge);
}
int2 meltXY(int a, int b) {
  if (i0 == 0) return int2(b, a);
  if (i0 == 1) return int2(b, int(height) - 1 - a);
  return int2(a, b);
}
float3 meltShrunk(int kx, int ky) {   // the picture now, at the kept size, in bytes
  const int x = min(int(srcW) - 1, kx * 2), y = min(int(srcH) - 1, ky * 2);
  const int x1 = min(int(srcW) - 1, x + 1), y1 = min(int(srcH) - 1, y + 1);
  return (float3(texel(x, y).rgb) + float3(texel(x1, y).rgb) + float3(texel(x, y1).rgb) + float3(texel(x1, y1).rgb)) * 0.25;
}
float3 meltKeptLoad(int a, int b) {
  const int2 at = meltXY(clamp(a, 0, i2 - 1), clamp(b, 0, i3 - 1));
  return aux.Load(int3(at, 0)).rgb * 255.0;
}
float3 meltKeptAt(float a, float b) {
  a = clamp(a, 0.0, float(i2) - 1.001);
  b = clamp(b, 0.0, float(i3) - 1.001);
  const int ia = int(a), ib = int(b);
  const float fa = a - float(ia), fb = b - float(ib);
  return (meltKeptLoad(ia, ib) * (1.0 - fb) + meltKeptLoad(ia, ib + 1) * fb) * (1.0 - fa) +
         (meltKeptLoad(ia + 1, ib) * (1.0 - fb) + meltKeptLoad(ia + 1, ib + 1) * fb) * fa;
}
float meltDither(uint2 at, uint c) {
  uint n = at.x * 0x9E3779B1u ^ at.y * 0x85EBCA77u ^ (frame + c * 7919u) * 0xC2B2AE3Du;
  n ^= n >> 15; n *= 0x2C1B3C6Du; n ^= n >> 12; n *= 0x297A2D39u; n ^= n >> 15;
  return float(n) / 4294967296.0 - 0.5;
}
[numthreads(8, 8, 1)]
void meltInitMain(uint3 id : SV_DispatchThreadID) {
  if (id.x >= width || id.y >= height) return;
  put(id.xy, float4(meltShrunk(int(id.x), int(id.y)), 255.0));
}
[numthreads(8, 8, 1)]
void meltStepMain(uint3 id : SV_DispatchThreadID) {
  if (id.x >= width || id.y >= height) return;
  const int kx = int(id.x), ky = int(id.y);
  int a, b;
  if (i0 == 0) { a = ky; b = kx; } else if (i0 == 1) { a = int(height) - 1 - ky; b = kx; } else { a = kx; b = ky; }
  const float3 up = meltKeptLoad(max(0, a - 1), b);
  const float m = (up.r + up.g + up.b) / (3.0 * 255.0);
  const float v = meltSpeed(b) * (0.35 + 0.65 * min(1.0, m * 2.0));
  const float slope = (meltSpeed(min(i3 - 1, b + 1)) - meltSpeed(max(0, b - 1))) * 0.5;
  // The pinch per frame and only where it falls (cue_effects.hpp, Melt).
  const float3 moved = meltKeptAt(float(a) - v * f2, float(b) - clamp(slope * f4 * 0.12 * min(1.0, v), -0.3, 0.3));
  const float3 now = meltShrunk(kx, ky);
  float3 next;
  if (i1 == 2) {
    // Liquid: a smooth flow field, then reform towards the live picture.
    const float fa = float(a), fb = float(b);
    const float flowN = 0.5 + 0.5 * (sin(fb * f3 * 0.35 + fa * f3 * 0.2 + f1 * 0.4) * 0.6 +
                                     sin(fb * f3 * 0.9 - fa * f3 * 0.15 - f1 * 0.3) * 0.4);
    const float lv = pA * (0.12 + 0.8 * flowN) * (0.4 + 0.6 * min(1.0, m * 2.0));
    const float side = pA * 0.35 * sin(fa * f3 * 0.5 + fb * f3 * 0.27 + f1 * 0.7);
    const float3 lm = meltKeptAt(fa - lv * f2, fb - side);
    next = lm + (now - lm) * (0.02 + pD * 0.2);
  } else if (i1 == 1) {
    // Whole picture: in a channel the picture flows down in its own colours.
    const float w = min(1.0, v * 1.5);
    const float3 settled = moved + (now - moved) * (1.0 - f5);
    next = now + (settled - now) * w;
  } else {
    // Bright: the brighter of what is here and what has run onto it.
    next = max(now * (1.0 - min(1.0, v * 0.25)), moved * f5);
  }
  const float3 d = float3(meltDither(id.xy, 0u), meltDither(id.xy, 1u), meltDither(id.xy, 2u));
  put(id.xy, float4(clamp(round(next + d), 0.0, 255.0), 255.0));
}
float meltKL(int xx, int yy) {
  xx = clamp(xx, 0, int(auxW) - 1); yy = clamp(yy, 0, int(auxH) - 1);
  const float3 q = aux.Load(int3(xx, yy, 0)).rgb * 255.0;
  return (q.r + q.g + q.b) / (3.0 * 255.0);
}
float meltLb(int xx, int yy, int hs) {
  return (meltKL(xx, yy) + meltKL(xx - hs, yy) + meltKL(xx + hs, yy) + meltKL(xx, yy - hs) + meltKL(xx, yy + hs)) / 5.0;
}
// cue_effects.hpp detail::meltLiquidSurface, line for line.
void meltLiquidSurface(float hx, float hy, float h, float t, float gloss, out float s[7]) {
  const float nx = clamp(hx * 10.0, -1.5, 1.5), ny = clamp(hy * 10.0, -1.5, 1.5);
  const float len = sqrt(nx * nx + ny * ny + 1.0);
  const float nnx = -nx / len, nny = -ny / len, nz = 1.0 / len;
  const float lx = -0.3499, ly = -0.5997, lz = 0.7197;
  const float ndl = nnx * lx + nny * ly + nz * lz;
  const float rz = 2.0 * ndl * nz - lz;
  const float spec = pow(max(0.0, rz), 24.0) * gloss;
  const float fres = 1.0 - nz;
  const float film = h * 1.6 + (nx + ny) * 0.12 + t * 0.05;
  s[0] = nx; s[1] = ny; s[2] = spec;
  s[3] = clamp(max(0.0, fres - 0.25) * 0.8 * gloss + spec * 0.6, 0.0, 0.35);
  s[4] = 0.5 + 0.5 * cos(6.283185307179586 * (film + 0.0));
  s[5] = 0.5 + 0.5 * cos(6.283185307179586 * (film + 0.33));
  s[6] = 0.5 + 0.5 * cos(6.283185307179586 * (film + 0.67));
}
[numthreads(8, 8, 1)]
void meltShowMain(uint3 id : SV_DispatchThreadID) {
  if (id.x >= width || id.y >= height) return;
  const int x = int(id.x), y = int(id.y);
  const int KW = int(auxW), KH = int(auxH);
  const float gxk = min(float(KW) - 1.001, float(x) * 0.5), gyk = min(float(KH) - 1.001, float(y) * 0.5);
  const int kx = int(gxk), ky = int(gyk);
  if (i1 == 2) {
    const int R = i2, hs = i2;
    float s[7];
    meltLiquidSurface(meltLb(kx + R, ky, hs) - meltLb(kx - R, ky, hs), meltLb(kx, ky + R, hs) - meltLb(kx, ky - R, hs),
                      meltLb(kx, ky, hs), f1, f0, s);
    const float sx = clamp(gxk + s[0] * f4, 0.0, float(KW) - 1.001), sy = clamp(gyk + s[1] * f4, 0.0, float(KH) - 1.001);
    const int ix = int(sx), iy = int(sy);
    const float fx3 = sx - float(ix), fy3 = sy - float(iy);
    const float3 q00 = aux.Load(int3(ix, iy, 0)).rgb * 255.0, q10 = aux.Load(int3(min(KW - 1, ix + 1), iy, 0)).rgb * 255.0;
    const float3 q01 = aux.Load(int3(ix, min(KH - 1, iy + 1), 0)).rgb * 255.0;
    const float3 q11 = aux.Load(int3(min(KW - 1, ix + 1), min(KH - 1, iy + 1), 0)).rgb * 255.0;
    const float3 refracted = (q00 * (1.0 - fx3) + q10 * fx3) * (1.0 - fy3) + (q01 * (1.0 - fx3) + q11 * fx3) * fy3;
    const float3 col = refracted * (1.0 - s[3]) + float3(s[4], s[5], s[6]) * 255.0 * s[3] * 0.95 + s[2] * 255.0 * 0.9;
    const int3 lvv = int3(clamp(col, 0.0, 255.0));
    const uint4 lo = texel(x, y);
    const int la = int(round(amt * 256.0));
    put(id.xy, float4(float3(int3(lo.rgb) + (((lvv - int3(lo.rgb)) * la) >> 8)), float(lo.a)));
    return;
  }
  const float fx = gxk - float(kx), fy = gyk - float(ky);
  const float3 k00 = aux.Load(int3(kx, ky, 0)).rgb * 255.0, k10 = aux.Load(int3(min(KW - 1, kx + 1), ky, 0)).rgb * 255.0;
  const float3 k01 = aux.Load(int3(kx, min(KH - 1, ky + 1), 0)).rgb * 255.0;
  const float3 k11 = aux.Load(int3(min(KW - 1, kx + 1), min(KH - 1, ky + 1), 0)).rgb * 255.0;
  const float3 kv = (k00 * (1.0 - fx) + k10 * fx) * (1.0 - fy) + (k01 * (1.0 - fx) + k11 * fx) * fy;
  const float3 w3 = float3(1.0, 1.0, 1.0) / (3.0 * 255.0);
  const float ld = dot(aux.Load(int3(kx, min(KH - 1, ky + 1), 0)).rgb * 255.0, w3);
  const float lu = dot(aux.Load(int3(kx, max(0, ky - 1), 0)).rgb * 255.0, w3);
  const float lr = dot(aux.Load(int3(min(KW - 1, kx + 1), ky, 0)).rgb * 255.0, w3);
  const float ll = dot(aux.Load(int3(max(0, kx - 1), ky, 0)).rgb * 255.0, w3);
  const float gy = (ld - lu) * 3.0, gx = (lr - ll) * 3.0;
  const float face = max(0.0, -gy * 0.8 - gx * 0.3);
  const float spec = pow(min(1.0, face * 1.4), 3.0) * f0 * 255.0;
  const float shade = 1.0 - min(0.5, abs(gx) * 0.35 * f0);
  const int3 v = int3(clamp(kv * shade + spec * (0.55 + kv / 255.0 * 0.45), 0.0, 255.0));
  const uint4 o = texel(x, y);
  const int a256 = int(round(amt * 256.0));
  const int3 d = int3(o.rgb) + (((v - int3(o.rgb)) * a256) >> 8);
  put(id.xy, float4(float3(d), float(o.a)));
}

// ---- LUMIA TRACED ON THE CARD ----------------------------------------------
// media_engine.cpp lumiaWithFrame, pass for pass; every number comes from
// lumiaStep through MediaEngine::planGpuSource, so the two differ only in
// arithmetic. srcW x srcH is the traced source. The light piles up in
// lumiaAccum as fixed point (LUMIA_FIXED a unit, four to a pixel: the
// prism's RGB and the water), added atomically, so the sum does not depend on
// the order the rays land in. lumiaResolveMain turns it into floats and
// empties it for the next frame; the blur ping-pongs A and B; lumiaShown is
// the trail, kept from frame to frame; sourceMain draws from it.
BINDING(1, 1) RWStructuredBuffer<uint> lumiaAccum : register(u1 SPACE(1));
BINDING(2, 1) RWStructuredBuffer<float4> lumiaA : register(u2 SPACE(1));
BINDING(3, 1) RWStructuredBuffer<float4> lumiaB : register(u3 SPACE(1));
BINDING(4, 1) RWStructuredBuffer<float4> lumiaCore : register(u4 SPACE(1));
BINDING(5, 1) RWStructuredBuffer<float4> lumiaShown : register(u5 SPACE(1));
#define LUMIA_FIXED 4096.0

void lumiaAdd(int at, float v) { InterlockedAdd(lumiaAccum[at], uint(v * LUMIA_FIXED + 0.5)); }
// One ray's light, spread over the four pixels round where it lands.
void lumiaSplat(float x, float y, int c0, int nc, float3 e) {
  if (!(x >= 0.0 && y >= 0.0)) return;
  const int SW = int(srcW), SH = int(srcH);
  const int ix = int(x), iy = int(y);
  if (ix >= SW - 1 || iy >= SH - 1) return;
  const float fx = x - float(ix), fy = y - float(iy);
  const int at = (iy * SW + ix) * 4 + c0;
  const int down = SW * 4;
  for (int c = 0; c < nc; ++c) {
    lumiaAdd(at + c, (1.0 - fx) * (1.0 - fy) * e[c]);
    lumiaAdd(at + 4 + c, fx * (1.0 - fy) * e[c]);
    lumiaAdd(at + down + c, (1.0 - fx) * fy * e[c]);
    lumiaAdd(at + down + 4 + c, fx * fy * e[c]);
  }
}

// A slot's buffers when they are new: nothing piled up, no trail.
[numthreads(8, 8, 1)]
void lumiaClearMain(uint3 id : SV_DispatchThreadID) {
  if (id.x >= srcW || id.y >= srcH) return;
  const int i = int(id.y * srcW + id.x);
  for (int c = 0; c < 4; ++c) lumiaAccum[i * 4 + c] = 0;
  lumiaShown[i] = float4(0.0, 0.0, 0.0, 0.0);
}

// The water: i0 x i1 rays; f0 ripple size, f1 bend, f2..f6 the wrapped phases
// t*1, t*2.2, t*1.7, t*1.3, t*2.9 (lumiaRipplePhases).
[numthreads(8, 8, 1)]
void lumiaWaterMain(uint3 id : SV_DispatchThreadID) {
  if (int(id.x) >= i0 || int(id.y) >= i1) return;
  const float u = (float(id.x) + 0.5) / float(i0), v = (float(id.y) + 0.5) / float(i1);
  const float x = u * 2.0 * f0, y = v * 2.0 * f0;
  const float inner = 3.0 * y + f2;
  const float ca = cos(9.0 * x + f3 + sin(inner) * 1.5);
  const float cb = cos(11.0 * y - f4 + 2.0 * x);
  const float cc = cos((x - y) * 7.0 + f5);
  const float cd = cos(17.0 * x + 5.0 * y - f6);
  const float gx = 2.25 * ca + 0.4 * cb + 1.26 * cc + 1.36 * cd;
  const float gy = 1.125 * cos(inner) * ca + 2.2 * cb - 1.26 * cc + 0.4 * cd;
  lumiaSplat((u + gx * f1) * float(srcW), (v + gy * f1) * float(srcH), 3, 1, float3(1.0, 0.0, 0.0));
}

// The prism: i0 x i1 rays for each of i2 beams; f0 the crossing jet (0: none).
// tab, ten to a beam: its light (rgb), its bend, the beam's wrapped phases
// (t*0.6, t*0.45, t*0.3) and the jet's.
[numthreads(8, 8, 1)]
void lumiaPrismMain(uint3 id : SV_DispatchThreadID) {
  if (int(id.x) >= i0 || int(id.y) >= i1 * i2) return;
  const int bi = int(id.y) / i1, j = int(id.y) % i1;
  const float u = (float(id.x) + 0.5) / float(i0), v = (float(j) + 0.5) / float(i1);
  const float x = u * 3.0, y = v * 2.0;
  const uint b = uint(bi * 10);
  const float ca = cos(x * 2.3 + tabAt(b + 4));
  const float cb = cos(y * 2.9 - tabAt(b + 5) + x * 0.8);
  const float cc = cos((x + y) * 1.7 + tabAt(b + 6));
  float gx = 1.38 * ca + 0.4 * cb + 0.51 * cc;
  float gy = 1.45 * cb + 0.51 * cc;
  if (f0 > 0.0) {
    const float xj = v * 3.0 + 7.0, yj = u * 2.0 + 3.0;
    const float ja = cos(xj * 2.3 + tabAt(b + 7));
    const float jb = cos(yj * 2.9 - tabAt(b + 8) + xj * 0.8);
    const float jc = cos((xj + yj) * 1.7 + tabAt(b + 9));
    gx += (1.45 * jb + 0.51 * jc) * f0;
    gy += (1.38 * ja + 0.4 * jb + 0.51 * jc) * f0;
  }
  const float kd = tabAt(b + 3);
  lumiaSplat((u + gx * kd) * float(srcW), (v + gy * kd) * float(srcH), 0, 3,
             float3(tabAt(b), tabAt(b + 1), tabAt(b + 2)));
}

// Only the light above the average shows: f0 raysW, f1 raysP, f2 the water's
// gain, f3 the prism's. Into A (prism rgb, water a) and the sharp cores; the
// pile is emptied for the next frame.
[numthreads(8, 8, 1)]
void lumiaResolveMain(uint3 id : SV_DispatchThreadID) {
  if (id.x >= srcW || id.y >= srcH) return;
  const int i = int(id.y * srcW + id.x);
  const float3 prism = float3(float(lumiaAccum[i * 4]), float(lumiaAccum[i * 4 + 1]),
                              float(lumiaAccum[i * 4 + 2])) / LUMIA_FIXED;
  const float water = float(lumiaAccum[i * 4 + 3]) / LUMIA_FIXED;
  for (int c = 0; c < 4; ++c) lumiaAccum[i * 4 + c] = 0;
  const float3 p = max(float3(0.0, 0.0, 0.0), prism - f1 * 1.25) * f3;
  lumiaA[i] = float4(p, max(0.0, water / f0 - 0.9) * f2);
  lumiaCore[i] = float4(p, 0.0);
}

// One box blur: i0 the prism's radius, i1 the water's, i2 0 across / 1 down,
// i3 0 from A into B / 1 from B into A. Edges clamp, as the CPU's do.
[numthreads(8, 8, 1)]
void lumiaBlurMain(uint3 id : SV_DispatchThreadID) {
  if (id.x >= srcW || id.y >= srcH) return;
  const int W = int(srcW), H = int(srcH), x = int(id.x), y = int(id.y);
  const int r = max(i0, i1);
  float3 rgb = float3(0.0, 0.0, 0.0);
  float a = 0.0;
  for (int k = -r; k <= r; ++k) {
    const int xx = i2 == 0 ? clamp(x + k, 0, W - 1) : x;
    const int yy = i2 == 0 ? y : clamp(y + k, 0, H - 1);
    const float4 s = i3 == 0 ? lumiaA[yy * W + xx] : lumiaB[yy * W + xx];
    if (abs(k) <= i0) rgb += s.rgb;
    if (abs(k) <= i1) a += s.a;
  }
  const float4 o = float4(rgb / float(2 * i0 + 1), a / float(2 * i1 + 1));
  if (i3 == 0) lumiaB[y * W + x] = o; else lumiaA[y * W + x] = o;
}

// The trail: f0 the glow's halo, f1 keep, f2 add; i0 1 to start afresh.
// Light below 1/4096 snaps to zero, as on the CPU.
[numthreads(8, 8, 1)]
void lumiaTrailMain(uint3 id : SV_DispatchThreadID) {
  if (id.x >= srcW || id.y >= srcH) return;
  const int i = int(id.y * srcW + id.x);
  const float4 prev = i0 != 0 ? float4(0.0, 0.0, 0.0, 0.0) : lumiaShown[i];
  const float4 blurred = lumiaA[i];
  float4 o = float4(prev.rgb * f1 + (blurred.rgb * f0 + lumiaCore[i].rgb * 0.5) * f2, prev.a * f1 + blurred.a * f2);
  o *= step(1.0 / 4096.0, o);
  lumiaShown[i] = o;
}

// ---- GENERATED SOURCES: the picture made on the card ---------------------
// (gpu_effects.cpp runGpuSource): the full-size draw. kind 1, LUMIA
// (media_engine.cpp lumiaDraw, line for line): width/height the picture;
// lumiaShown the traced source with its trail (lumia*Main above), srcW x
// srcH, the prism's light in rgb and the water's in a. i0 mode
// (0 tube, 1 mandala, 2 none), i1 mirrors, i2 top/bottom; f0 aspect, f1/f2
// the spin's cos and sin, f3 lens * 0.55, f4 gain, f5 the rim's power; tab:
// each mirror panel's tilt, cos and sin. The CPU reads the rim and the
// screen's response from tables; here they are worked out, within a level.
float4 lumiaAt(int x, int y) { return lumiaShown[y * int(srcW) + x]; }
[numthreads(8, 8, 1)]
void sourceMain(uint3 id : SV_DispatchThreadID) {
  if (id.x >= width || id.y >= height) return;
  const int SW = int(srcW), SH = int(srcH);
  const float cx = float(width) * 0.5, cy = float(height) * 0.5;
  float nx = (float(id.x) + 0.5 - cx) / cx;
  const float ny0 = (float(id.y) + 0.5 - cy) / cy;
  const float nxx = nx * nx, nyy = ny0 * ny0;
  // The round lens: a barrel, dark outside it.
  const float r2 = min(2.0, nxx * 0.5 + nyy * 1.05);
  const float rim = max(0.0, 1.0 - pow(r2, f5 * 0.5));
  const float barrel = 1.0 + f3 * (nxx * 0.55 + nyy);
  nx *= barrel;
  float ny = ny0 * barrel;
  // Spin the whole picture, in true proportions.
  const float rx = nx * f1 - ny * f2 / f0, ry = nx * f2 * f0 + ny * f1;
  nx = rx;
  ny = ry;
  float sxx, syy;
  float seam = 1.0;
  if (i0 == 1 && i1 > 0) {
    // Mandala: a ring of wedges round the centre, each the mirror of the next.
    const float wedge = 3.14159265358979 / float(i1 + 1);
    float ang = atan2(ny, nx * f0);
    const float r = sqrt(nx * nx * f0 * f0 + ny * ny) * 0.45;
    ang -= 2.0 * wedge * floor(ang / (2.0 * wedge));
    if (ang > wedge) ang = 2.0 * wedge - ang;
    sxx = ang / wedge;
    syy = r;
  } else {
    float sy;
    if (i2 != 0) {
      // Top mirrors bottom, round a dark seam.
      sy = abs(ny);
      seam = clamp(sy * 6.0 - 0.15, 0.0, 1.0);
    } else {
      sy = ny * 0.5 + 0.5;
    }
    const float sx = abs(nx);
    syy = sy;
    if (i0 == 0 && i1 > 0) {
      // A tube of mirrors: panels shrink towards the edge, each reflected and
      // tilted a little from the one before.
      const float t = sx * (float(i1) + 0.5) / (1.15 - min(1.1, sx * 0.35));
      const int tile = int(t);
      float f = t - float(tile);
      if ((tile & 1) != 0) f = 1.0 - f;
      const int k = min(tile, 63);
      const float ca = tabAt(uint(k * 2)), sa = tabAt(uint(k * 2 + 1));
      const float qx = f - 0.5, qy = sy - 0.5;
      sxx = qx * ca - qy * sa + 0.5;
      syy = qx * sa + qy * ca + 0.5;
    } else {
      sxx = 0.5 + nx * 0.5;
    }
  }
  // Bilinear; across, past the source's edge the picture folds back.
  const float fold = sxx - 2.0 * floor(sxx * 0.5);
  const float su = min(0.9999, fold > 1.0 ? 2.0 - fold : fold);
  const float fxs = max(0.0, su * float(SW) - 0.5);
  const float fys = max(0.0, clamp(syy, 0.0, 0.999) * float(SH) - 0.5);
  const int x0 = min(int(fxs), SW - 1), y0 = min(int(fys), SH - 1);
  const float tx = fxs - float(x0), ty = fys - float(y0);
  const int x1 = min(x0 + 1, SW - 1), y1 = min(y0 + 1, SH - 1);
  const float4 v = (lumiaAt(x0, y0) * (1.0 - tx) + lumiaAt(x1, y0) * tx) * (1.0 - ty) +
                   (lumiaAt(x0, y1) * (1.0 - tx) + lumiaAt(x1, y1) * tx) * ty;
  const float fade = rim * seam * f4;
  // Each colour saturates on its own: overlaps mix, they do not wash white.
  const float3 light = min(float3(12.0, 12.0, 12.0), (v.rgb + v.a * float3(0.55, 0.75, 1.0)) * fade);
  put(id.xy, float4(floor(255.0 * (1.0 - exp(-light * 0.9)) + 0.5), 255.0));
}

// ---- AN ILLUSION (media_engine.cpp buildIllusion, step for step) -----------
// tab: the four inks (dark, light, body, ground; 0-255), then size, count,
// edge, centre x, centre y, tone and the clock (illusionStep). i0 shape, i1
// form, i2 flow, i3 flip. Every size is a share of the short side, so the
// desk's small copy draws the same picture.
float3 illusionInk(int k) { return float3(tabAt(uint(k * 3)), tabAt(uint(k * 3 + 1)), tabAt(uint(k * 3 + 2))); }
float illusionCover(float u, float v, float a, float b) {
  const float q = sqrt((u * u) / (a * a) + (v * v) / (b * b));
  return clamp((1.0 - q) * min(a, b) + 0.5, 0.0, 1.0);
}
[numthreads(8, 8, 1)]
void illusionMain(uint3 id : SV_DispatchThreadID) {
  if (id.x >= width || id.y >= height) return;
  const float W = float(width), H = float(height);
  const float S = min(W, H);
  const float size = tabAt(12), count = tabAt(13), edge = tabAt(14);
  const float cx = tabAt(15) * W, cy = tabAt(16) * H, tone = tabAt(17), t = tabAt(18);
  const float px = float(id.x) + 0.5, py = float(id.y) + 0.5;
  float3 col;
  if (i0 == 0) {
    // Drift field: the nearest shape's centre, this row of the honeycomb and
    // the rows either side.
    const float pitch = S / (6.0 + count * 34.0);
    const float rowH = pitch * 0.866;
    const float rx = pitch * 0.5 * (0.45 + 0.55 * size);
    const float aspect = i1 == 0 ? 0.53 : (i1 == 1 ? 0.75 : 1.0);
    const float ry = rx * aspect;
    const float e = rx * (0.05 + 0.3 * edge);
    // ROTATION: the pixel turned back into the field's own frame (tab 26).
    const float rot = tabAt(26);
    const float cr = cos(rot), sr = sin(rot);
    const float qx = cx + (px - cx) * cr + (py - cy) * sr;
    const float qy = cy - (px - cx) * sr + (py - cy) * cr;
    const int r0 = int(floor((qy - 0.5) / rowH)) + 1;
    float bestD = 1e30, bx = 0.0, by = 0.0;
    for (int r = r0 - 1; r <= r0 + 1; ++r) {
      const float off = ((r - 1) & 1) != 0 ? pitch * 0.5 : 0.0;
      const int c = lroundf((qx - off) / pitch) + 1;
      const float ex = float(c - 1) * pitch + off, ey = float(r - 1) * rowH;
      const float d = (qx - ex) * (qx - ex) + (qy - ey) * (qy - ey);
      if (d < bestD) { bestD = d; bx = ex; by = ey; }
    }
    const float ddx = bx - cx, ddy = by - cy;
    const float radial = atan2(ddy, ddx);
    float a = i2 == 0 ? radial + 1.5707963 : (i2 == 1 ? radial : (i2 == 2 ? radial + 3.14159265 : sin(ddy / S * 12.0 + t) * 1.2));
    if (i2 != 3) a += t;
    if (i3 != 0) a += 3.14159265;
    const float ca = cos(a), sa = sin(a);
    const float dx = qx - bx, dy = qy - by;
    const float u = dx * ca + dy * sa, v = -dx * sa + dy * ca;
    col = illusionInk(3);
    col += (float3(0.0, 0.0, 0.0) - col) * illusionCover(u - e, v, rx, ry);
    col += (float3(255.0, 255.0, 255.0) - col) * illusionCover(u + e, v, rx, ry);
    col += (illusionInk(2) - col) * illusionCover(u, v, rx * 0.97, ry * 0.85);
    if (i1 == 3) col += (illusionInk(3) - col) * illusionCover(u, v, rx * 0.45, ry * 0.45);
  } else if (i0 == 1) {
    // Ouchi: tiles down, and a disc of tiles across that wanders with speed.
    const float tw = S * (0.025 + 0.11 * size);
    const float th = tw * (0.12 + 0.5 * count);
    const float R = S * (0.08 + 0.4 * edge);
    const float discX = cx + S * 0.04 * cos(t), discY = cy + S * 0.04 * sin(t * 1.3);
    const float qx = px - W * 0.5, qy = py - H * 0.5;
    const bool down = ((int(floor(qx / th)) + int(floor(qy / tw))) & 1) != 0;
    col = down ? illusionInk(0) : illusionInk(1);
    const float ux = px - discX, uy = py - discY;
    const float cover = illusionCover(ux, uy, R, R);
    if (cover > 0.0) {
      const bool across = ((int(floor(ux / tw)) + int(floor(uy / th))) & 1) != 0;
      col += ((across ? illusionInk(0) : illusionInk(1)) - col) * cover;
    }
  } else if (i0 == 3) {
    // Vanishing dots: crosses on a turning grid, three still dots, a point.
    const float pitch = S / (4.0 + count * 20.0);
    const float arm = pitch * (0.15 + 0.3 * edge);
    const float thick = max(1.0, arm * 0.28);
    const float dotR = S * (0.008 + 0.03 * size);
    const float ca = cos(t), sa = sin(t);
    const float qx = px - cx, qy = py - cy;
    const float u = qx * ca + qy * sa, v = -qx * sa + qy * ca;
    const float lu = abs(u - pitch * floor(u / pitch + 0.5));
    const float lv = abs(v - pitch * floor(v / pitch + 0.5));
    const float across = clamp(arm - lu + 0.5, 0.0, 1.0) * clamp(thick * 0.5 - lv + 0.5, 0.0, 1.0);
    const float down = clamp(arm - lv + 0.5, 0.0, 1.0) * clamp(thick * 0.5 - lu + 0.5, 0.0, 1.0);
    col = illusionInk(0);
    const float3 gridInk = float3(tabAt(22), tabAt(23), tabAt(24));
    const float3 dotInk = float3(tabAt(19), tabAt(20), tabAt(21));
    col += (gridInk - col) * max(across, down);
    for (int k = 0; k < 3; ++k) {
      const float a = -1.5707963 + float(k) * 2.0943951;
      const float dx = px - (cx + S * 0.28 * cos(a)), dy = py - (cy + S * 0.28 * sin(a));
      if (abs(dx) <= dotR + 1.0 && abs(dy) <= dotR + 1.0) col += (dotInk - col) * illusionCover(dx, dy, dotR, dotR);
    }
    if (abs(qx) <= dotR + 1.0 && abs(qy) <= dotR + 1.0) col += (illusionInk(1) - col) * illusionCover(qx, qy, dotR * 0.6, dotR * 0.6);
  } else if (i0 == 4) {
    // Scintillating grid: grey streets, a light disc at every crossing.
    const float pitch = S / (4.0 + count * 20.0);
    const float bar = pitch * (0.06 + 0.25 * edge);
    const float disc = bar * (0.5 + 0.4 * size);
    const float drift = t * pitch * 0.3;
    const float qx = px - cx + drift, qy = py - cy + drift;
    const float lx = abs(qx - pitch * floor(qx / pitch + 0.5));
    const float ly = abs(qy - pitch * floor(qy / pitch + 0.5));
    col = illusionInk(0);
    const float3 grey = floor(clamp(illusionInk(1) * tone, 0.0, 255.0) + 0.5);
    col += (grey - col) * clamp(bar * 0.5 - min(lx, ly) + 0.5, 0.0, 1.0);
    if (lx <= disc + 1.0 && ly <= disc + 1.0) col += (illusionInk(1) - col) * illusionCover(lx, ly, disc, disc);
  } else if (i0 == 5) {
    // Spinning dancer: the flattened limbs (illusionStep), as capsules.
    col = illusionInk(1);
    const float qx = (px - cx) / S, qy = (py - cy) / S;
    float cover = 0.0;
    const int limbs = int(tabAt(25));
    for (int k = 0; k < limbs; ++k) {
      const uint b = uint(32 + k * 5);
      const float ax = qx - tabAt(b), ay = qy - tabAt(b + 1);
      const float dx = tabAt(b + 2) - tabAt(b), dy = tabAt(b + 3) - tabAt(b + 1);
      const float len2 = dx * dx + dy * dy;
      const float h = len2 > 0.0 ? clamp((ax * dx + ay * dy) / len2, 0.0, 1.0) : 0.0;
      const float ex = ax - dx * h, ey = ay - dy * h;
      cover = max(cover, clamp(0.5 - (sqrt(ex * ex + ey * ey) - tabAt(b + 4)) * S, 0.0, 1.0));
    }
    col += (illusionInk(0) - col) * cover;
  } else {
    // Cafe wall: rows shifted d * {0, 1, 2, 1}, split by grey mortar.
    const float T = S * (0.04 + 0.16 * size);
    const float mortar = T * (0.01 + 0.12 * edge);
    const float d = count * T * 0.5 * cos(t);
    const float qy = py - H * 0.5;
    const int r = int(floor(qy / T));
    const float within = qy - float(r) * T;
    const int w4 = ((r % 4) + 4) % 4;
    const float shift = d * (w4 == 0 ? 0.0 : (w4 == 2 ? 2.0 : 1.0));
    const float toEdge = min(within, T - within);
    const float mortarCover = clamp(mortar * 0.5 - toEdge + 0.5, 0.0, 1.0);
    const bool dark = (int(floor((px - W * 0.5 - shift) / T)) & 1) == 0;
    col = dark ? illusionInk(0) : illusionInk(1);
    const float3 grey = floor(clamp(illusionInk(1) * tone, 0.0, 255.0) + 0.5);
    col += (grey - col) * mortarCover;
  }
  put(id.xy, float4(floor(clamp(col, 0.0, 255.0) + 0.5), 255.0));
}


// ---- SWIRL'S ECHO (media_engine.cpp buildSwirlEchoAt and echoPixel, step for step)
// tab: 0 how far the newest copy has fallen (copies), 1 the turn a copy, 2
// zoom, 3-4 the eye, 5 the warp's size, 6 the spin, 7-8 the warp's phases, 9
// the hue's drift (sixths), 10-17 the other two eyes (x, y, strength, which
// way), from 18 the palette's bands (0-255). i0 the newest copy's number, i2
// the bands. Drawn per pixel at the output's size, edges a pixel soft. Each
// copy's cut is worked out at the CPU's two table angles and blended, as the
// CPU reads its table; copy -1 is the ring being laid this moment.
void echoStamp(float tau, float a, out float lo, out float hi, out float body, out float open) {
  const float mid = 0.70078 + 0.18 * sin(tau * 0.71 + 0.4) + 0.08 * sin(tau * 1.9);
  const float thick = 0.16 + 0.08 * sin(tau * 0.53 + 2.0);
  const float gate = -0.66 + 0.18 * sin(tau * 0.37 + 1.3);
  const float g = 0.55 * cos(5.0 * a + tau * 0.90) + 0.35 * cos(3.0 * a - tau * 1.30 + 1.1) +
                  0.25 * cos(2.0 * a - tau * 0.43 - 0.7);
  const float beat = sin(tau * 9.0 + 0.5 * cos(2.0 * a + tau * 0.8) + 0.3 * sin(3.0 * a - tau * 0.5));
  open = min((g - gate) / 4.3, (beat + 0.80) / 1.3);
  const float x1 = a * (38.0 / 6.2831853) + tau * 0.06, x2 = a * (41.0 / 6.2831853) - tau * 0.17;
  const float tooth1 = abs(x1 - floor(x1) - 0.5) * 2.0 - 0.5;
  const float tooth2 = abs(x2 - floor(x2) - 0.5) * 2.0 - 0.5;
  lo = mid + 0.007 * tooth1 + 0.030 * sin(a * 9.0 + tau * 0.5);
  hi = mid + thick * (0.35 + 0.65 * clamp((g - gate) * 2.5, 0.0, 1.0)) + 0.012 * tooth2 + 0.040 * sin(a * 7.0 - tau * 0.4);
  body = sqrt(clamp((beat + 0.80) / 1.80, 0.0, 1.0));
}
float3 echoColour(float tau) {
  const int bands = i2;
  float at = fmod(tau * 2.4, float(bands));
  if (at < 0.0) at += float(bands);
  const int k0 = int(at) % bands, k1 = (k0 + 1) % bands;
  float fr = at - floor(at);
  fr = fr * fr * (3.0 - 2.0 * fr);
  const float3 c0 = float3(tabAt(uint(18 + k0 * 3)), tabAt(uint(19 + k0 * 3)), tabAt(uint(20 + k0 * 3)));
  const float3 c1 = float3(tabAt(uint(18 + k1 * 3)), tabAt(uint(19 + k1 * 3)), tabAt(uint(20 + k1 * 3)));
  const float3 base = floor(c0 + (c1 - c0) * fr + 0.5) / 255.0;
  const float seam = pow(max(0.0, sin(tau * 0.9 + 2.0 * sin(tau * 0.31))), 6.0);
  const float r = base.r, g = base.g, b = base.b;
  const float hiC = max(r, max(g, b)), loC = min(r, min(g, b)), delta = hiC - loC;
  float h = 0.0;
  if (delta > 0.0) h = hiC == r ? (g - b) / delta : (hiC == g ? (b - r) / delta + 2.0 : (r - g) / delta + 4.0);
  float s = hiC > 0.0 ? delta / hiC : 0.0;
  if (s > 0.05) {
    s = max(s, 0.90) * (0.93 + 0.07 * sin(tau * 1.7 + 0.5));
    h += tabAt(9) + 1.2 * seam;
  }
  const float v = 0.74 + 0.26 * max(hiC, 0.5 + 0.5 * sin(tau * 0.9));
  h = fmod(fmod(h, 6.0) + 6.0, 6.0);
  const float fh = h - floor(h), pp = v * (1.0 - s), q = v * (1.0 - s * fh), u = v * (1.0 - s * (1.0 - fh));
  const int sector = int(h) % 6;
  if (sector == 0) return float3(v, u, pp);
  if (sector == 1) return float3(q, v, pp);
  if (sector == 2) return float3(pp, v, u);
  if (sector == 3) return float3(pp, q, v);
  if (sector == 4) return float3(u, pp, v);
  return float3(v, pp, q);
}
// Copy k's cut where the pixel's ray meets it (k -1: the ring being laid
// now), and how deep inside it the pixel is: from its inside edge, its outside
// edge and its gaps. Returns the copy's log radius at the pixel.
float echoSample(int k, float U0, float A0, float frac, float turn, out float3 d, out float body, out float tau) {
  const float age = k < 0 ? 0.0 : frac + float(k);
  const float uu = U0 + age * 0.030;
  float at = (A0 + age * turn) * (512.0 / 6.2831853);
  at -= floor(at / 512.0) * 512.0;
  tau = k < 0 ? (float(i0) + frac) / 33.0 : float(i0 - k) / 33.0;
  const int a0 = int(at) % 512, a1 = (a0 + 1) % 512;
  const float fa = at - floor(at);
  float lo0, hi0, b0, o0, lo1, hi1, b1, o1;
  echoStamp(tau, float(a0) * (6.2831853 / 512.0), lo0, hi0, b0, o0);
  echoStamp(tau, float(a1) * (6.2831853 / 512.0), lo1, hi1, b1, o1);
  const float lo = lo0 + (lo1 - lo0) * fa, hi = hi0 + (hi1 - hi0) * fa;
  body = b0 + (b1 - b0) * fa;
  d = float3(uu - lo, hi - uu, o0 + (o1 - o0) * fa);
  return uu;
}
float echoFade(float age) {
  return clamp((96.0 - age) / 36.0, 0.0, 1.0) * (0.62 + 0.38 * exp(-age / 30.0));
}
// The trail between two copies next to each other (echoSweep in media_engine.cpp).
void echoSweep(float3 a, float3 b, out float peak, out float at) {
  peak = min(a.x, min(a.y, a.z));
  at = 0.0;
  const float end = min(b.x, min(b.y, b.z));
  if (end > peak) {
    peak = end;
    at = 1.0;
  }
  for (int i = 0; i < 3; ++i)
    for (int j = i + 1; j < 3; ++j) {
      const float slope = (b[i] - a[i]) - (b[j] - a[j]);
      if (abs(slope) < 1e-9) continue;
      const float s = (a[j] - a[i]) / slope;
      if (s > 0.0 && s < 1.0) {
        const float3 m = a + (b - a) * s;
        const float d = min(m.x, min(m.y, m.z));
        if (d > peak) {
          peak = d;
          at = s;
        }
      }
    }
  if (peak > 0.0) {
    float front = 0.0;
    for (int i = 0; i < 3; ++i)
      if (a[i] <= 0.0 && b[i] > a[i]) front = max(front, -a[i] / (b[i] - a[i]));
    at = front;
  }
}
[numthreads(8, 8, 1)]
void swirlEchoMain(uint3 id : SV_DispatchThreadID) {
  if (id.x >= width || id.y >= height) return;
  const float H = float(height);
  const float aspect = float(width) / H;
  const float v = 1.0 - (float(id.y) + 0.5) / H * 2.0;
  const float u = (float(id.x) + 0.5) / H * 2.0 - aspect;
  const float frac = tabAt(0), turn = tabAt(1), zoom = tabAt(2), marble = tabAt(5);
  float zx = (u - tabAt(3)) / zoom, zy = (v - tabAt(4)) / zoom;
  if (marble > 0.0) {
    const float wx = zx + marble * sin(zy * 2.3 + tabAt(7));
    zy += marble * cos(zx * 1.9 - tabAt(8));
    zx = wx;
  }
  float sink = 0.0, steep = 0.0;
  for (int e = 0; e < 2; ++e) {
    const float ex = tabAt(uint(10 + e * 4)), ey = tabAt(uint(11 + e * 4));
    const float come = tabAt(uint(12 + e * 4)), dir = tabAt(uint(13 + e * 4));
    if (come <= 1e-4) continue;
    const float dx = zx - ex, dy = zy - ey;
    const float r = sqrt(dx * dx + dy * dy);
    const float ang = dir * come * 2.4 * exp(-r * r / 0.25) / (0.22 + r);
    const float ca = cos(ang), sa = sin(ang);
    zx = ex + dx * ca - dy * sa;
    zy = ey + dx * sa + dy * ca;
    sink += 0.5 * come * log(max(1e-12, r / (r + 0.40)));
    steep += 0.5 * come * (1.0 / max(1e-6, r) - 1.0 / (r + 0.40));
  }
  float3 rgb = float3(0.0, 0.0, 0.0);
  const float rz = sqrt(zx * zx + zy * zy);
  if (rz > 1e-9 && sink >= -27.0) {
    const float U0 = log(rz) + sink;
    const float A0 = atan2(zy, zx) + tabAt(6);
    const float pix = max(1e-6, (1.0 / rz + steep) * 2.0 / (H * zoom));
    const float rimShow = clamp((0.030 / pix - 2.0) / 3.0, 0.0, 1.0);
    const float first = ceil((0.40 - U0 - pix) / 0.030 - frac);
    if (first < 96.0) {
      int k = max(0, int(first));
      float3 da, db;
      float bodyA, bodyB, tauA, tauB;
      float uuA = echoSample(k - 1, U0, A0, frac, turn, da, bodyA, tauA);
      float cover = 0.0, miss = 1e9, lastNear = -1e9, nearBefore = -1e9, runBest = 0.0;
      bool inRun = false;
      float3 runCol = float3(0.0, 0.0, 0.0);
      for (; k < 96; ++k) {
        if (uuA > 1.27 + pix) break;
        const float uuB = echoSample(k, U0, A0, frac, turn, db, bodyB, tauB);
        float peak, s;
        echoSweep(da, db, peak, s);
        if (peak > -0.5 * pix) {
          if (!inRun) {
            inRun = true;
            runBest = peak;
            const float fadeA = echoFade(k - 1 < 0 ? 0.0 : frac + float(k - 1)), fadeB = echoFade(frac + float(k));
            const float body = bodyA + (bodyB - bodyA) * s;
            const float fade = fadeA + (fadeB - fadeA) * s;
            const float glow = clamp((body - 0.80) / 0.20, 0.0, 1.0);
            const float gloss = 0.24 * glow * glow * fade;
            const float deepen = 1.0 + 0.8 * (1.0 - body);
            const float shade = (0.74 + 0.26 * body) * fade;
            const float shadow = 1.0 - 0.72 * exp(-miss / 0.05);
            const float edge = min(abs(da.x), abs(db.x));
            const float rim = 0.30 * rimShow * fade * clamp(1.0 - edge / (0.9 * pix), 0.0, 1.0);
            const float3 colA = echoColour(tauA), colB = echoColour(tauB);
            float3 e = pow(colA + (colB - colA) * s, float3(deepen, deepen, deepen)) * shade * shadow;
            e += (float3(1.0, 1.0, 1.0) - e) * gloss;
            e += (float3(1.0, 1.0, 1.0) - e) * rim;
            runCol = e;
          } else {
            runBest = max(runBest, peak);
          }
          if (runBest >= 0.5 * pix) {
            rgb += (1.0 - cover) * runCol;
            cover = 1.0;
            break;
          }
        } else {
          if (inRun) {
            const float w = (1.0 - cover) * clamp(runBest / pix + 0.5, 0.0, 1.0);
            rgb += w * runCol;
            cover += w;
            inRun = false;
            lastNear = -1e9;
            nearBefore = -1e9;
            if (cover > 0.996) break;
          }
          const float near0 = min(da.x, da.z), near1 = min(db.x, db.z);
          float nearest = max(near0, near1);
          const float slope = (db.x - da.x) - (db.z - da.z);
          if (abs(slope) > 1e-9) {
            const float x = (da.z - da.x) / slope;
            if (x > 0.0 && x < 1.0) nearest = max(nearest, da.x + (db.x - da.x) * x);
          }
          if (nearest < lastNear && lastNear >= nearBefore && lastNear < 0.0) miss = min(miss, -lastNear);
          nearBefore = lastNear;
          lastNear = nearest;
        }
        da = db;
        bodyA = bodyB;
        tauA = tauB;
        uuA = uuB;
      }
      if (inRun && cover < 1.0) rgb += (1.0 - cover) * clamp(runBest / pix + 0.5, 0.0, 1.0) * runCol;
    }
  }
  put(id.xy, float4(floor(clamp(rgb, 0.0, 1.0) * 255.0 + 0.5), 255.0));
}

// ---- SWIRL'S STRATA (media_engine.cpp buildSwirlStrata, step for step) -----
// Each layer is laid in lumiaA by the CPU (strataFrameFor), STRATA_STRIDE
// float4s apiece: centre and rMin, normal and rMax, e1 and rOut, e2 and the
// ink's width, colour and light, then the 256-entry radius table. tab: 0-1
// the view's shift, 2 the light shafts' phase. i0 the layers, i1 the cells.
// Drawn in the CPU's cells, each one colour.
#define STRATA_STRIDE 69
float strataRadius(int base, int i) { return lumiaA[base + 5 + (i >> 2)][i & 3]; }
[numthreads(8, 8, 1)]
void swirlStrataMain(uint3 id : SV_DispatchThreadID) {
  if (id.x >= width || id.y >= height) return;
  const int W = int(width), H = int(height);
  const int cw = min(W, clamp(i1, 64, 960));
  const int ch = clamp((H * cw + W / 2) / W, 1, H);
  const int cx = ((int(id.x) + 1) * cw - 1) / W, cy = ((int(id.y) + 1) * ch - 1) / H;
  const float aspect = float(cw) / float(ch);
  const float v = 1.0 - (float(cy) + 0.5) / float(ch) * 2.0;
  const float u = (float(cx) + 0.5) / float(ch) * 2.0 - aspect;
  const float ru = u + tabAt(0), rv = v + tabAt(1), rz = 1.0;
  const float rayLen = sqrt(ru * ru + rv * rv + rz * rz);
  float3 c = float3(0.03, 0.01, 0.04);   // the dark at the end of the tunnel
  int fallback = -1;
  bool found = false;
  for (int k = 0; k < i0; ++k) {
    const int base = k * STRATA_STRIDE;
    const float4 cr = lumiaA[base], nr = lumiaA[base + 1], e1 = lumiaA[base + 2], e2 = lumiaA[base + 3];
    const float denom = ru * nr.x + rv * nr.y + rz * nr.z;
    if (abs(denom) < 1e-4) continue;
    const float s = (cr.x * nr.x + cr.y * nr.y + cr.z * nr.z) / denom;
    if (s <= 0.0) continue;
    const float qx = s * ru - cr.x, qy = s * rv - cr.y, qz = s * rz - cr.z;
    const float lx = qx * e1.x + qy * e1.y + qz * e1.z;
    const float ly = qx * e2.x + qy * e2.y + qz * e2.z;
    const float rho = sqrt(lx * lx + ly * ly);
    const float rMin = cr.w, rMax = nr.w, rOut = e1.w, inkw = e2.w;
    if (rho <= rMin) continue;   // in the hole: look further in
    if (rho > rOut) {            // past the sheet's edge
      if (fallback < 0) fallback = k;
      continue;
    }
    float R = rMax;
    if (rho < rMax + max(inkw, 0.05) * s) {
      float at = atan2(ly, lx) / 6.2831853 * 256.0;
      at -= floor(at / 256.0) * 256.0;
      const int a0 = int(at) % 256;
      const float f = at - floor(at);
      R = strataRadius(base, a0) + (strataRadius(base, (a0 + 1) % 256) - strataRadius(base, a0)) * f;
      if (rho <= R) continue;
    }
    if (abs(denom) / rayLen < 0.25) {   // edge-on: only a corner nothing else covers
      if (fallback < 0) fallback = k;
      continue;
    }
    const float4 col = lumiaA[base + 4];
    if (rho - R < inkw * s) {
      c = float3(0.02, 0.02, 0.03);
    } else {
      const float shade = 0.78 + 0.22 * min(1.0, (rho - R) / (0.05 * s + 1e-6));
      const float shaft = max(0.0, sin((u * 1.3 + v) * 2.2 + tabAt(2)));
      c = col.rgb * (col.a * shade * (0.93 + 0.12 * shaft * shaft));
    }
    found = true;
    break;
  }
  if (!found && fallback >= 0) {
    const float4 col = lumiaA[fallback * STRATA_STRIDE + 4];
    c = col.rgb * col.a;
  }
  put(id.xy, float4(floor(clamp(c, 0.0, 1.0) * 255.0 + 0.5), 255.0));
}

// ---- SWIRL'S PAINT (media_engine.cpp buildSwirlPaint, step for step) -------
// tab: 0-23 the palette's bands (0-255), 24 zoom, 25 twist, 26 flow, 27-28
// the eye, 29-33 the clock's five phases. i0 the cells, i1 the bands. Drawn
// in the CPU's cells, each one colour.
[numthreads(8, 8, 1)]
void swirlPaintMain(uint3 id : SV_DispatchThreadID) {
  if (id.x >= width || id.y >= height) return;
  const int W = int(width), H = int(height);
  const int cw = min(W, clamp(i0, 64, 960));
  const int ch = clamp((H * cw + W / 2) / W, 1, H);
  const int cx = ((int(id.x) + 1) * cw - 1) / W, cy = ((int(id.y) + 1) * ch - 1) / H;
  const int bands = i1;
  const float s = float(min(cw, ch));
  const float zoom = tabAt(24), twist = tabAt(25), flow = tabAt(26);
  const float ox = tabAt(27) * float(cw), oy = tabAt(28) * float(ch);
  float x = (float(cx) + 0.5 - ox) / s * 2.0 / zoom, y = (float(cy) + 0.5 - oy) / s * 2.0 / zoom;
  const float r = sqrt(x * x + y * y);
  const float a = atan2(y, x) + twist * 1.4 / (r + 0.35) + tabAt(29);
  x = r * cos(a) * 3.2;
  y = r * sin(a) * 3.2;
  for (int i = 0; i < 4; ++i) {
    x += 0.55 * flow * sin(y * 1.27 + tabAt(30) + float(i) * 1.71);
    y += 0.55 * flow * cos(x * 1.09 - tabAt(31) + float(i) * 2.29);
  }
  float level = (sin(x * 0.83 + y * 0.61) * 0.5 + 0.5) * float(bands) + 0.35 * sin(r * 3.0 - tabAt(32));
  level = fmod(level + float(bands) * 4.0, float(bands));
  const int k0 = int(level) % bands, k1 = (k0 + 1) % bands;
  float f = level - floor(level);
  f = f < 0.8 ? 0.0 : (f - 0.8) / 0.2;   // mostly flat paint, a soft run into the next colour
  f = f * f * (3.0 - 2.0 * f);
  const float sheen = pow(max(0.0, sin(x * 0.9 - y * 0.7 + tabAt(33))), 14.0) * 0.35;
  const float3 p0 = float3(tabAt(uint(k0 * 3)), tabAt(uint(k0 * 3 + 1)), tabAt(uint(k0 * 3 + 2)));
  const float3 p1 = float3(tabAt(uint(k1 * 3)), tabAt(uint(k1 * 3 + 1)), tabAt(uint(k1 * 3 + 2)));
  const float3 base = (p0 + (p1 - p0) * f) / 255.0;
  const float3 c = base + (float3(1.0, 1.0, 1.0) - base) * sheen;
  put(id.xy, float4(floor(clamp(c, 0.0, 1.0) * 255.0 + 0.5), 255.0));
}

// ---------------------------------------------------------------------------
// MEGA RIPPLE (cue_effects.hpp applyMegaRipple). The water -- the wave
// equation, the rain, RIPPLE DROP -- is the CPU's own megaRippleWater, run on
// the CPU and handed over as `table`: i2 x i3 cells of (slope x, slope y,
// light, glow). The pool (FLOW and MELT) is a kept picture (Pass::kept), at
// half size, in 8 bits with Melt's dithered rounding where the CPU keeps 8.8.
float4 mripCell(int x, int y) { return table.Load(int3(clamp(x, 0, i2 - 1), clamp(y, 0, i3 - 1), 0)); }
float4 mripGrid(float gxf, float gyf) {   // the CPU's mix4
  const int rx0 = int(gxf), ry0 = int(gyf);
  const float rtx = gxf - rx0, rty = gyf - ry0;
  const int rx1 = min(i2 - 1, rx0 + 1), ry1 = min(i3 - 1, ry0 + 1);
  return (mripCell(rx0, ry0) * (1.0 - rtx) + mripCell(rx1, ry0) * rtx) * (1.0 - rty) +
         (mripCell(rx0, ry1) * (1.0 - rtx) + mripCell(rx1, ry1) * rtx) * rty;
}
float3 mripPoolAt(float sx, float sy) {   // the kept pool (aux), bilinear, in bytes
  const int x0 = int(sx), y0 = int(sy);
  const float tx = sx - x0, ty = sy - y0;
  const int x1 = min(int(auxW) - 1, x0 + 1), y1 = min(int(auxH) - 1, y0 + 1);
  const float3 a = float3(auxTexel(x0, y0).rgb), b = float3(auxTexel(x1, y0).rgb);
  const float3 c = float3(auxTexel(x0, y1).rgb), d = float3(auxTexel(x1, y1).rgb);
  return (a * (1.0 - tx) + b * tx) * (1.0 - ty) + (c * (1.0 - tx) + d * tx) * ty;
}
// The pool's first frame: the picture, one pixel in four (as the CPU's "fresh").
[numthreads(8, 8, 1)]
void mripInitMain(uint3 id : SV_DispatchThreadID) {
  if (id.x >= width || id.y >= height) return;
  const int ix = min(int(srcW) - 1, int(id.x) * 2), iy = min(int(srcH) - 1, int(id.y) * 2);
  put(id.xy, float4(float3(texel(ix, iy).rgb), 255.0));
}
// One frame of the pool: carried along a slow current plus the water's slope,
// and kept (f1) against the live picture. f0 push, f2 FLOW, f5-f8 the
// current's phases.
[numthreads(8, 8, 1)]
void mripStepMain(uint3 id : SV_DispatchThreadID) {
  if (id.x >= width || id.y >= height) return;
  const int x = int(id.x), y = int(id.y), PW = int(width), PH = int(height);
  const float qx = float(x) / PW, qy = float(y) / PH;
  const float4 cell = mripCell(min(i2 - 1, x * i2 / PW), min(i3 - 1, y * i3 / PH));
  const float fxv = f0 * (sin(qy * 5.0 + f5) + sin((qx + qy) * 3.5 - f6)) * 0.5 + cell.r * 2.0 * f2;
  const float fyv = f0 * (cos(qx * 5.0 - f7) + cos((qx - qy) * 4.0 + f8)) * 0.5 + cell.g * 2.0 * f2;
  const float sx = clamp(x - fxv, 0.0, PW - 1.001), sy = clamp(y - fyv, 0.0, PH - 1.001);
  const float3 old = mripPoolAt(sx, sy);
  const int ix = min(int(srcW) - 1, x * 2), iy = min(int(srcH) - 1, y * 2);
  const float3 here = float3(texel(ix, iy).rgb);
  const float3 v = here * (1.0 - f1) + old * f1;
  const float3 d = float3(meltDither(id.xy, 0u), meltDither(id.xy, 1u), meltDither(id.xy, 2u));
  put(id.xy, float4(clamp(round(v + d), 0.0, 255.0), 255.0));
}
// The picture through the water: f0 the bend, f1 the pool's share, i0 the
// colour (0 its own, 1 chrome, 2 gold), i1 whether the pool is used.
[numthreads(8, 8, 1)]
void mripShowMain(uint3 id : SV_DispatchThreadID) {
  if (id.x >= width || id.y >= height) return;
  const int x = int(id.x), y = int(id.y);
  const float W = float(width), H = float(height);
  const float gyf = clamp((y + 0.5) * i3 / H - 0.5, 0.0, i3 - 1.001);
  const float gxf = clamp((x + 0.5) * i2 / W - 0.5, 0.0, i2 - 1.001);
  const float4 g = mripGrid(gxf, gyf);
  const float sx = clamp(x + g.r * f0, 0.0, W - 1.001), sy = clamp(y + g.g * f0, 0.0, H - 1.001);
  const int x0 = int(sx), y0 = int(sy);
  const float tx = sx - x0, ty = sy - y0;
  const float4 p00 = float4(texel(x0, y0)), p10 = float4(texel(x0 + 1, y0));
  const float4 p01 = float4(texel(x0, y0 + 1)), p11 = float4(texel(x0 + 1, y0 + 1));
  const float4 pic = (p00 * (1.0 - tx) + p10 * tx) * (1.0 - ty) + (p01 * (1.0 - tx) + p11 * tx) * ty;
  float3 c = pic.rgb;
  if (i1 != 0) {
    const float px = clamp(sx * 0.5 - 0.25, 0.0, float(auxW) - 1.001), py = clamp(sy * 0.5 - 0.25, 0.0, float(auxH) - 1.001);
    c = c * (1.0 - f1) + mripPoolAt(px, py) * f1;
  }
  if (i0 != 0) {
    const float lum = (0.3 * c.r + 0.55 * c.g + 0.15 * c.b) / 255.0;
    if (i0 == 1) {
      const float v = lum * lum * (3.0 - 2.0 * lum) * 255.0;
      c = float3(v * 0.82, v * 0.88, v);
    } else {
      const float a = clamp(lum / 0.6, 0.0, 1.0), b = clamp((lum - 0.6) / 0.4, 0.0, 1.0);
      c = float3((0.12 + (0.95 - 0.12) * a + (1.0 - 0.95) * b) * 255.0,
                 (0.04 + (0.62 - 0.04) * a + (0.93 - 0.62) * b) * 255.0,
                 (0.0 + 0.08 * a + (0.6 - 0.08) * b) * 255.0);
    }
  }
  put(id.xy, float4(clamp8(c.r * g.b + g.a), clamp8(c.g * g.b + g.a), clamp8(c.b * g.b + g.a), floor(pic.a)));
}

// The Tunneller's kernels are a third of this file, and Neon Drift's march
// is big too. Direct3D 11 compiles the
// file once per entry at run time, so the others are compiled without them
// (DECKBOY_CORE_ONLY, gpu_effects.cpp): the launch warm-up takes as long as
// it did before the Tunneller came, and the outputs' first transitions and
// effects reach the card as soon as they did.
#ifndef DECKBOY_CORE_ONLY
// ---------------------------------------------------------------------------
// THE SUTEKH TIME TUNNELLER (engine/sutekh_tunneller.hpp, the reference: its
// signalAt and render, step for step). MediaEngine::planGpuSource moves the
// tunnel on and works out the frame's numbers on the CPU (sutekh::stepFrame,
// numbersFor, packForCard: tab, laid out as SR_* and ST_* below); these
// kernels do the pixels. srcW x srcH is the internal raster (IW x IH), n
// pixels; the source's buffers hold four times n each:
//   lumiaAccum  the frame store, sixteen frames of packed RGB8
//   lumiaA      [0, n) and [n, 2n) the two feedback pictures (one read, one
//               written, swapped each frame); [2n, 3n) the beam, four floats
//               an element, sent from the CPU; [3n, 4n) the scan lines'
//               signals, four an element
//   lumiaB      the glow's two halves [0, n) and [n, 2n), the picture with
//               its glow [2n, 3n), and after the composite stage [3n, 4n)
// Two numbers the CPU keeps large (the wobble's phase and each flow wave's)
// come already turned back into one turn: a graphics card's sine of a number
// in the thousands is not the CPU's.
#define SR_fA tabAt(0)
#define SR_fB tabAt(1)
#define SR_shapeA tabAt(2)
#define SR_shapeB tabAt(3)
#define SR_hA tabAt(4)
#define SR_vA tabAt(5)
#define SR_rA tabAt(6)
#define SR_hB tabAt(7)
#define SR_vB tabAt(8)
#define SR_rB tabAt(9)
#define SR_driftA tabAt(10)
#define SR_driftB tabAt(11)
#define SR_fm tabAt(12)
#define SR_sum tabAt(13)
#define SR_diff tabAt(14)
#define SR_mul tabAt(15)
#define SR_logic tabAt(16)
#define SR_key tabAt(17)
#define SR_keyLevel tabAt(18)
#define SR_keySoft tabAt(19)
#define SR_wobble tabAt(20)
#define SR_wobbleFreq tabAt(21)
#define SR_wobbleRate tabAt(22)
#define SR_twist tabAt(23)
#define SR_twistRate tabAt(24)
#define SR_bend tabAt(25)
#define SR_zoom tabAt(26)
#define SR_spin tabAt(27)
#define SR_figure tabAt(28)
#define SR_figureSides tabAt(29)
#define SR_figureSize tabAt(30)
#define SR_orbit tabAt(31)
#define SR_orbitRate tabAt(32)
#define SR_lines tabAt(33)
#define SR_lineCount tabAt(34)
#define SR_lineLift tabAt(35)
#define SR_lineWidth tabAt(36)
#define SR_beam tabAt(37)
#define SR_beamA tabAt(38)
#define SR_beamB tabAt(39)
#define SR_beamRate tabAt(40)
#define SR_scope tabAt(41)
#define SR_sprites tabAt(42)
#define SR_spriteGrid tabAt(43)
#define SR_fill tabAt(44)
#define SR_hue tabAt(45)
#define SR_hueSpread tabAt(46)
#define SR_hueCycle tabAt(47)
#define SR_sat tabAt(48)
#define SR_levels tabAt(49)
#define SR_quant tabAt(50)
#define SR_mono tabAt(51)
#define SR_tintR tabAt(52)
#define SR_tintG tabAt(53)
#define SR_tintB tabAt(54)
#define SR_gain tabAt(55)
#define SR_contrast tabAt(56)
#define SR_kaleido tabAt(57)
#define SR_mirrorX tabAt(58)
#define SR_mirrorY tabAt(59)
#define SR_fb tabAt(60)
#define SR_fbZoom tabAt(61)
#define SR_fbRotate tabAt(62)
#define SR_fbHue tabAt(63)
#define SR_echo tabAt(64)
#define SR_echoGap tabAt(65)
#define SR_echoHue tabAt(66)
#define SR_pixel tabAt(67)
#define SR_scan tabAt(68)
#define SR_composite tabAt(69)
#define SR_glow tabAt(70)
#define SR_noise tabAt(71)
#define SR_audio tabAt(72)
#define ST_ASP tabAt(80)
#define ST_REACH tabAt(81)
#define ST_PHA tabAt(82)
#define ST_PHB tabAt(83)
#define ST_WOB tabAt(84)
#define ST_SPIN tabAt(85)
#define ST_CYC tabAt(86)
#define ST_SPINCOS tabAt(87)
#define ST_SPINSIN tabAt(88)
#define ST_SWAY tabAt(89)
#define ST_ORBITU tabAt(90)
#define ST_ORBITV tabAt(91)
#define ST_COLOURTURN tabAt(92)
#define ST_AUDIO tabAt(93)
#define ST_ZOOM tabAt(94)
#define ST_SPRITEFRAME tabAt(95)
#define ST_BEAMGROW tabAt(96)
#define ST_FIGUREGROW tabAt(97)
#define ST_SPRITEGROW tabAt(98)
#define ST_SPRITEFULL tabAt(99)
#define ST_BETWEEN tabAt(100)
#define ST_FLOWCU tabAt(101)
#define ST_FLOWCV tabAt(102)
#define ST_FLOWTURN tabAt(103)
#define ST_FLOW 104
#define ST_FBAMOUNT tabAt(128)
#define ST_BRIGHT tabAt(129)
#define ST_FZC tabAt(130)
#define ST_FZS tabAt(131)
#define ST_FBTURN 132
#define ST_LINEDY tabAt(141)
#define ST_LINEHALF tabAt(142)
#define ST_LINEROWS int(tabAt(143))
#define ST_ECHOTURN 145
#define ST_BEAMRGB float3(tabAt(172), tabAt(173), tabAt(174))
#define ST_B0 tabAt(175)
#define ST_B1 tabAt(176)
#define ST_BW tabAt(177)
#define ST_BLOCKMIX tabAt(178)
#define ST_NOISE tabAt(179)
#define ST_CRAWL tabAt(180)
#define ST_ECHOSLOT 183
#define ST_ECHONEXT 190
#define ST_ECHOMIX 193
#define ST_BEAMON tabAt(189)
#define SUTEKH_TAU 6.283185307179586

float sutekhFract(float x) { return x - floor(x); }
// The figure's polygon: how far outside an n-sided one of circumradius `size`.
float sutekhPolygon(float frad, float ang0, float n, float size) {
  const float seg = SUTEKH_TAU / n;
  const float ang = ang0 - seg * floor(ang0 / seg) - seg * 0.5;
  return frad * cos(ang) / cos(seg * 0.5) - size;
}
// A wave in 0-1 (sutekh::waveOf): shape 0 a sine, 0.5 a triangle, 1 a square.
float sutekhWave(float cycles, float shape) {
  const float p = sutekhFract(cycles);
  const float s = sin(SUTEKH_TAU * p);
  if (shape == 0.0) return 0.5 + 0.5 * s;
  const float tri = 1.0 - 4.0 * abs(sutekhFract(p + 0.25) - 0.5);
  if (shape <= 0.5) return 0.5 + 0.5 * (s + (tri - s) * (shape * 2.0));
  const float sq = tanh(s * 9.0) / tanh(9.0);
  return 0.5 + 0.5 * (tri + (sq - tri) * ((shape - 0.5) * 2.0));
}
uint sutekhHash(uint x) {
  x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; x ^= x >> 16;
  return x;
}
float3 sutekhHsv(float h, float s, float v) {
  h = sutekhFract(h) * 6.0;
  const int i = min(5, int(h));
  const float f = h - float(i);
  const float p = v * (1.0 - s), q = v * (1.0 - s * f), t = v * (1.0 - s * (1.0 - f));
  if (i == 0) return float3(v, t, p);
  if (i == 1) return float3(q, v, p);
  if (i == 2) return float3(p, v, t);
  if (i == 3) return float3(p, q, v);
  if (i == 4) return float3(t, p, v);
  return float3(v, p, q);
}
// A hue turn (sutekh::HueTurn), its matrix at tab[at..at+8].
float3 sutekhTurn(uint at, float3 c) {
  return float3(tabAt(at) * c.r + tabAt(at + 1) * c.g + tabAt(at + 2) * c.b,
                tabAt(at + 3) * c.r + tabAt(at + 4) * c.g + tabAt(at + 5) * c.b,
                tabAt(at + 6) * c.r + tabAt(at + 7) * c.g + tabAt(at + 8) * c.b);
}
// atan2 with the C library's answer at the origin (0), which a card need not give.
float sutekhAtan2(float y, float x) { return (x == 0.0 && y == 0.0) ? 0.0 : atan2(y, x); }
float sutekhFold(float a, float n) {
  const float seg = SUTEKH_TAU / n;
  a = a - seg * floor(a / seg);
  return a > seg * 0.5 ? seg - a : a;
}

// signalAt up to its sprite stage: (u, v) come back deflected, where the
// sprites read them.
float sutekhChain(inout float u, inout float v) {
  if (ST_SPIN != 0.0) {
    const float x = u * ST_SPINCOS - v * ST_SPINSIN, y = u * ST_SPINSIN + v * ST_SPINCOS;
    u = x; v = y;
  }
  const float kal = SR_kaleido;
  if (kal >= 1.0) {
    const float lo = floor(kal), w = kal - lo;
    const float rad = sqrt(u * u + v * v), a0 = sutekhAtan2(v, u);
    float a;
    if (w > 1e-4) {
      const float a1 = sutekhFold(a0, lo), a2 = sutekhFold(a0, lo + 1.0);
      a = a1 + (a2 - a1) * w;
    } else {
      a = sutekhFold(a0, lo);
    }
    u = rad * cos(a);
    v = rad * sin(a);
  } else if (kal > 0.0) {
    const float edge = ST_REACH * (1.0 - kal);
    if (v < -edge) v = -2.0 * edge - v;
  }
  if (SR_mirrorX > 0.0) {
    const float edge = ST_REACH * (1.0 - min(1.0, SR_mirrorX));
    if (u < -edge) u = -2.0 * edge - u;
  }
  if (SR_mirrorY > 0.0) {
    const float edge = ST_REACH * (1.0 - min(1.0, SR_mirrorY));
    if (v < -edge) v = -2.0 * edge - v;
  }
  if (ST_BETWEEN > 0.0) {
    const float k = ST_BETWEEN;
    const float du = u - ST_FLOWCU, dv = v - ST_FLOWCV;
    const float ang = ST_FLOWTURN * k * 1.1 * exp(-(du * du + dv * dv) * 0.5);
    const float ca = cos(ang), sa = sin(ang);
    u = ST_FLOWCU + du * ca - dv * sa;
    v = ST_FLOWCV + du * sa + dv * ca;
    for (int twice = 0; twice < 2; ++twice) {   // not "pass": a keyword to fxc
      for (uint wv = 0; wv < 4; ++wv) {
        const uint at = ST_FLOW + wv * 6;
        const float w0 = tabAt(at), w1 = tabAt(at + 1);
        const float along = u * w0 + v * w1;
        const float push = k * tabAt(at + 5) * sin(along * tabAt(at + 2) + tabAt(at + 3) + float(twice) * 1.7);
        u += -w1 * push;
        v += w0 * push;
      }
    }
  }
  u += SR_wobble * sin(v * SR_wobbleFreq * 3.14159 + ST_WOB);
  if (SR_twist != 0.0) u *= cos(SR_twist * (v * 2.0 + 0.8 * ST_SWAY));
  v += SR_bend * (u * u - 0.3);
  u *= ST_ZOOM;
  v *= ST_ZOOM;
  const float rad = sqrt(u * u + v * v);
  const float b = sutekhWave(SR_fB * (SR_hB * u + SR_vB * v + SR_rB * rad) + ST_PHB, SR_shapeB);
  const float a = sutekhWave(SR_fA * (SR_hA * u + SR_vA * v + SR_rA * rad) + ST_PHA + SR_fm * (b - 0.5), SR_shapeA);
  const float total = SR_sum + SR_diff + SR_mul + SR_logic;
  float s;
  if (total < 1e-4) {
    s = a;
  } else {
    float acc = SR_sum * (a + b) * 0.5 + SR_diff * abs(a - b) * 1.6 + SR_mul * a * b * 1.8;
    if (SR_logic > 0.0) {
      const int qa = int(a * 15.99), qb = int(b * 15.99);
      acc += SR_logic * float(qa ^ qb) / 15.0;
    }
    s = acc / total;
  }
  if (SR_figure > 0.0) {
    const float fu = u - SR_orbit * ST_ORBITU, fv = v - SR_orbit * 0.6 * ST_ORBITV;
    const float frad = sqrt(fu * fu + fv * fv);
    // A disc turning into a triangle from 0 to 3 sides, n sides into n + 1
    // between whole numbers (sutekh::signalAt).
    const float size = SR_figureSize * ST_FIGUREGROW;
    const float sides = max(0.0, SR_figureSides);
    const float ang0 = sutekhAtan2(fv, fu) + 1.5708;
    float d;
    if (sides >= 3.0) {
      const float lo = floor(sides), t = sides - lo;
      const float a = sutekhPolygon(frad, ang0, lo, size);
      d = t > 0.0 ? a + (sutekhPolygon(frad, ang0, lo + 1.0, size) - a) * t : a;
    } else {
      const float disc = frad - size;
      d = sides > 0.0 ? disc + (sutekhPolygon(frad, ang0, 3.0, size) - disc) * (sides / 3.0) : disc;
    }
    const float core = clamp(0.5 - d * 25.0, 0.0, 1.0);
    const float halo = exp(-abs(d) * 9.0) * 0.55;
    const float f = clamp(core * (0.55 + 0.45 * s) + halo, 0.0, 1.0);
    s = s + (f - s) * SR_figure;
  }
  if (SR_key > 0.0) {
    const float soft = max(0.005, SR_keySoft);
    const float k = clamp((s - (SR_keyLevel - soft)) / (2.0 * soft), 0.0, 1.0);
    const float kk = k * k * (3.0 - 2.0 * k);
    s = s + (kk - s) * SR_key;
  }
  return s;
}

// signalAt, sprites and all.
float sutekhSignal(float u, float v, out float hueOff) {
  hueOff = 0.0;
  float s = sutekhChain(u, v);
  [branch] if (SR_sprites > 0.0) {
    const float cell = 2.0 / max(2.0, SR_spriteGrid);
    const float gx = (u + ST_ASP) / cell, gy = (v + 1.0) / cell;
    const float cx = floor(gx), cy = floor(gy);
    const int px = clamp(int((gx - cx) * 10.0) - 1, -1, 8);
    const int py = clamp(int((gy - cy) * 10.0) - 1, -1, 8);
    const uint hc = sutekhHash(asuint(int(cx) * 7919 + int(cy) * 104729 + 13));
    const uint bits = sutekhHash(hc) & 0x7ffffffeu;
    const uint frameBits = (int(ST_SPRITEFRAME) & 1) != 0 ? bits ^ (sutekhHash(hc + 7) & 0x00ff0ff0u) : bits;
    float val = 0.0;
    if (px >= 0 && px < 8 && py >= 0 && py < 8) {
      const int col = px < 4 ? px : 7 - px;
      if (((frameBits >> uint(py * 4 + col)) & 1u) != 0) {
        float cu = (cx + 0.5) * cell - ST_ASP, cv = (cy + 0.5) * cell - 1.0;
        const float under = clamp(sutekhChain(cu, cv), 0.0, 1.0);
        val = under > 0.42 ? 0.55 + 0.45 * under : 0.0;
      }
    }
    const float due = float(sutekhHash(hc + 3) & 0xffffu) / 65535.0 * 0.9;
    const float here = clamp((ST_SPRITEGROW - due) * 10.0, 0.0, 1.0) * ST_SPRITEFULL;
    hueOff = float(hc % 7u) / 7.0 * here;
    s = s + (val - s) * here;
  }
  return clamp(s, 0.0, 1.0);
}

float sutekhPacked(int base, int i) { return lumiaA[base + (i >> 2)][i & 3]; }

// The buffers when they are new or the picture starts afresh: no feedback.
[numthreads(8, 8, 1)]
void sutekhClearMain(uint3 id : SV_DispatchThreadID) {
  if (id.x >= srcW || id.y >= srcH) return;
  const int n = int(srcW * srcH), i = int(id.y * srcW + id.x);
  lumiaA[i] = float4(0.0, 0.0, 0.0, 0.0);
  lumiaA[n + i] = float4(0.0, 0.0, 0.0, 0.0);
}

// The scan lines' signals: four of (row k, column x) to an element.
// i0 the threads across the dispatch.
[numthreads(8, 8, 1)]
void sutekhLinesMain(uint3 id : SV_DispatchThreadID) {
  const int IW = int(srcW), IH = int(srcH), n = IW * IH;
  const int e = int(id.y) * i0 + int(id.x);
  const int count = ST_LINEROWS * IW;
  if (e * 4 >= count) return;
  float4 out4 = float4(0.0, 0.0, 0.0, 0.0);
  // A real loop, not four copies of the signal (fxc unrolls a fixed count,
  // and compiles the copies one by one); so no out4[c] =, which fxc can only
  // write with the loop unrolled.
  [loop] for (int c = 0; c < 4; ++c) {
    const int i = e * 4 + c;
    if (i >= count) break;
    const int k = i / IW, x = i - k * IW;
    const float yk = 1.0 - (float(k - 1) + 0.5) * ST_LINEDY;
    float ho;
    out4 += float4(c == 0, c == 1, c == 2, c == 3) * sutekhSignal((float(x) + 0.5) * 2.0 / float(IH) - ST_ASP, yk, ho);
  }
  lumiaA[3 * n + e] = out4;
}

// The frame: render's main loop. i0 the feedback picture read, i1 the one
// written (offsets into lumiaA), i2 the frame store's slot written.
[numthreads(8, 8, 1)]
void sutekhMainMain(uint3 id : SV_DispatchThreadID) {
  const int IW = int(srcW), IH = int(srcH), n = IW * IH;
  if (int(id.x) >= IW || int(id.y) >= IH) return;
  const int x = int(id.x), y = int(id.y), at = y * IW + x;
  const float v = 1.0 - (float(y) + 0.5) * 2.0 / float(IH);
  const float u = (float(x) + 0.5) * 2.0 / float(IH) - ST_ASP;
  float hueOff;
  const float s = sutekhSignal(u, v, hueOff);
  float sv = s * SR_fill;
  if (SR_lines > 0.001) {
    const float lineDy = ST_LINEDY;
    const int rows = ST_LINEROWS;
    const int k0 = int(floor((1.0 - v) / lineDy));
    float best = 0.0;
    for (int k = -1; k <= 2; ++k) {
      const int kk = clamp(k0 + k + 1, 0, rows - 1);
      const float yk = 1.0 - (float(kk - 1) + 0.5) * lineDy;
      const float sk = sutekhPacked(3 * n, kk * IW + x);
      const float lifted = yk + SR_lineLift * (sk - 0.3) * 2.0;
      const float d = (v - lifted) / ST_LINEHALF;
      best = max(best, (0.35 + 0.65 * sk) * exp(-d * d));
    }
    sv = sv + (best - sv) * SR_lines;
  }
  const float L = max(2.0, SR_levels);
  const float xs = sv * L;
  const float xi = floor(xs), xf = xs - xi;
  const float ramp = clamp((xf - 0.75) / 0.25, 0.0, 1.0);
  const float q = clamp((xi + ramp * ramp * (3.0 - 2.0 * ramp) + 0.5) / L, 0.0, 1.0);
  const float sq = sv + (q - sv) * SR_quant;
  const float base = clamp(sq, 0.0, 1.0);
  const float value = (SR_contrast == 1.0 ? base : pow(base, SR_contrast)) * SR_gain;
  float3 c = sutekhHsv(SR_hue + ST_COLOURTURN + SR_hueSpread * sq + ST_CYC + hueOff, clamp(SR_sat, 0.0, 1.0), value);
  if (SR_mono > 0.0) c += (float3(SR_tintR, SR_tintG, SR_tintB) * value - c) * SR_mono;
  if (SR_beam > 0.001 && ST_BEAMON > 0.5) {
    const float bv = min(1.5, sutekhPacked(2 * n, at)) * SR_beam;
    if (bv > 0.0) c += ST_BEAMRGB * bv;
  }
  // The frame store keeps this frame before feedback and the echoes.
  const uint3 dry = uint3(clamp(c, 0.0, 1.0) * 255.0 + 0.5);
  lumiaAccum[i2 * n + at] = dry.r | (dry.g << 8) | (dry.b << 16);
  if (ST_FBAMOUNT > 0.001) {
    const float px = u * ST_FZC - v * ST_FZS, py = u * ST_FZS + v * ST_FZC;
    const float fx = (px + ST_ASP) * float(IH) * 0.5 - 0.5;
    const float fy = (1.0 - py) * float(IH) * 0.5 - 0.5;
    const int ix = int(floor(fx)), iy = int(floor(fy));
    const float wx = fx - float(ix), wy = fy - float(iy);
    const int x0 = clamp(ix, 0, IW - 1), x1 = clamp(ix + 1, 0, IW - 1);
    const int y0 = clamp(iy, 0, IH - 1), y1 = clamp(iy + 1, 0, IH - 1);
    float3 pc = lumiaA[i0 + y0 * IW + x0].rgb * ((1.0 - wx) * (1.0 - wy)) +
                lumiaA[i0 + y0 * IW + x1].rgb * (wx * (1.0 - wy)) +
                lumiaA[i0 + y1 * IW + x0].rgb * ((1.0 - wx) * wy) +
                lumiaA[i0 + y1 * IW + x1].rgb * (wx * wy);
    pc = sutekhTurn(ST_FBTURN, pc) * ST_FBAMOUNT;
    c = c + pc - c * pc;
  }
  if (SR_echo > 0.001) {
    float fall = 0.62 * SR_echo;
    for (uint k = 0; k < 3; ++k) {
      const float slot = tabAt(ST_ECHOSLOT + k);
      if (slot < 0.0) break;
      const uint e = lumiaAccum[int(slot) * n + at];
      const uint e2 = lumiaAccum[int(tabAt(ST_ECHONEXT + k)) * n + at];
      const float3 c1 = float3(float(e & 255u), float((e >> 8) & 255u), float((e >> 16) & 255u));
      const float3 c2 = float3(float(e2 & 255u), float((e2 >> 8) & 255u), float((e2 >> 16) & 255u));
      float3 ec = (c1 + (c2 - c1) * tabAt(ST_ECHOMIX + k)) / 255.0 * fall;
      ec = max(sutekhTurn(ST_ECHOTURN + k * 9, ec), 0.0);
      c = c + ec - c * ec;
      fall *= 0.6;
    }
  }
  lumiaA[i1 + at] = float4(clamp(c, 0.0, 1.0), 0.0);
}

// The glow's bright parts: i0 the picture (in lumiaA), into lumiaB [0, n).
[numthreads(8, 8, 1)]
void sutekhBrightMain(uint3 id : SV_DispatchThreadID) {
  if (id.x >= srcW || id.y >= srcH) return;
  const int at = int(id.y * srcW + id.x);
  lumiaB[at] = float4(max(lumiaA[i0 + at].rgb - 0.25, 0.0) * 1.4, 0.0);
}

// A box blur along rows (i0 0) or columns (1), radius i1, from lumiaB at i2
// to lumiaB at i3: the same average as the CPU's running sum.
[numthreads(8, 8, 1)]
void sutekhBlurMain(uint3 id : SV_DispatchThreadID) {
  const int W = int(srcW), H = int(srcH);
  if (int(id.x) >= W || int(id.y) >= H) return;
  const int x = int(id.x), y = int(id.y);
  float3 acc = float3(0.0, 0.0, 0.0);
  for (int k = -i1; k <= i1; ++k) {
    const int xx = i0 == 0 ? clamp(x + k, 0, W - 1) : x;
    const int yy = i0 == 0 ? y : clamp(y + k, 0, H - 1);
    acc += lumiaB[i2 + yy * W + xx].rgb;
  }
  lumiaB[i3 + y * W + x] = float4(acc / float(2 * i1 + 1), 0.0);
}

// The glow screened back over: the picture (lumiaA at i0) and its blurred
// bright parts (lumiaB [0, n)) into lumiaB [2n, 3n).
[numthreads(8, 8, 1)]
void sutekhGlowMain(uint3 id : SV_DispatchThreadID) {
  if (id.x >= srcW || id.y >= srcH) return;
  const int n = int(srcW * srcH), at = int(id.y * srcW + id.x);
  const float3 c = lumiaA[i0 + at].rgb;
  const float3 g = min(lumiaB[at].rgb * SR_glow * 1.6, 1.0);
  lumiaB[2 * n + at] = float4(c + g - c * g, 0.0);
}

float3 sutekhYiq(float3 c) {
  return float3(0.299 * c.r + 0.587 * c.g + 0.114 * c.b, 0.596 * c.r - 0.274 * c.g - 0.322 * c.b,
                0.211 * c.r - 0.523 * c.g + 0.312 * c.b);
}
float4 sutekhFrom(int buf, int at) { return buf == 0 ? lumiaA[at] : lumiaB[at]; }

// The composite stage: the picture (buffer i0, offset i1) into lumiaB [3n, 4n).
[numthreads(8, 8, 1)]
void sutekhCompositeMain(uint3 id : SV_DispatchThreadID) {
  const int W = int(srcW), H = int(srcH), n = W * H;
  if (int(id.x) >= W || int(id.y) >= H) return;
  const int x = int(id.x), y = int(id.y);
  const float cmp = SR_composite;
  const int smear = 1 + int(cmp * 3.0);
  float I = 0.0, Q = 0.0, cnt = 0.0;
  for (int k = -smear; k <= smear; ++k) {
    const int xx = clamp(x + k - smear / 2, 0, W - 1);
    const float3 iq = sutekhYiq(sutekhFrom(i0, i1 + y * W + xx).rgb);
    I += iq.y; Q += iq.z; cnt += 1.0;
  }
  I /= cnt; Q /= cnt;
  float Y = sutekhYiq(sutekhFrom(i0, i1 + y * W + x).rgb).x;
  Y += cmp * 0.18 * (abs(I) + abs(Q)) * sin(1.5708 * float(x + y) + ST_CRAWL);
  lumiaB[3 * n + y * W + x] = float4(clamp(float3(Y + 0.956 * I + 0.621 * Q, Y - 0.272 * I - 0.647 * Q,
                                                  Y - 1.106 * I + 1.703 * Q), 0.0, 1.0), 0.0);
}

// Up to the output (width x height): render's last stage, from the finished
// raster (buffer i0, offset i1). Params.frame is the snow's seed.
// Same rational block centre as the CPU. All supported raster extents
// (up to 7680) and block sizes fit the unsigned 32-bit products.
int sutekhBlockCoordinate(uint coordinate, uint outSize, uint inSize, uint blockSize) {
  const uint block = ((2u * coordinate + 1u) * inSize) / (2u * outSize * blockSize);
  return int(min(inSize - 1u, block * blockSize + blockSize / 2u));
}
[numthreads(8, 8, 1)]
void sutekhDrawMain(uint3 id : SV_DispatchThreadID) {
  if (id.x >= width || id.y >= height) return;
  const int IW = int(srcW), IH = int(srcH);
  const int x = int(id.x), y = int(id.y);
  const float sxK = float(IW) / float(width), syK = float(IH) / float(height);
  const float scanPeriod = max(2.0, float(height) / float(min(IH, 288)));
  const float sy = (float(y) + 0.5) * syK - 0.5;
  const float sx = (float(x) + 0.5) * sxK - 0.5;
  const int iy = clamp(int(floor(sy)), 0, IH - 1), iy1 = min(IH - 1, iy + 1);
  const int ix = clamp(int(floor(sx)), 0, IW - 1), ix1 = min(IW - 1, ix + 1);
  const float wy = clamp(sy - floor(sy), 0.0, 1.0), wx = clamp(sx - floor(sx), 0.0, 1.0);
  const float3 c00 = sutekhFrom(i0, i1 + iy * IW + ix).rgb, c01 = sutekhFrom(i0, i1 + iy * IW + ix1).rgb;
  const float3 c10 = sutekhFrom(i0, i1 + iy1 * IW + ix).rgb, c11 = sutekhFrom(i0, i1 + iy1 * IW + ix1).rgb;
  const float3 top = c00 + (c01 - c00) * wx, bot = c10 + (c11 - c10) * wx;
  float3 px = top + (bot - top) * wy;
  const float blockMix = ST_BLOCKMIX;
  if (blockMix > 0.0) {
    const uint b0 = uint(ST_B0), b1 = uint(ST_B1);
    const int qx0 = sutekhBlockCoordinate(id.x, width, srcW, b0);
    const int qx1 = sutekhBlockCoordinate(id.x, width, srcW, b1);
    const int qy0 = sutekhBlockCoordinate(id.y, height, srcH, b0);
    const int qy1 = sutekhBlockCoordinate(id.y, height, srcH, b1);
    const float3 a = sutekhFrom(i0, i1 + qy0 * IW + qx0).rgb, b = sutekhFrom(i0, i1 + qy1 * IW + qx1).rgb;
    px += (a + (b - a) * ST_BW - px) * blockMix;
  }
  const float scanK = 1.0 - SR_scan * 0.55 * (0.5 - 0.5 * cos(SUTEKH_TAU * (float(y) + 0.5) / scanPeriod));
  float nz = 0.0;
  if (ST_NOISE > 0.0) {
    nz = (float(sutekhHash((uint(y) * 8191u + uint(x)) ^ frame) & 0xffffu) / 65535.0 - 0.5) * ST_NOISE;
  }
  const float3 vv = (px * scanK + nz) * ST_BRIGHT;
  put(id.xy, float4(floor(clamp(vv, 0.0, 1.0) * 255.0 + 0.5), 255.0));
}
// ---------------------------------------------------------------------------
// NEON DRIFT (engine/neon_drift.hpp, the reference: its thingRaw, thingIn,
// thingDistance, thingSurface and shadeRay, step for step). The CPU moves the
// camera on and works out the frame's numbers (neondrift::packForCard): tab
// 0-11 the eye and its three axes, 12 the lens, 13 the shape, 14 the view
// (0 flat, 1 360), 15-23 the frame's controls, 24 the march's steps.
// Params.frame is the cue's dice. One pass: every pixel is a ray.
// ---------------------------------------------------------------------------
#define ND_KINDS 18
#define ND_LOGO_N 128
#define ND_MODEL_N 48
#define ND_MODEL_HALF 1.2
#define ND_RIBBONS 7
#define ND_PERIOD 3600.0
#define ND_WAVE (6.2831853 / ND_PERIOD)
#define ND_CLEAR 1.2
#define ND_HALF_T 0.16
static const float ND_CELL[2] = {6.0, 2.0};
static const int ND_PERIOD_CELLS[2] = {600, 1800};
static const float ND_REACH[ND_KINDS] = {0.0, 1.80, 1.58, 1.52, 1.78, 1.27, 1.05, 1.45, 0.45,
                                         1.20, 1.31, 1.78, 1.27, 1.22, 1.00, 0.0, 0.0, 0.0};
static const float ND_RIBBON_BASE[ND_RIBBONS] = {2.3, 4.0, 5.7, 7.4, 9.6, 12.3, 15.0};
static const int ND_NEONS[8] = {0, 0, 1, 1, 3, 3, 5, 2};
static const int ND_PAINTS[8] = {3, 3, 5, 5, 4, 4, 6, 1};
// The stripes' colours, four or five to a set (ndStripes reads n of them).
static const int ND_STRIPES[12 * 5] = {
    3, 4, 5, 4, 0,    5, 4, 3, 0, 0,    1, 6, 0, 6, 0,    3, 5, 3, 4, 0,   // ribbons 0-3
    5, 3, 4, 3, 0,    3, 4, 0, 4, 0,    6, 1, 3, 4, 0,                     // ribbons 4-6
    3, 4, 5, 0, 1,    6, 0, 1, 2, 0,    5, 3, 4, 3, 0,                     // disc, ball, arrow
    3, 5, 4, 1, 0,    4, 3, 5, 3, 6};                                      // pill, drum

struct NdFrame {
  float density, sizeK, wind, glowK, hueTurn, brightK, ribbonCount, turn, flow;
  uint seed;
  int pictureOn, models;   // where the picture shows (-1: none), models loaded
  float picHx, picHy, logoHx, logoHy;
};
// The frame's numbers past the first 25, and the operator's own (the colour
// set, the kinds' running totals, the picture, the logo and the models): the
// tab and two buffers, read here so the .metal copy can reach them through F.
float ndTab(NdFrame F, uint i) { return tabAt(i); }
uint ndWord(NdFrame F, uint i) { return lumiaAccum[i]; }
float ndFloat(NdFrame F, uint i) { return lumiaA[i >> 2][i & 3]; }
struct NdThing {
  int kind;
  float3 centre, ax, ay, az;
  float s;
  float3 dim;
  int c0, c1, c2;
  float phase;
  int model;
};
struct NdHit { float d; float glow; };
struct NdRibbon { float d; int which; float across; };

uint ndHash(uint x) {
  x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; x ^= x >> 16;
  return x;
}
uint ndCellHash(int ix, int iy, int iz, uint seed) {
  uint h = ndHash(uint(ix) * 0x8da6b343u ^ seed);
  h = ndHash(h ^ uint(iy) * 0xd8163841u);
  return ndHash(h ^ uint(iz) * 0xcb1ab31fu);
}
float ndDie(uint h, uint k) { return float(ndHash(h + k * 0x9e3779b9u) & 0xFFFFFFu) / 16777215.0; }
float ndFract(float x) { return x - floor(x); }
float ndSmooth(float a, float b, float x) { const float t = clamp((x - a) / (b - a), 0.0, 1.0); return t * t * (3.0 - 2.0 * t); }

float3 ndHsv(float h, float s, float v) {
  h = ndFract(h) * 6.0;
  const int i = int(h);
  const float f = h - float(i), p = v * (1.0 - s), q = v * (1.0 - s * f), t = v * (1.0 - s * (1.0 - f));
  const int k = i % 6;
  if (k == 0) return float3(v, t, p);
  if (k == 1) return float3(q, v, p);
  if (k == 2) return float3(p, v, t);
  if (k == 3) return float3(p, q, v);
  if (k == 4) return float3(t, p, v);
  return float3(v, p, q);
}
float3 ndColour(NdFrame F, int i) {
  const uint k = uint(((i % 7) + 7) % 7);
  return float3(ndTab(F, 25u + k * 3u), ndTab(F, 26u + k * 3u), ndTab(F, 27u + k * 3u));
}
float ndReach(NdFrame F, int kind) { return kind >= 15 ? ndTab(F, uint(90 + kind - 15)) : ND_REACH[kind]; }

// The operator's own, read as neon_drift.hpp reads them.
float3 ndUnpack(uint c) { return float3(float(c & 255u), float((c >> 8) & 255u), float((c >> 16) & 255u)) / 255.0; }
float3 ndPicture(NdFrame F, float u, float v) {
  const int w = int(ndTab(F, 82u)), h = int(ndTab(F, 83u));
  const float x = clamp(u * float(w) - 0.5, 0.0, float(w - 1));
  const float y = clamp(v * float(h) - 0.5, 0.0, float(h - 1));
  const int x0 = int(x), y0 = int(y);
  const int x1 = min(w - 1, x0 + 1), y1 = min(h - 1, y0 + 1);
  const float fx = x - float(x0), fy = y - float(y0);
  const float3 a = lerp(ndUnpack(ndWord(F, uint(y0 * w + x0))), ndUnpack(ndWord(F, uint(y0 * w + x1))), fx);
  const float3 b = lerp(ndUnpack(ndWord(F, uint(y1 * w + x0))), ndUnpack(ndWord(F, uint(y1 * w + x1))), fx);
  return lerp(a, b, fy);
}
void ndLogoCell(float x, float y, out int x0, out int y0, out float fx, out float fy) {
  const float n = float(ND_LOGO_N);
  const float gx = clamp((x * 0.5 + 0.5) * n - 0.5, 0.0, n - 1.001);
  const float gy = clamp((0.5 - y * 0.5) * n - 0.5, 0.0, n - 1.001);
  x0 = int(gx);
  y0 = int(gy);
  fx = gx - float(x0);
  fy = gy - float(y0);
}
float ndLogoField(NdFrame F, float x, float y) {
  int x0, y0; float fx, fy;
  ndLogoCell(x, y, x0, y0, fx, fy);
  const uint i = uint(y0 * ND_LOGO_N + x0);
  const float a = lerp(ndFloat(F, i), ndFloat(F, i + 1u), fx), b = lerp(ndFloat(F, i + uint(ND_LOGO_N)), ndFloat(F, i + uint(ND_LOGO_N) + 1u), fx);
  const float ox = max(0.0, abs(x) - 1.0), oy = max(0.0, abs(y) - 1.0);
  return lerp(a, b, fy) + sqrt(ox * ox + oy * oy);
}
float3 ndLogoColour(NdFrame F, float x, float y) {
  int x0, y0; float fx, fy;
  ndLogoCell(x, y, x0, y0, fx, fy);
  const uint i = uint(ndTab(F, 94u)) + uint(y0 * ND_LOGO_N + x0);
  const float3 a = lerp(ndUnpack(ndWord(F, i)), ndUnpack(ndWord(F, i + 1u)), fx);
  const float3 b = lerp(ndUnpack(ndWord(F, i + uint(ND_LOGO_N))), ndUnpack(ndWord(F, i + uint(ND_LOGO_N) + 1u)), fx);
  return lerp(a, b, fy);
}
float ndModelField(NdFrame F, int m, float3 q) {
  const float n = float(ND_MODEL_N);
  const float gx = clamp((q.x * 0.5 + 0.5) * n - 0.5, 0.0, n - 1.001);
  const float gy = clamp((q.y * 0.5 + 0.5) * n - 0.5, 0.0, n - 1.001);
  const float gz = clamp((q.z * 0.5 + 0.5) * n - 0.5, 0.0, n - 1.001);
  const int x0 = int(gx), y0 = int(gy), z0 = int(gz);
  const float fx = gx - float(x0), fy = gy - float(y0), fz = gz - float(z0);
  const uint N = uint(ND_MODEL_N);
  const uint base = uint(ND_LOGO_N * ND_LOGO_N) + uint(m) * N * N * N;
  const uint i = base + (uint(z0) * N + uint(y0)) * N + uint(x0);
  const uint dy = N, dz = N * N;
  const float c00 = lerp(ndFloat(F, i), ndFloat(F, i + 1u), fx), c10 = lerp(ndFloat(F, i + dy), ndFloat(F, i + dy + 1u), fx);
  const float c01 = lerp(ndFloat(F, i + dz), ndFloat(F, i + dz + 1u), fx), c11 = lerp(ndFloat(F, i + dz + dy), ndFloat(F, i + dz + dy + 1u), fx);
  const float inside = lerp(lerp(c00, c10, fy), lerp(c01, c11, fy), fz);
  const float3 o = max(abs(q) - float3(1.0, 1.0, 1.0), 0.0);
  return inside + length(o);
}

void ndPath(float z, float wind, out float x, out float y) {
  const float a = 1.2 + 6.0 * wind;
  x = a * (0.62 * sin(z * (26.0 * ND_WAVE)) + 0.38 * sin(z * (63.0 * ND_WAVE) + 1.3));
  y = a * (0.50 * cos(z * (21.0 * ND_WAVE) + 0.4) + 0.30 * sin(z * (53.0 * ND_WAVE) + 2.1));
}

float ndRibbonRadius(int i, float z) { return ND_RIBBON_BASE[i] + 0.7 * sin(z * (29.0 * ND_WAVE)); }
float ndRibbonHalfWidth(int i) { return i < 4 ? 1.0 : 2.1; }

NdRibbon ndRibbonDistance(float3 p, float count, float wind) {
  NdRibbon best;
  best.d = 1e9; best.which = -1; best.across = 0.0;
  const int n = min(ND_RIBBONS, int(ceil(count - 0.001)));
  if (n <= 0) return best;
  float px, py;
  ndPath(p.z, wind, px, py);
  const float dx = p.x - px, dy = p.y - py;
  [loop] for (int i = 0; i < n; ++i) {
    const float fi = float(i);
    const float grow = clamp(count - fi, 0.0, 1.0);
    const float radius = ndRibbonRadius(i, p.z);
    const float w = (11.0 + 6.0 * fi) * ND_WAVE * ((i % 2) != 0 ? -1.0 : 1.0);
    const float ang = p.z * w + fi * 2.399;
    const float cx = radius * cos(ang), cy = radius * sin(ang);
    const float vx = dx - cx, vy = dy - cy;
    const float tw = ang + 1.5707963 + 0.5 * sin(p.z * (40.0 * ND_WAVE) + fi);
    const float ux = cos(tw), uy = sin(tw);
    const float a = vx * ux + vy * uy, b = -vx * uy + vy * ux;
    const float halfW = ndRibbonHalfWidth(i) * grow;
    const float qa = abs(a) - halfW, qb = abs(b) - ND_HALF_T * min(1.0, grow * 3.0);
    const float d2 = sqrt(max(qa, 0.0) * max(qa, 0.0) + max(qb, 0.0) * max(qb, 0.0)) + min(max(qa, qb), 0.0);
    const float slope = radius * abs(w) + 0.15;
    const float d = (d2 - 0.06) / sqrt(1.0 + slope * slope) * 0.85;
    if (d < best.d) { best.d = d; best.which = i; best.across = halfW > 0.0 ? a / halfW : 0.0; }
  }
  return best;
}

void ndRotAxes(float a, float b, float c, out float3 ax, out float3 ay, out float3 az) {
  const float ca = cos(a), sa = sin(a), cb = cos(b), sb = sin(b), cc = cos(c), sc = sin(c);
  ax = float3(ca * cc + sa * sb * sc, cb * sc, -sa * cc + ca * sb * sc);
  ay = float3(-ca * sc + sa * sb * cc, cb * cc, sa * sc + ca * sb * cc);
  az = float3(sa * cb, -sb, ca * cb);
}

NdThing ndEmpty() {
  NdThing t;
  t.kind = 0; t.centre = float3(0.0, 0.0, 0.0);
  t.ax = float3(1.0, 0.0, 0.0); t.ay = float3(0.0, 1.0, 0.0); t.az = float3(0.0, 0.0, 1.0);
  t.s = 1.0; t.dim = float3(1.0, 1.0, 1.0); t.c0 = 0; t.c1 = 1; t.c2 = 2; t.phase = 0.0; t.model = 0;
  return t;
}

NdThing ndThingRaw(int ix, int iy, int iz, int layer, NdFrame F) {
  NdThing t = ndEmpty();
  const float kCell = ND_CELL[layer];
  const int pc = ND_PERIOD_CELLS[layer];
  const int wz = ((iz % pc) + pc) % pc;
  const uint h = ndCellHash(ix, iy, wz, F.seed + uint(layer) * 0x2545f491u);
  if (ndDie(h, 0) > F.density * (layer == 0 ? 1.0 : 0.55)) return t;
  const float pick = ndDie(h, 1);
  int kind = 0;
  [loop] for (int k = 1; k < ND_KINDS; ++k) {
    const float c = ndTab(F, uint(46 + layer * ND_KINDS + k)), before = ndTab(F, uint(46 + layer * ND_KINDS + k - 1));
    if (pick <= c && c > before) { kind = k; break; }
  }
  if (kind == 0) return t;
  const float reach = ndReach(F, kind);
  const float half = kCell * 0.5;
  float s = kCell * (layer == 0 ? 0.13 + 0.15 * ndDie(h, 2) : 0.12 + 0.12 * ndDie(h, 2)) * F.sizeK *
            (kind == 4 ? 1.15 : 1.0);
  s = min(s, half * 0.98 / reach);
  const float room = max(0.0, half - s * reach);
  const float3 c = float3((float(ix) + 0.5) * kCell + (ndDie(h, 3) - 0.5) * 2.0 * room,
                          (float(iy) + 0.5) * kCell + (ndDie(h, 4) - 0.5) * 2.0 * room,
                          (float(iz) + 0.5) * kCell + (ndDie(h, 5) - 0.5) * 2.0 * room);
  float px, py;
  ndPath(c.z, F.wind, px, py);
  const float off = sqrt((c.x - px) * (c.x - px) + (c.y - py) * (c.y - py));
  if (off < ND_CLEAR + s * reach) return t;
  if (ndRibbonDistance(c, float(ND_RIBBONS), F.wind).d < s * reach + 0.15) return t;
  t.kind = kind;
  t.centre = c;
  t.s = s;
  if (kind == 1) t.dim = float3(0.45 + 0.55 * ndDie(h, 14), 0.45 + 0.55 * ndDie(h, 15), 0.45 + 0.55 * ndDie(h, 16)) * s;
  else t.dim = float3(s, s, s);
  const float rate = (floor(ndDie(h, 6) * 8.999) - 4.0) * 0.25;
  ndRotAxes(ndDie(h, 7) * 6.2832 + F.turn * rate, ndDie(h, 8) * 6.2832 + F.turn * 0.5 * rate,
            ndDie(h, 9) * 6.2832, t.ax, t.ay, t.az);
  t.c0 = ND_NEONS[int(ndDie(h, 10) * 7.999)];
  t.c1 = ND_PAINTS[int(ndDie(h, 11) * 7.999)];
  t.c2 = int(ndDie(h, 12) * 7.0);
  t.phase = ndDie(h, 13) * 6.2832;
  t.model = F.models > 0 ? min(F.models - 1, int(ndDie(h, 17) * float(F.models))) : 0;
  return t;
}

NdThing ndThingIn(int ix, int iy, int iz, int layer, NdFrame F) {
  NdThing t = ndThingRaw(ix, iy, iz, layer, F);
  if (layer == 1 && t.kind != 0) {
    const NdThing big = ndThingRaw(int(floor(t.centre.x / ND_CELL[0])), int(floor(t.centre.y / ND_CELL[0])),
                                   int(floor(t.centre.z / ND_CELL[0])), 0, F);
    if (big.kind != 0 && length(t.centre - big.centre) < t.s * ndReach(F, t.kind) + big.s * ndReach(F, big.kind) + 0.1) t.kind = 0;
  }
  return t;
}

float ndBox(float3 p, float3 b) {
  const float3 q = abs(p) - b;
  return length(max(q, 0.0)) + min(max(q.x, max(q.y, q.z)), 0.0);
}
float ndBoxEdges(float3 p, float3 b, float r) {
  p = abs(p) - b;
  const float3 q = abs(p + float3(r, r, r)) - float3(r, r, r);
  return min(min(length(max(float3(p.x, q.y, q.z), 0.0)) + min(max(p.x, max(q.y, q.z)), 0.0),
                 length(max(float3(q.x, p.y, q.z), 0.0)) + min(max(q.x, max(p.y, q.z)), 0.0)),
             length(max(float3(q.x, q.y, p.z), 0.0)) + min(max(q.x, max(q.y, p.z)), 0.0));
}
float ndTriangle(float px, float py, float r) {
  const float k = 1.7320508;
  px = abs(px) - r;
  py = py + r / k;
  if (px + k * py > 0.0) { const float nx = (px - k * py) * 0.5, ny = (-k * px - py) * 0.5; px = nx; py = ny; }
  px -= min(max(px, -2.0 * r), 0.0);
  const float l = sqrt(px * px + py * py);
  return py < 0.0 ? l : -l;
}
float ndArrow(float px, float py, float s) {
  const float qx = abs(px + s * 0.35) - s * 0.55, qy = abs(py) - s * 0.2;
  const float shaft = sqrt(max(qx, 0.0) * max(qx, 0.0) + max(qy, 0.0) * max(qy, 0.0)) + min(max(qx, qy), 0.0);
  const float head = ndTriangle(py, px - s * 0.2, s * 0.62);
  return min(shaft, head);
}
float ndStar(float px, float py, float r, float rf) {
  const float k1x = 0.809016994, k1y = -0.587785252, k2x = -k1x, k2y = k1y;
  px = abs(px);
  const float d1 = 2.0 * max(k1x * px + k1y * py, 0.0);
  px -= d1 * k1x; py -= d1 * k1y;
  const float d2 = 2.0 * max(k2x * px + k2y * py, 0.0);
  px -= d2 * k2x; py -= d2 * k2y;
  px = abs(px);
  py -= r;
  const float bax = rf * -k1y - 0.0, bay = rf * k1x - 1.0;
  const float h = min(max((px * bax + py * bay) / (bax * bax + bay * bay), 0.0), r);
  const float ex = px - bax * h, ey = py - bay * h;
  const float l = sqrt(ex * ex + ey * ey);
  return py * bax - px * bay < 0.0 ? -l : l;
}

float3 ndLocal(NdThing t, float3 p) {
  const float3 q = p - t.centre;
  return float3(dot(q, t.ax), dot(q, t.ay), dot(q, t.az));
}

NdHit ndHit(float d, float glow) { NdHit h; h.d = d; h.glow = glow; return h; }

NdHit ndThingDistance(NdThing t, float3 p, NdFrame F) {
  const float3 q = ndLocal(t, p);
  const float s = t.s;
  const int k = t.kind;
  if (k == 1) return ndHit(ndBox(q, t.dim) - s * 0.04, ndBoxEdges(q, t.dim, s * 0.06));
  if (k == 2) {
    const float d = max(ndBox(q, float3(s * 1.1, s * 1.1, s * 0.06)), -ndBox(q, float3(s * 0.86, s * 0.86, s)));
    return ndHit(d, d);
  }
  if (k == 3) {
    const float d2 = max(ndTriangle(q.x, q.y, s * 1.3), -ndTriangle(q.x, q.y, s * 1.0));
    const float d = max(d2, abs(q.z) - s * 0.07);
    return ndHit(d, d);
  }
  if (k == 4) { const float d = ndBox(q, float3(s, s, s)) - s * 0.03; return ndHit(d, d + s * 0.15); }
  if (k == 5) {
    const float dr = sqrt(q.x * q.x + q.y * q.y) - s * 1.25, dz = abs(q.z) - s * 0.10;
    const float d = min(max(dr, dz), 0.0) + sqrt(max(dr, 0.0) * max(dr, 0.0) + max(dz, 0.0) * max(dz, 0.0));
    return ndHit(d, d + s * 0.2);
  }
  if (k == 6) return ndHit(length(q) - s * 1.05, 1e9);
  if (k == 8) { const float d = length(q) - s * 0.45; return ndHit(d, d); }
  if (k == 7) return ndHit(max(ndArrow(q.x, q.y, s * 1.3), abs(q.z) - s * 0.18), 1e9);
  if (k == 9) {
    const float rx = sqrt(q.x * q.x + q.y * q.y) - s * 1.02;
    const float d = sqrt(rx * rx + q.z * q.z) - s * 0.18;
    return ndHit(d, d);
  }
  if (k == 10) { const float3 a = abs(q); return ndHit((a.x + a.y + a.z * 0.7 - s * 1.3) * 0.6, 1e9); }
  if (k == 11) {
    const float bars = ndBoxEdges(q, float3(s, s, s), s * 0.05);
    const float core = length(q) - s * 0.38;
    return ndHit(min(bars, core), min(bars + s * 0.25, core));
  }
  if (k == 12) {
    const float x = q.x - min(max(q.x, -s * 0.8), s * 0.8);
    return ndHit(sqrt(x * x + q.y * q.y + q.z * q.z) - s * 0.45, 1e9);
  }
  if (k == 13) {
    const float d = max(ndStar(q.x, q.y, s * 1.2, 0.45), abs(q.z) - s * 0.16);
    return ndHit(d, d + s * 0.12);
  }
  if (k == 14) {
    const float dr = sqrt(q.x * q.x + q.y * q.y) - s * 0.8, dz = abs(q.z) - s * 0.55;
    return ndHit(min(max(dr, dz), 0.0) + sqrt(max(dr, 0.0) * max(dr, 0.0) + max(dz, 0.0) * max(dz, 0.0)), 1e9);
  }
  if (k == 15) {
    const float3 b = float3(F.picHx * s, F.picHy * s, s * 0.05);
    return ndHit(ndBox(q, b) - s * 0.01, ndBoxEdges(q, b, s * 0.05));
  }
  if (k == 16) {
    const float kk = max(F.logoHx, F.logoHy) * s;
    const float dr = ndLogoField(F, q.x / kk, q.y / kk) * kk, dz = abs(q.z) - s * 0.16;
    const float d = min(max(dr, dz), 0.0) + sqrt(max(dr, 0.0) * max(dr, 0.0) + max(dz, 0.0) * max(dz, 0.0));
    return ndHit(d, max(dr, dz) + s * 0.08);
  }
  if (k == 17) {
    const float kk = s * ND_MODEL_HALF;
    return ndHit(ndModelField(F, t.model, q * (1.0 / kk)) * kk, 1e9);
  }
  return ndHit(1e9, 1e9);
}

// Bands of colour with a thin dark line between each: n colours of set `group`.
float3 ndStripes(float x, int group, int n, NdFrame F) {
  const float f = ndFract(x) * float(n);
  const int k = int(f);
  const float e = f - float(k);
  const float seam = ndSmooth(0.0, 0.06, e) * ndSmooth(1.0, 0.94, e);
  return ndColour(F, ND_STRIPES[group * 5 + min(k, n - 1)]) * (0.25 + 0.75 * seam);
}

void ndSurface(NdThing t, float3 q, float3 n, NdFrame F, out float3 albedo, out float3 emit) {
  const float s = t.s;
  const float3 neon = ndColour(F, t.c0);
  const float3 paint = ndColour(F, t.c1);
  albedo = float3(0.0, 0.0, 0.0);
  emit = float3(0.0, 0.0, 0.0);
  const int k = t.kind;
  if (k == 1) {
    const float lit = ndSmooth(s * 0.10, 0.0, ndBoxEdges(q, t.dim, s * 0.06));
    albedo = paint * 0.12 + float3(0.03, 0.03, 0.05);
    const float3 a = float3(abs(q.x) / t.dim.x, abs(q.y) / t.dim.y, abs(q.z) / t.dim.z);
    const float m = max(a.x, max(a.y, a.z));
    float u, v, su, sv;
    if (m == a.x) { u = a.y; v = a.z; su = q.z / t.dim.z * (q.x > 0.0 ? -1.0 : 1.0); sv = q.y / t.dim.y; }
    else if (m == a.y) { u = a.x; v = a.z; su = q.x / t.dim.x; sv = q.z / t.dim.z * (q.y > 0.0 ? -1.0 : 1.0); }
    else { u = a.x; v = a.y; su = q.x / t.dim.x * (q.z > 0.0 ? 1.0 : -1.0); sv = q.y / t.dim.y; }
    const float inner = abs(max(u, v) - 0.55) * s;
    emit = neon * (2.2 * lit + ndSmooth(s * 0.05, 0.0, inner) * 0.5);
    if (F.pictureOn >= 1 && max(u, v) < 0.55) emit = emit + ndPicture(F, su / 1.1 + 0.5, 0.5 - sv / 1.1) * (1.3 * (1.0 - lit));
  } else if (k == 2 || k == 3) {
    albedo = paint * 0.3;
    emit = neon * (1.6 + 0.6 * (1.0 - abs(n.z)));
  } else if (k == 4) {
    const float3 a = abs(q);
    const float m = max(a.x, max(a.y, a.z));
    float u, v;
    int face;
    if (m == a.x) { u = q.y; v = q.z; face = q.x > 0.0 ? 0 : 1; }
    else if (m == a.y) { u = q.x; v = q.z; face = q.y > 0.0 ? 2 : 3; }
    else { u = q.x; v = q.y; face = q.z > 0.0 ? 4 : 5; }
    const float gu = (u / (2.0 * s) + 0.5) * 4.0, gv = (v / (2.0 * s) + 0.5) * 4.0;
    const float fu = ndFract(gu), fv = ndFract(gv);
    const float bar = min(min(fu, 1.0 - fu), min(fv, 1.0 - fv));
    const float pane = ndSmooth(0.06, 0.14, bar);
    const uint ph = ndHash(uint(int(gu) + 16 * int(gv) + 256 * face) ^ uint(t.phase * 1000.0));
    const float on = F.pictureOn >= 2 || ndDie(ph, 1) < 0.72 ? 1.0 : 0.15;
    const int pc = ndDie(ph, 2) < 0.5 ? 0 : (ndDie(ph, 3) < 0.5 ? 5 : 1);
    float3 paneC = ndColour(F, pc);
    paneC = paneC + (float3(1.0, 1.0, 1.0) - paneC) * 0.45;
    if (F.pictureOn >= 2) paneC = ndPicture(F, u / (2.0 * s) + 0.5, 0.5 - v / (2.0 * s)) * 1.15;
    const float flicker = 0.85 + 0.15 * sin(F.flow * 2.0 + ndDie(ph, 4) * 6.28);
    const float gold = ndSmooth(s * 0.04, 0.0, ndBoxEdges(q, float3(s, s, s), s * 0.07));
    const float3 dark = float3(0.10, 0.09, 0.08) * (1.0 - pane);
    albedo = dark + (float3(0.95, 0.65, 0.2) - dark) * gold;
    emit = paneC * (pane * on * (1.0 - gold) * 1.5 * flicker);
  } else if (k == 5) {
    const float r = sqrt(q.x * q.x + q.y * q.y) / (s * 1.25);
    const float ang = atan2(q.y, q.x) / 6.2832;
    const float sp = r * 4.0 + ang * 1.0 - F.flow * 0.25 + t.phase;
    albedo = abs(n.z) < 0.5 ? paint * 0.5 : ndStripes(sp, 7, 5, F);
    emit = neon * (ndSmooth(0.06, 0.0, abs(r - 0.93)) * 1.6) + albedo * 0.35;
  } else if (k == 6) {
    const float3 p = q * (1.0 / s);
    const float w = p.y * 3.0 + 1.4 * sin(p.x * 3.1 + t.phase + F.flow * 0.3) + 0.9 * sin(p.z * 4.3 - p.y * 2.0);
    albedo = ndStripes(w * 0.35, 8, 4, F) * 1.1;
    emit = albedo * 0.25;
  } else if (k == 7) {
    albedo = abs(n.z) > 0.5 ? ndStripes(q.x / (s * 2.6) + 0.5 + t.phase, 9, 4, F) : paint * 0.4;
    emit = albedo * 0.15;
  } else if (k == 9) {
    const float ang = atan2(q.y, q.x) / 6.2832;
    const float band = ndSmooth(0.35, 0.5, abs(ndFract(ang * 6.0 + F.flow * 0.1) - 0.5) * 2.0);
    albedo = paint * 0.3;
    const float3 other = ndColour(F, t.c2);
    emit = (neon + (other - neon) * (band * 0.6)) * 1.5;
  } else if (k == 10) {
    const int face = (q.x > 0.0 ? 1 : 0) + (q.y > 0.0 ? 2 : 0) + (q.z > 0.0 ? 4 : 0);
    albedo = ndColour(F, t.c2 + face) * 0.85;
    emit = albedo * 0.3;
  } else if (k == 11) {
    if (length(q) - s * 0.38 < s * 0.05) {
      albedo = float3(0.1, 0.1, 0.1);
      emit = (neon + (float3(1.0, 1.0, 1.0) - neon) * 0.4) * 2.4;
    } else {
      albedo = float3(0.95, 0.62, 0.18);
      emit = neon * 0.25;
    }
  } else if (k == 12) {
    albedo = ndStripes(q.x / (s * 1.25) * 1.5 + t.phase * 0.2, 10, 4, F) * 1.05;
    emit = albedo * 0.15;
  } else if (k == 13) {
    const float3 yel = ndColour(F, 5), org = ndColour(F, 3);
    albedo = yel + (org - yel) * clamp(length(float3(q.x, q.y, 0.0)) / (s * 1.2), 0.0, 1.0);
    emit = abs(n.z) > 0.5 ? albedo * 0.35 : neon * 1.6;
  } else if (k == 14) {
    const bool side = abs(n.z) < 0.5;
    albedo = side ? ndStripes(q.z / (s * 1.1) + 0.5, 11, 5, F) : paint * 0.5;
    const float r = sqrt(q.x * q.x + q.y * q.y) / (s * 0.8);
    emit = side ? albedo * 0.1 : neon * (ndSmooth(0.08, 0.0, abs(r - 0.75)) * 1.6);
  } else if (k == 8) {
    albedo = float3(0.1, 0.1, 0.1);
    emit = (neon + (float3(1.0, 1.0, 1.0) - neon) * 0.55) * 2.6;
  } else if (k == 15) {
    const float lit = ndSmooth(s * 0.06, 0.0, ndBoxEdges(q, float3(F.picHx * s, F.picHy * s, s * 0.05), s * 0.05));
    albedo = paint * 0.15;
    if (abs(n.z) > 0.5) {
      const float u = q.x / (2.0 * F.picHx * s) + 0.5, v = 0.5 - q.y / (2.0 * F.picHy * s);
      emit = ndPicture(F, q.z > 0.0 ? u : 1.0 - u, v) * (1.3 * (1.0 - lit)) + neon * (2.0 * lit);
    } else {
      emit = neon * (2.0 * lit);
    }
  } else if (k == 16) {
    const float kk = max(F.logoHx, F.logoHy) * s;
    if (abs(n.z) > 0.5) {
      const float3 c = ndLogoColour(F, (q.z > 0.0 ? q.x : -q.x) / kk, q.y / kk);
      albedo = c * 0.6;
      emit = c * 0.9;
    } else {
      albedo = paint * 0.3;
      emit = neon * 1.5;
    }
  } else if (k == 17) {
    const float c = ndFract(q.y / (s * ND_MODEL_HALF) * 2.5 - F.flow * 0.1);
    const float contour = ndSmooth(0.08, 0.0, min(c, 1.0 - c));
    const float3 other = ndColour(F, t.c2);
    albedo = (paint + (other - paint) * 0.3) * 0.75;
    emit = neon * (contour * 1.8) + albedo * 0.08;
  }
}

// The nearest of the two cells' things and the ribbons. what: 0 or 1 a
// cell's thing, 2 a ribbon.
float ndScene(float3 p, NdThing t0, NdThing t1, NdFrame F, out NdHit h0, out NdHit h1, out int what, out NdRibbon rh) {
  rh = ndRibbonDistance(p, F.ribbonCount, F.wind);
  float best = rh.d;
  what = 2;
  h0 = ndThingDistance(t0, p, F);
  if (h0.d < best) { best = h0.d; what = 0; }
  h1 = ndThingDistance(t1, p, F);
  if (h1.d < best) { best = h1.d; what = 1; }
  return best;
}

float3 ndHaze(NdThing th, NdHit h, NdFrame F) {
  if (th.kind == 0 || h.glow >= 1e8) return float3(0.0, 0.0, 0.0);
  const float g = 1.0 / (1.0 + h.glow * h.glow * 60.0 / (th.s * th.s));
  const float3 gc = th.kind == 4 ? float3(1.0, 0.85, 0.6) : ndColour(F, th.c0);
  return gc * (g * (th.kind == 8 || th.kind == 11 ? 0.09 : 0.035) * F.glowK);
}

float3 ndShadeRay(float3 ro, float3 rd, int maxSteps, NdFrame F) {
  float t = 0.05;
  float3 haze = float3(0.0, 0.0, 0.0);
  int3 cell0 = int3(1 << 30, 0, 0), cell1 = int3(1 << 30, 0, 0);
  NdThing t0 = ndEmpty(), t1 = ndEmpty();
  int what = -1;
  NdRibbon rh;
  rh.d = 1e9; rh.which = -1; rh.across = 0.0;
  NdHit h0, h1;
  bool hit = false;
  const float3 inv = float3(rd.x != 0.0 ? 1.0 / rd.x : 1e30, rd.y != 0.0 ? 1.0 / rd.y : 1e30, rd.z != 0.0 ? 1.0 / rd.z : 1e30);
  [loop] for (int i = 0; i < maxSteps && t < 48.0; ++i) {
    const float3 p = ro + rd * t;
    float wall = 1e9;
    [unroll] for (int l = 0; l < 2; ++l) {
      const float kc = ND_CELL[l];
      const int3 c = int3(int(floor(p.x / kc)), int(floor(p.y / kc)), int(floor(p.z / kc)));
      if (l == 0) {
        if (any(c != cell0)) { cell0 = c; t0 = ndThingIn(c.x, c.y, c.z, 0, F); }
      } else {
        if (any(c != cell1)) { cell1 = c; t1 = ndThingIn(c.x, c.y, c.z, 1, F); }
      }
      const float wx = ((rd.x > 0.0 ? float(c.x + 1) * kc : float(c.x) * kc) - p.x) * inv.x;
      const float wy = ((rd.y > 0.0 ? float(c.y + 1) * kc : float(c.y) * kc) - p.y) * inv.y;
      const float wz = ((rd.z > 0.0 ? float(c.z + 1) * kc : float(c.z) * kc) - p.z) * inv.z;
      wall = min(wall, min(wx, min(wy, wz)));
    }
    const float d = ndScene(p, t0, t1, F, h0, h1, what, rh);
    haze += ndHaze(t0, h0, F);
    haze += ndHaze(t1, h1, F);
    if (d < 0.002 * t + 0.002) { hit = true; break; }
    t += max(min(d, wall + 0.01), 0.004);
  }
  const float3 bg = float3(0.020, 0.008, 0.016);
  float3 col = bg;
  if (hit) {
    const float3 p = ro + rd * t;
    const float e = 0.0015 + 0.0005 * t;
    NdHit g0, g1;
    int wh;
    NdRibbon r2;
    float grad[6];
    [unroll] for (int j = 0; j < 6; ++j) {   // unrolled: Direct3D 11 cannot write o[j >> 1] in a loop
      float3 o = float3(0.0, 0.0, 0.0);
      o[j >> 1] = (j & 1) != 0 ? -e : e;
      grad[j] = ndScene(p + o, t0, t1, F, g0, g1, wh, r2);
    }
    const float3 n = normalize(float3(grad[0] - grad[1], grad[2] - grad[3], grad[4] - grad[5]));
    float3 albedo = float3(0.0, 0.0, 0.0), emit = float3(0.0, 0.0, 0.0);
    if (what < 2) {
      NdThing th = t1;
      if (what == 0) th = t0;
      const float3 q = ndLocal(th, p);
      const float3 nl = float3(dot(n, th.ax), dot(n, th.ay), dot(n, th.az));
      ndSurface(th, q, nl, F, albedo, emit);
    } else {
      albedo = ndStripes(rh.across * 0.5 + 0.5, rh.which % ND_RIBBONS, 4, F);
      emit = albedo * 0.12;
      if (F.pictureOn >= 3) {
        const float hw = ndRibbonHalfWidth(rh.which);
        const float aspect = ndTab(F, 82u) / ndTab(F, 83u);
        const float3 pc = ndPicture(F, ndFract(p.z / (2.0 * hw * aspect)), rh.across * 0.5 + 0.5);
        albedo = pc * 0.5;
        emit = pc * 0.9;
      }
    }
    const float3 toEye = -rd;
    const float head = max(0.0, dot(n, toEye));
    const float3 key = normalize(float3(0.4, 0.8, -0.3));
    const float diff = max(0.0, dot(n, key));
    const float3 hv = normalize(key + toEye);
    const float spec = pow(max(0.0, dot(n, hv)), 40.0);
    const float rim = pow(1.0 - head, 3.0);
    const float3 lit = albedo * (float3(0.20, 0.15, 0.18) + float3(1.0, 0.82, 0.62) * (0.55 * head + 0.45 * diff)) +
                       float3(1.0, 1.0, 1.0) * (spec * 0.35) + ndColour(F, 6) * (rim * 0.25);
    col = lit + emit;
    col = bg + (col - bg) * exp(-t * 0.075);
  }
  return (col + haze) * F.brightK;
}

float ndByte(float v) {
  v = v < 0.8 ? v : 0.8 + 0.2 * (1.0 - exp(-(v - 0.8) * 5.0));
  return floor(pow(clamp(v, 0.0, 1.0), 1.0 / 1.1) * 255.0 + 0.5);
}

[numthreads(8, 8, 1)]
void neonMain(uint3 id : SV_DispatchThreadID) {
  if (id.x >= width || id.y >= height) return;
  NdFrame F;
  F.density = tabAt(15); F.sizeK = tabAt(16); F.wind = tabAt(17); F.glowK = tabAt(18);
  F.hueTurn = tabAt(19); F.brightK = tabAt(20); F.ribbonCount = tabAt(21); F.turn = tabAt(22);
  F.flow = tabAt(23); F.seed = frame;
  F.pictureOn = int(round(tabAt(84))); F.models = int(round(tabAt(93)));
  F.picHx = tabAt(86); F.picHy = tabAt(87); F.logoHx = tabAt(88); F.logoHy = tabAt(89);
  const float3 eye = float3(tabAt(0), tabAt(1), tabAt(2));
  const float3 right = float3(tabAt(3), tabAt(4), tabAt(5));
  const float3 up = float3(tabAt(6), tabAt(7), tabAt(8));
  const float3 fwd = float3(tabAt(9), tabAt(10), tabAt(11));
  const float u = (float(id.x) + 0.5) / float(width), v = (float(id.y) + 0.5) / float(height);
  float3 rd;
  if (tabAt(14) > 0.5) {
    const float lon = (u - 0.5) * 6.2831853, lat = (0.5 - v) * 3.14159265;
    const float cl = cos(lat);
    rd = normalize(right * (cl * sin(lon)) + up * sin(lat) + fwd * (cl * cos(lon)));
  } else {
    const float x = (u * 2.0 - 1.0) * tabAt(12);
    const float y = (1.0 - v * 2.0) * tabAt(12) / tabAt(13);
    rd = normalize(fwd + right * x + up * y);
  }
  const float3 col = ndShadeRay(eye, rd, int(tabAt(24)), F);
  put(id.xy, float4(ndByte(col.x), ndByte(col.y), ndByte(col.z), 255.0));
}
#endif  // DECKBOY_CORE_ONLY

// FLOW MOSH: GPU-only image feedback. K0/K1 keep half-resolution RGB of the
// previous processed image, plus the undamaged input luma in alpha. Current
// alpha is never exchanged with this luma: Show preserves the dry source alpha.
// One 8x8 group's leader estimates a backward vector on a shared block.
// All pixels gather from the older kept image; no in-place feedback or races.
float4 flowMoshInput(int2 k) {
  int2 p = clamp(k, int2(0,0), int2(int(width)-1,int(height)-1))*2;
  int2 edge = int2(int(srcW)-1,int(srcH)-1);
  float4 a=src.Load(int3(min(p,edge),0));
  float4 b=src.Load(int3(min(p+int2(1,0),edge),0));
  float4 c=src.Load(int3(min(p+int2(0,1),edge),0));
  float4 d=src.Load(int3(min(p+int2(1,1),edge),0));
  float total=a.a+b.a+c.a+d.a;
  return float4((a.rgb*a.a+b.rgb*b.a+c.rgb*c.a+d.rgb*d.a)/max(total,0.000001),total*0.25);
}
float flowMoshLuma(float3 rgb) { return dot(rgb,float3(0.2126,0.7152,0.0722)); }
float flowMoshInputLuma(int2 k) { float4 c=flowMoshInput(k); return flowMoshLuma(c.rgb)*c.a; }
float4 flowMoshOld(int2 p) {
  return aux.Load(int3(clamp(p,int2(0,0),int2(int(width)-1,int(height)-1)),0));
}
float3 flowMoshOldAt(float2 p) {
  p=clamp(p,float2(0,0),float2(width-1,height-1));
  int2 a=int2(floor(p)); float2 f=frac(p);
  return lerp(lerp(flowMoshOld(a).rgb,flowMoshOld(a+int2(1,0)).rgb,f.x),
              lerp(flowMoshOld(a+int2(0,1)).rgb,flowMoshOld(a+int2(1,1)).rgb,f.x),f.y);
}
float flowMoshCost(int2 center, int2 mv, int d, float4 now) {
  int2 p=center+mv;
  float4 previous=float4(flowMoshOld(p+int2(-d,-d)).a,flowMoshOld(p+int2(d,-d)).a,
                         flowMoshOld(p+int2(-d,d)).a,flowMoshOld(p+int2(d,d)).a);
  // The stationary vector wins ties (including flat black); never create
  // random motion simply because an area has no texture.
  return dot(abs(previous-now),float4(1,1,1,1))+0.002*float(abs(mv.x)+abs(mv.y));
}
groupshared int2 flowMoshVector;
[numthreads(8,8,1)]
void flowMoshInitMain(uint3 id:SV_DispatchThreadID) {
  if(id.x>=width || id.y>=height) return;
  float4 c=flowMoshInput(int2(id.xy));
  dst[id.xy]=float4(c.rgb,flowMoshLuma(c.rgb)*c.a);
}
[numthreads(8,8,1)]
void flowMoshStepMain(uint3 id:SV_DispatchThreadID,uint3 tid:SV_GroupThreadID,uint3 gid:SV_GroupID) {
  if(tid.x==0 && tid.y==0) {
    int block=max(8,i0); // a multiple of eight, so a workgroup is within a block
    int2 center=int2(gid.xy*8)/block*block+block/2;
    center=clamp(center,int2(0,0),int2(int(width)-1,int(height)-1));
    int d=max(1,block/4);
    float4 probe=float4(flowMoshInputLuma(center+int2(-d,-d)),
                        flowMoshInputLuma(center+int2(d,-d)),
                        flowMoshInputLuma(center+int2(-d,d)),
                        flowMoshInputLuma(center+int2(d,d)));
    int2 best=int2(0,0); float bestCost=flowMoshCost(center,best,d,probe);
    int stride=max(1,i1);
    [unroll] for(int dy=-1;dy<=1;++dy) [unroll] for(int dx=-1;dx<=1;++dx) {
      int2 candidate=int2(dx,dy)*stride;
      float cost=flowMoshCost(center,candidate,d,probe);
      if(cost<bestCost){ best=candidate; bestCost=cost; }
    }
    int2 coarse=best; int fine=max(1,stride/2);
    [unroll] for(int fy=-1;fy<=1;++fy) [unroll] for(int fx=-1;fx<=1;++fx) {
      int2 candidate=clamp(coarse+int2(fx,fy)*fine,int2(-12,-12),int2(12,12));
      float cost=flowMoshCost(center,candidate,d,probe);
      if(cost<bestCost){ best=candidate; bestCost=cost; }
    }
    flowMoshVector=best;
  }
  // No thread leaves before the barrier, including incomplete edge groups.
  GroupMemoryBarrierWithGroupSync();
  if(id.x>=width || id.y>=height) return;
  float4 sample=flowMoshInput(int2(id.xy));
  float3 now=sample.rgb;
  float luma=flowMoshLuma(now)*sample.a;
  float2 mv=float2(flowMoshVector);
  float moving=min(1.0,length(mv)*0.25);
  float phase=float(frame%240u)*0.02617994;
  float tear=pD*moving;
  // Chromatic tearing is attached to measured motion, not an unrelated
  // pixelation effect. A small transverse bend curves each held fragment.
  float2 curl=float2(sin(float(id.y)*0.072+phase),cos(float(id.x)*0.054-phase))*tear*2.5;
  float2 pos=float2(id.xy)+mv+curl;
  float2 chroma=float2(mv.y,-mv.x)*tear*0.65+float2(tear*1.5,0);
  float3 held=flowMoshOldAt(pos);
  held.r=flowMoshOldAt(pos+chroma).r;
  held.b=flowMoshOldAt(pos-chroma).b;
  // Decay consumes the held image; refresh puts genuinely new source back.
  float reform=saturate(1.0-(0.60+0.399*pA)+pC);
  float3 result=lerp(held*(1.0-0.08*f0),now,reform);
  if(f1>0.0) {
    float threshold=f1*0.65;
    float keep=smoothstep(threshold,threshold+0.11,max(luma,flowMoshLuma(result)));
    result*=keep;
  }
  dst[id.xy]=float4(saturate(result),luma);
}
float3 flowMoshDisplay(float2 p) {
  p=clamp(p,float2(0,0),float2(auxW-1,auxH-1));
  int2 a=int2(floor(p)),edge=int2(int(auxW)-1,int(auxH)-1); float2 f=frac(p);
  float3 a00=aux.Load(int3(a,0)).rgb,a10=aux.Load(int3(min(a+int2(1,0),edge),0)).rgb;
  float3 a01=aux.Load(int3(min(a+int2(0,1),edge),0)).rgb,a11=aux.Load(int3(min(a+int2(1,1),edge),0)).rgb;
  return lerp(lerp(a00,a10,f.x),lerp(a01,a11,f.x),f.y);
}
[numthreads(8,8,1)]
void flowMoshShowMain(uint3 id:SV_DispatchThreadID) {
  if(id.x>=width || id.y>=height) return;
  float4 dry=src.Load(int3(id.xy,0));
  if(f14<0.5 || amt<=0.0) { dst[id.xy]=dry; return; } // first/reset frame exact, not blurred
  float3 wet=flowMoshDisplay((float2(id.xy)+0.5)*0.5-0.5);
  dst[id.xy]=float4(lerp(dry.rgb,wet,amt),dry.a);
}

// SPDX-License-Identifier: GPL-3.0-or-later
// Original private opt-in extension; append after existing Flow Mosh helpers.
groupshared float fmExperimentResidual;
groupshared uint fmExperimentParity;
// Mosh Rack: 13 motion families, eleven shape settings each. These are
// independent operators, not a reproduction of another plugin's presets.
float2 rackVector(float2 v,float2 uv,float t,int op) {
  op=clamp(op,0,142);int family=op/11;float k=float(op%11+1)/11.0f;
  float x=uv.x*2.0f-1.0f,y=uv.y*2.0f-1.0f,r=sqrt(x*x+y*y)+0.00001f;
  float speed=length(v),a=0.0f,c=0.0f,s=0.0f;
  if(family==0){a=(2*k-1)*3.14159265f;c=cos(a);s=sin(a);return float2(c*v.x-s*v.y,s*v.x+c*v.y);}
  if(family==1)return float2(v.x+(2*k-1)*v.y,v.y);
  if(family==2)return float2(v.x*(0.4f+1.2f*k),v.y*(1.6f-1.2f*k));
  if(family==3){a=(2*k-1)*(x*v.x+y*v.y)/r;return float2(v.x+a*x,v.y+a*y);}
  if(family==4){a=(2*k-1)*3.14159265f*r;c=cos(a);s=sin(a);return float2(c*v.x-s*v.y,s*v.x+c*v.y);}
  if(family==5)return float2(v.x+speed*sin(y*(2+12*k)+t)*k,v.y);
  if(family==6)return float2(v.x+speed*sin(y*(3+9*k)+t)*k,v.y+speed*cos(x*(3+9*k)-t)*k);
  if(family==7){a=1+7*k;return floor(v*a+0.5f)/a;}
  if(family==8){a=k*3.14159265f;c=cos(a);s=sin(a);a=v.x*c+v.y*s;return float2(2*a*c-v.x,2*a*s-v.y);}
  if(family==9){a=(2*k-1)*3.14159265f;c=cos(a);s=sin(a);
    float radial=(v.x*x+v.y*y)/r,tangent=(-v.x*y+v.y*x)/r;
    return float2((radial*c-tangent*s)*x/r-(radial*s+tangent*c)*y/r,
                  (radial*c-tangent*s)*y/r+(radial*s+tangent*c)*x/r);}
  if(family==10)return float2(v.x+speed*k*sin(x*17+y*11+t),v.y+speed*k*cos(y*19-x*7-t));
  if(family==11){float z=clamp((speed-3*k)/0.5f,0.0f,1.0f);return v*(z*z*(3-2*z));}
  float z=clamp((sin((x+y)*(2+12*k)+t)+0.25f)/0.5f,0.0f,1.0f);
  return v*(z*z*(3-2*z));
}
float rackRefresh(int mode,float base,float x,float y,float luma,float motion,float frame) {
  float gate=1.0f;
  if(mode==1)gate=0.25f+0.75f*float((int(x/16)+int(y/16)+int(frame/4))&1);
  else if(mode==2){float z=clamp((sin(y*0.12f+frame*0.08f)+0.4f)/0.8f,0.0f,1.0f);gate=0.2f+0.8f*z*z*(3-2*z);}
  else if(mode==3)gate=0.15f+0.85f*luma;
  else if(mode==4)gate=0.15f+0.85f*motion;
  return clamp(base*gate,0.0f,1.0f);
}

groupshared float rackCutScore;
[numthreads(8,8,1)]
void flowMoshExperimentStepMain(uint3 id:SV_DispatchThreadID,uint3 tid:SV_GroupThreadID,uint3 gid:SV_GroupID) {
  if(tid.x==0 && tid.y==0) {
    int block=max(8,i0); // a multiple of eight, so a workgroup is within a block
    int2 center=int2(gid.xy*8)/block*block+block/2;
    center=clamp(center,int2(0,0),int2(int(width)-1,int(height)-1));
    int d=max(1,block/4);
    float4 probe=float4(flowMoshInputLuma(center+int2(-d,-d)),
                        flowMoshInputLuma(center+int2(d,-d)),
                        flowMoshInputLuma(center+int2(-d,d)),
                        flowMoshInputLuma(center+int2(d,d)));
    int2 best=int2(0,0); float bestCost=flowMoshCost(center,best,d,probe);
    int stride=max(1,i1);
    [unroll] for(int dy=-1;dy<=1;++dy) [unroll] for(int dx=-1;dx<=1;++dx) {
      int2 candidate=int2(dx,dy)*stride;
      float cost=flowMoshCost(center,candidate,d,probe);
      if(cost<bestCost){ best=candidate; bestCost=cost; }
    }
    int2 coarse=best; int fine=max(1,stride/2);
    [unroll] for(int fy=-1;fy<=1;++fy) [unroll] for(int fx=-1;fx<=1;++fx) {
      int2 candidate=clamp(coarse+int2(fx,fy)*fine,int2(-12,-12),int2(12,12));
      float cost=flowMoshCost(center,candidate,d,probe);
      if(cost<bestCost){ best=candidate; bestCost=cost; }
    }
    flowMoshVector=best;
    rackCutScore=0.0f;
    if(i2==3 && tabAt(7)>0.5f) {
      for(int yy=0;yy<4;++yy) for(int xx=0;xx<4;++xx) {
        int2 q=int2(min(int(width)-1,(2*xx+1)*int(width)/8),
                    min(int(height)-1,(2*yy+1)*int(height)/8));
        rackCutScore+=abs(flowMoshInputLuma(q)-flowMoshOld(q).a)/16.0f;
      }
    }
    // A residual-based reliability proxy, not true optical-flow confidence.
    // Remove the original tie-breaking motion penalty; average four luma SADs.
    fmExperimentResidual=saturate((bestCost-0.002*float(abs(best.x)+abs(best.y)))*0.25);
    uint2 tile=gid.xy*8u/uint(block);
    fmExperimentParity=(tile.x*1664525u ^ tile.y*1013904223u)&1u;
  }
  // No thread leaves before the barrier, including incomplete edge groups.
  GroupMemoryBarrierWithGroupSync();
  if(id.x>=width || id.y>=height) return;
  float4 sample=flowMoshInput(int2(id.xy));
  float3 now=sample.rgb;
  float luma=flowMoshLuma(now)*sample.a;
  float2 mv=float2(flowMoshVector);
  float phase=float(frame%240u)*0.02617994;
  if(i2==3) {
    int block=max(8,i0);
    int2 center=clamp(int2(gid.xy*8)/block*block+block/2,int2(0,0),int2(int(width)-1,int(height)-1));
    float2 uv=float2(center)/float2(width,height);
    for(int bay=0;bay<3;++bay) {
      float2 v=rackVector(mv,uv,phase,int(tabAt(uint(bay))));
      mv=lerp(mv,v,saturate(tabAt(uint(bay+3)))*saturate(f2));
    }
  }
  float moving=min(1.0,length(mv)*0.25);
  float tear=pD*moving;
  // Chromatic tearing is attached to measured motion, not an unrelated
  // pixelation effect. A small transverse bend curves each held fragment.
  float2 curl=float2(sin(float(id.y)*0.072+phase),cos(float(id.x)*0.054-phase))*tear*2.5;
  // i2: 0 reference; 1 Confidence Fracture; 2 Chromatic Slip.
  // f2 strength; f3 sensitivity (1) or perpendicular blend (2).
  // The application must supply finite clamped values; clamp again here.
  float strength=saturate(f2);
  float2 fracture=float2(0,0);
  if(i2==1 && strength>0.0 && moving>0.0) {
    float edge=0.015+0.10*saturate(f3);
    float residualGate=smoothstep(edge,edge+0.10,fmExperimentResidual);
    float2 crossVector=float2(-mv.y,mv.x)/max(length(mv),1.0);
    float signTile=fmExperimentParity==0u ? -1.0 : 1.0;
    // At most four half-resolution pixels; coherent per original tile.
    fracture=crossVector*(signTile*4.0*strength*residualGate*moving);
  }
  float2 pos=float2(id.xy)+mv+curl+fracture;
  float2 chroma=float2(mv.y,-mv.x)*tear*0.65+float2(tear*1.5,0);
  if(i2==2 && strength>0.0 && moving>0.0) {
    // Unlike old transverse colour drift, skew channel vector lengths
    // along the measured vector (or rotate towards perpendicular by f3).
    float2 direction=lerp(mv,float2(mv.y,-mv.x),saturate(f3));
    chroma+=clamp(direction*(0.5*strength),float2(-6,-6),float2(6,6));
  }
  float3 held=flowMoshOldAt(pos);
  held.r=flowMoshOldAt(pos+chroma).r;
  held.b=flowMoshOldAt(pos-chroma).b;
  // Decay consumes the held image; refresh puts genuinely new source back.
  float reform=saturate(1.0-(0.60+0.399*pA)+pC);
  if(i2==3) {
    bool cut=tabAt(7)>0.5f && rackCutScore>=tabAt(6);
    if(cut) reform=tabAt(7)<1.5f?0.0f:1.0f;
    else reform=rackRefresh(i3,reform,float(id.x),float(id.y),luma,moving,float(frame%65536u));
  }
  float3 result=lerp(held*(1.0-0.08*f0),now,reform);
  if(f1>0.0) {
    float threshold=f1*0.65;
    float keep=smoothstep(threshold,threshold+0.11,max(luma,flowMoshLuma(result)));
    result*=keep;
  }
  dst[id.xy]=float4(saturate(result),luma);
}
