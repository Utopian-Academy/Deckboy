// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// gpu_effects.metal -- gpu_effects.hlsl for SDL_GPU's Metal, line for line.
// The comments there explain it; change both together, then run
// tools/build_effects_shaders.py, which embeds this source as it is.
//
// SDL_GPU's Metal order: [[texture]] the sampled textures (picture, aux), then
// the read-write output; [[sampler]] one per sampled texture; [[buffer]] the
// uniforms.
#include <metal_stdlib>
using namespace metal;

struct Params {
  uint kind; uint width; uint height; uint frame;
  uint srcW; uint srcH; uint auxW; uint auxH;
  int i0; int i1; int i2; int i3;
  float amt; float pA; float pB; float pC;
  float pD; float f0; float f1; float f2;
  float f3; float f4; float f5; float f6;
  float f7; float f8; float f9; float f10;
  float f11; float f12; float f13; float f14;
  uint4 lut[48];
  float4 tab[64];
};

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

#define SRC texture2d<float, access::sample>
#define DST texture2d<float, access::write>
#define ARGS SRC src [[texture(0)]], sampler srcSampler [[sampler(0)]], \
             SRC aux [[texture(1)]], sampler auxSampler [[sampler(1)]], \
             DST dst [[texture(2)]], constant Params& p [[buffer(0)]], \
             uint2 id [[thread_position_in_grid]]

static uint lutByte(constant Params& p, uint i) {
  const uint word = p.lut[i >> 4][(i >> 2) & 3];
  return (word >> ((i & 3) * 8)) & 255;
}
static float tabAt(constant Params& p, uint i) { return p.tab[i >> 2][i & 3]; }
static uint4 texel(SRC t, int x, int y) { return uint4(t.read(uint2(x, y)) * 255.0f + 0.5f); }
static float c255(float v) { return clamp(v, 0.0f, 255.0f); }
static float3 c255(float3 v) { return clamp(v, float3(0.0f), float3(255.0f)); }
static float4 c255(float4 v) { return clamp(v, float4(0.0f), float4(255.0f)); }
static void put(DST dst, uint2 at, float4 bytes) { dst.write(bytes / 255.0f, at); }
static float smoothstep01(float e0, float e1, float x) {
  const float t = clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
  return t * t * (3.0f - 2.0f * t);
}
static uint xorshift(uint h) { h ^= h << 13; h ^= h >> 17; h ^= h << 5; return h; }
static float boostRadius(constant Params& p, int i) {
  const float cosSeen = cos(float(i) / 1023.0f * p.f8);
  const float denom = 1.0f - p.f6 * cosSeen;
  const float cosRest = clamp((cosSeen - p.f6) / (fabs(denom) < 1e-6f ? 1e-6f : denom), -1.0f, 1.0f);
  return acos(cosRest) / p.f8 * p.f2;
}
static float boostGain(constant Params& p, int i) {
  const float cosSeen = cos(float(i) / 1023.0f * p.f8);
  const float doppler = 1.0f / max(1e-6f, p.f7 * (1.0f - p.f6 * cosSeen));
  return tanh((doppler - 1.0f) * 1.2f) * p.pB;
}
static int lroundf(float v) { return int(sign(v) * floor(fabs(v) + 0.5f)); }
static int luma8(SRC t, int x, int y) {
  const uint4 q = texel(t, x, y);
  return int((54 * q.r + 183 * q.g + 19 * q.b) >> 8);
}

kernel void pointMain(ARGS) {
  if (id.x >= p.width || id.y >= p.height) return;
  const int x = int(id.x), y = int(id.y);
  const uint4 px = texel(src, x, y);
  float4 o = float4(px);
  const float amt = p.amt, pA = p.pA, pB = p.pB, pC = p.pC;
  const int W = int(p.width), H = int(p.height);
  if (p.kind == K_LUT) {
    if (p.i0 <= 0 || ((y / (p.i0 / 2)) & 1) != 0) {
      o.r = lutByte(p, px.r); o.g = lutByte(p, 256 + px.g); o.b = lutByte(p, 512 + px.b);
    }
  } else if (p.kind == K_THRESHOLD) {
    const float luma = px.r * 0.299f + px.g * 0.587f + px.b * 0.114f;
    const float3 v = float3(px.rgb);
    const float3 lit = floor(c255(v * (1.0f - amt) + 255.0f * amt));
    const float3 dark = floor(c255(v * (1.0f - amt)));
    if (p.f1 <= 0.5f) {
      if (luma >= p.f0) o.rgb = lit; else o.rgb = dark;
    } else {
      const float t = clamp((luma - (p.f0 - p.f1)) / (2.0f * p.f1), 0.0f, 1.0f);
      const float eased = t * t * (3.0f - 2.0f * t);
      o.rgb = floor(c255(dark * (1.0f - eased) + lit * eased));
    }
  } else if (p.kind == K_COLOUR) {
    const float3 c0 = float3(px.rgb) / 255.0f;
    float3 c = float3(p.f0 * c0.r + p.f1 * c0.g + p.f2 * c0.b,
                      p.f3 * c0.r + p.f4 * c0.g + p.f5 * c0.b,
                      p.f6 * c0.r + p.f7 * c0.g + p.f8 * c0.b);
    const float luma = 0.2126f * c.r + 0.7152f * c.g + 0.0722f * c.b;
    c = luma + (c - luma) * p.f12;
    if (p.f13 > 0.0f) {
      const float reach = clamp(min(luma, 1.0f - luma) * 2.0f, 0.0f, 1.0f);
      c += (luma + float3(p.f9, p.f10, p.f11) * reach - c) * p.f13;
    }
    o.rgb = floor(c255((c0 + (c - c0) * amt) * 255.0f + 0.5f));
  } else if (p.kind == K_COLOUR_REPLACE) {
    const int r = int(px.r), g = int(px.g), b = int(px.b);
    const int mx = max(r, max(g, b));
    const int mn = min(r, min(g, b));
    const int c = mx - mn;
    if (c >= 6) {
      const float inv = 1.0f / float(c);
      float h = mx == r ? float(g - b) * inv : mx == g ? 2.0f + float(b - r) * inv : 4.0f + float(r - g) * inv;
      h *= 1.0f / 6.0f;
      if (h < 0.0f) h += 1.0f;
      float d = fabs(h - p.f0);
      if (d > 0.5f) d = 1.0f - d;
      if (d < p.f2 + p.f3) {
        float weight = smoothstep01(6.0f, 40.0f, float(c)) * amt;
        if (d > p.f2) {
          const float t = (d - p.f2) / p.f3;
          weight *= 1.0f - t * t * (3.0f - 2.0f * t);
        }
        float turned = h + p.f1;
        turned -= floor(turned);
        const float sector = turned * 6.0f;
        const int i = min(5, int(sector));
        const float rise = float(mn) + float(c) * (sector - float(i));
        const float fall = float(mx) + float(mn) - rise;
        const float hi = float(mx), lo = float(mn);
        const float nr = i == 0 || i == 5 ? hi : i == 1 ? fall : i == 4 ? rise : lo;
        const float ng = i == 1 || i == 2 ? hi : i == 0 ? rise : i == 3 ? fall : lo;
        const float nb = i == 3 || i == 4 ? hi : i == 2 ? rise : i == 5 ? fall : lo;
        o.r = floor(float(r) + (nr - float(r)) * weight + 0.5f);
        o.g = floor(float(g) + (ng - float(g)) * weight + 0.5f);
        o.b = floor(float(b) + (nb - float(b)) * weight + 0.5f);
      }
    }
  } else if (p.kind == K_VIGNETTE) {
    const float dx = x - p.f0, dy = y - p.f1;
    const float r = sqrt(dx * dx + dy * dy) / p.f2 / p.f3;
    const float shaped = p.f4 == 2.0f ? r * r : pow(clamp(r, 0.0f, 4.0f), p.f4);
    const float gain = 1.0f - amt * clamp(shaped, 0.0f, 1.0f);
    o.rgb = floor(c255(float3(px.rgb) * gain));
  } else if (p.kind == K_GRAIN) {
    const uint cell = p.i1 == 1 ? uint(y) * p.width + uint(x) : uint(y / p.i1) * p.width + uint(x / p.i1);
    uint h = cell ^ uint(p.i0);
    h = xorshift(h);
    const float n = (float(h & 0xFFFF) / 32768.0f - 1.0f) * p.f0;
    if (pB <= 0.0005f) {
      o.rgb = floor(c255(float3(px.rgb) + n));
    } else {
      for (uint c = 0; c < 3; ++c) {
        const uint hc = xorshift(h ^ (c * 0x9E3779B9u));
        const float nc = (float(hc & 0xFFFF) / 32768.0f - 1.0f) * p.f0;
        o[c] = floor(c255(float(px[c]) + n * (1.0f - pB) + nc * pB));
      }
    }
  } else if (p.kind == K_CHANNEL_OFFSET) {
    if (p.i2 != 0) {
      o.b = texel(src, clamp(x + p.i0, 0, W - 1), y).b;
      o.r = texel(src, clamp(x - p.i0, 0, W - 1), y).r;
    } else {
      const int ox = lroundf(p.f0), oy = lroundf(p.f1);
      o.b = texel(src, clamp(x + ox, 0, W - 1), clamp(y + oy, 0, H - 1)).b;
      o.r = texel(src, clamp(x - ox, 0, W - 1), clamp(y - oy, 0, H - 1)).r;
      if (p.i1 != 0) {
        o.g = texel(src, clamp(x + lroundf(p.f1 * pB), 0, W - 1),
                    clamp(y - lroundf(p.f0 * pB), 0, H - 1)).g;
      }
    }
  } else if (p.kind == K_MIRROR) {
    int sx = x, sy = y;
    const float lineEndX = W * p.f0, lineEndY = H * p.f0;
    const float lineStartX = W * (1.0f - p.f0), lineStartY = H * (1.0f - p.f0);
    if (p.i0 == 0 || p.i0 == 2) sx = W - 1 - x;
    if (p.i0 == 1 || p.i0 == 2) sy = H - 1 - y;
    if (p.i0 == 3 && x + 0.5f < lineStartX) sx = clamp(int(floor(2.0f * lineStartX - x - 0.5f)), 0, W - 1);
    if ((p.i0 == 4 || p.i0 >= 7) && x + 0.5f > lineEndX) sx = clamp(int(floor(2.0f * lineEndX - x - 0.5f)), 0, W - 1);
    if (p.i0 == 5 && y + 0.5f < lineStartY) sy = clamp(int(floor(2.0f * lineStartY - y - 0.5f)), 0, H - 1);
    if ((p.i0 == 6 || p.i0 >= 7) && y + 0.5f > lineEndY) sy = clamp(int(floor(2.0f * lineEndY - y - 0.5f)), 0, H - 1);
    const float4 q = float4(texel(src, sx, sy));
    o = floor(c255(float4(px) + (q - float4(px)) * amt + 0.5f));
  } else if (p.kind == K_LUMA_KEY) {
    const uint l = (54 * px.r + 183 * px.g + 19 * px.b) >> 8;
    o.a = float((px.a * lutByte(p, l) + 127) / 255);
  } else if (p.kind == K_EDGES) {
    const int l = max(0, x - 1), r = min(W - 1, x + 1);
    const int u = max(0, y - 1), d = min(H - 1, y + 1);
    const int gx = (luma8(src, r, u) + 2 * luma8(src, r, y) + luma8(src, r, d)) -
                   (luma8(src, l, u) + 2 * luma8(src, l, y) + luma8(src, l, d));
    const int gy = (luma8(src, l, d) + 2 * luma8(src, x, d) + luma8(src, r, d)) -
                   (luma8(src, l, u) + 2 * luma8(src, x, u) + luma8(src, r, u));
    const float e = min(1.0f, sqrt(float(gx * gx + gy * gy)) * p.f0 / 255.0f);
    const float brightest = float(max(max(px.r, px.g), max(px.b, 1u)));
    const float3 line0 = float3(p.f1, p.f2, p.f3);
    for (uint k = 0; k < 3; ++k) {
      const float own = px[k] * 255.0f / brightest;
      const float ln = line0[k] + (own - line0[k]) * pC;
      const float behind = px[k] * pB;
      const float outv = behind + (ln - behind) * e;
      o[k] = floor(c255(px[k] + (outv - px[k]) * amt + 0.5f));
    }
  } else if (p.kind == K_WARP) {
    float sxf = x, syf = y;
    if (p.i0 == 0) {
      const float nx = (x - p.f0) / max(1.0f, p.f0);
      const float ny = (y - p.f1) / max(1.0f, p.f1);
      const float r = sqrt(nx * nx + ny * ny);
      float a = atan2(ny, nx);
      if (a < 0.0f) a += 6.283185307179586f;
      a += (pA - 0.5f) * 2.0f * r * 6.283185307179586f;
      const float u = (a / 6.283185307179586f) * p.width;
      const float v = r * p.height * (1.0f + pB * 2.0f);
      sxf = x * (1.0f - amt) + u * amt;
      syf = y * (1.0f - amt) + v * amt;
    } else if (p.i0 == 1) {
      const float luma = (px.r * 0.299f + px.g * 0.587f + px.b * 0.114f) / 255.0f;
      const float push = (luma - (0.5f + pB * 0.5f)) * amt * p.width * 0.25f;
      sxf = x + push;
      syf = y + push * (0.35f + (pA - 0.5f) * 2.0f * 0.65f);
    } else if (p.i0 == 2) {
      const float ax = x - (p.f0 + p.f5), ay = y - p.f1;
      const float ar = sqrt(ax * ax + ay * ay);
      if (ar >= 0.5f && p.f2 >= 1.0f) {
        const float slot = clamp(ar / p.f2, 0.0f, 1.0f) * 1023.0f;
        const int s0 = int(slot);
        const int s1 = min(1023, s0 + 1);
        const float fr = slot - s0;
        const float srcR = boostRadius(p, s0) * (1.0f - fr) + boostRadius(p, s1) * fr;
        sxf = p.f0 + ax / ar * srcR;
        syf = p.f1 + ay / ar * srcR;
      }
    } else if (p.i0 == 3) {
      const float dx = x - p.f0, dy = y - p.f1;
      const float r = sqrt(dx * dx + dy * dy);
      const float wave = sin(r / p.f4 * (0.06f * pA * 2.0f) - p.f3 * (3.0f + pB * 9.0f)) * amt * 24.0f * p.f4;
      const float inv = r > 0.001f ? 1.0f / r : 0.0f;
      sxf = x + dx * inv * wave;
      syf = y + dy * inv * wave;
    } else {
      const float nx = x - p.f0, ny = y - p.f1;
      const float r = sqrt(nx * nx + ny * ny);
      const float seg = 6.283185307179586f / p.i1;
      float a = atan2(ny, nx) + pB * 6.283185307179586f;
      a = fabs(fmod(a + seg * 0.5f, seg) - seg * 0.5f);
      const float fx2 = p.f0 + cos(a) * r;
      const float fy2 = p.f1 + sin(a) * r;
      sxf = x * (1.0f - amt) + fx2 * amt;
      syf = y * (1.0f - amt) + fy2 * amt;
    }
    const int sx = clamp(lroundf(sxf), 0, W - 1);
    const int sy = clamp(lroundf(syf), 0, H - 1);
    const uint4 s = texel(src, sx, sy);
    o.rgb = float3(s.rgb);
    if (p.i0 == 2 && pB > 0.0005f) {
      const float bx = x - p.f0, by = y - p.f1;
      const float br = clamp(sqrt(bx * bx + by * by) / max(1.0f, p.f2), 0.0f, 1.0f);
      const float shift = boostGain(p, int(br * 1023.0f));
      const float gain = 1.0f + shift * 0.6f;
      o.r = floor(c255(s.r * gain * (1.0f - shift * 0.55f)));
      o.g = floor(c255(s.g * gain));
      o.b = floor(c255(s.b * gain * (1.0f + shift * 0.55f)));
    }
  } else if (p.kind == K_BREATH) {
    // BREATH: gpu_effects.hlsl's K_BREATH, line for line.
    const float rA = sin(p.f6 * y - p.f8), rB = cos(p.f6 * 0.8f * y + p.f7);
    const float cA = sin(p.f5 * x + p.f7), cB = cos(p.f5 * 0.7f * x - p.f8);
    const float sxf = clamp(p.f0 + (x - p.f0) * (1.0f - p.f2) + p.f3 * rA * cB, 0.0f, float(p.width) - 1.001f);
    const float syf = clamp(p.f1 + (y - p.f1) * (1.0f - p.f2) + p.f3 * cA * rB, 0.0f, float(p.height) - 1.001f);
    const int x0 = int(sxf), y0 = int(syf);
    const int fx = int((sxf - x0) * 256.0f), fy = int((syf - y0) * 256.0f);
    const int4 a = int4(texel(src, x0, y0)), b = int4(texel(src, x0 + 1, y0));
    const int4 c = int4(texel(src, x0, y0 + 1)), d = int4(texel(src, x0 + 1, y0 + 1));
    const int4 top = a * (256 - fx) + b * fx;
    const int4 bot = c * (256 - fx) + d * fx;
    o = float4((top * (256 - fy) + bot * fy + 32768) >> 16);
  } else if (p.kind == K_MOSAIC) {
    const int ty = y / p.i0, tx = x / p.i0;
    const uint4 a = texel(aux, tx, ty);
    float c = 1.0f;
    if (p.i1 != 0) {
      const float u = x - tx * p.i0, v = y - ty * p.i0;
      const float qx = fabs(u + 0.5f - p.i0 * 0.5f) - (p.f0 - p.f1);
      const float qy = fabs(v + 0.5f - p.i0 * 0.5f) - (p.f0 - p.f1);
      const float outside = sqrt(max(qx, 0.0f) * max(qx, 0.0f) + max(qy, 0.0f) * max(qy, 0.0f));
      const float sd = outside + min(max(qx, qy), 0.0f) - p.f1;
      c = clamp(0.5f - sd, 0.0f, 1.0f);
    }
    o.rgb = floor(c255(float3(px.rgb) + (float3(a.rgb) * c - float3(px.rgb)) * amt + 0.5f));
    o.a = floor(c255(px.a + (float(a.a) - px.a) * amt + 0.5f));
  } else if (p.kind == K_MIX) {
    float3 rgb;
    if (p.auxW == p.width && p.auxH == p.height) {
      rgb = float3(texel(aux, x, y).rgb);
    } else {
      const float fx = clamp((x + 0.5f) * (float(p.auxW) / p.width) - 0.5f, 0.0f, p.auxW - 1.0f);
      const float fy = clamp((y + 0.5f) * (float(p.auxH) / p.height) - 0.5f, 0.0f, p.auxH - 1.0f);
      const int x0 = int(fx), y0 = int(fy);
      const int x1 = min(int(p.auxW) - 1, x0 + 1), y1 = min(int(p.auxH) - 1, y0 + 1);
      const float tx = fx - floor(fx), ty = fy - y0;
      const float3 a = float3(texel(aux, x0, y0).rgb), b = float3(texel(aux, x1, y0).rgb);
      const float3 c = float3(texel(aux, x0, y1).rgb), d = float3(texel(aux, x1, y1).rgb);
      const float3 top = a + (b - a) * tx;
      const float3 bottom = c + (d - c) * tx;
      rgb = top + (bottom - top) * ty;
    }
    const float3 pv = float3(px.rgb);
    if (p.i0 == 0) {
      o.rgb = floor(c255(pv + (rgb - pv) * amt + 0.5f));
    } else if (p.i0 == 1) {
      const float3 light = min(float3(255.0f), rgb * p.f0);
      o.rgb = floor(c255(255.0f - (255.0f - pv) * (255.0f - light) / 255.0f + 0.5f));
    } else {
      const float3 diff = pv - rgb;
      const float3 over = fabs(diff) - p.f1;
      const float3 lift = float3(over > 0.0f) * sign(diff) * over * p.f0;
      o.rgb = floor(c255(pv + lift + 0.5f));
    }
  }
  put(dst, id, o);
}

kernel void downMain(ARGS) {
  if (id.x >= p.width || id.y >= p.height) return;
  // Matches HLSL: i0=0 is the Neon desk-only completed RGBA8 resample.
  if (p.i0 == 0) {
    if (p.srcW == 0 || p.srcH == 0) return;
    const float2 q = clamp((float2(id) + 0.5f) * float2(p.srcW, p.srcH) / float2(p.width, p.height) - 0.5f,
                           float2(0.0f), float2(p.srcW - 1, p.srcH - 1));
    const int2 a = int2(floor(q));
    const int2 b = min(a + 1, int2(p.srcW - 1, p.srcH - 1));
    const float2 f = q - float2(a);
    const float4 top = mix(float4(texel(src, a.x, a.y)), float4(texel(src, b.x, a.y)), f.x);
    const float4 bot = mix(float4(texel(src, a.x, b.y)), float4(texel(src, b.x, b.y)), f.x);
    put(dst, id, floor(mix(top, bot, f.y) + 0.5f));
    return;
  }
  const int x0 = int(id.x) * p.i0, y0 = int(id.y) * p.i0;
  const int x1 = min(int(p.srcW), x0 + p.i0), y1 = min(int(p.srcH), y0 + p.i0);
  uint4 sum = uint4(0, 0, 0, 0);
  for (int y = y0; y < y1; ++y) {
    for (int x = x0; x < x1; ++x) sum += texel(src, x, y);
  }
  const uint n = uint((y1 - y0) * (x1 - x0));
  float4 o = float4(sum / n);
  if (p.i1 == 1) {
    const uint luma = (54 * uint(o.r) + 183 * uint(o.g) + 19 * uint(o.b)) >> 8;
    o.rgb = floor(o.rgb * tabAt(p, luma));
  }
  put(dst, id, o);
}

kernel void boxMain(ARGS) {
  if (id.x >= p.width || id.y >= p.height) return;
  const int x = int(id.x), y = int(id.y);
  uint3 sum = uint3(0, 0, 0);
  for (int k = -p.i0; k <= p.i0; ++k) {
    const int sx = p.i1 == 0 ? clamp(x + k, 0, int(p.width) - 1) : x;
    const int sy = p.i1 == 0 ? y : clamp(y + k, 0, int(p.height) - 1);
    sum += texel(src, sx, sy).rgb;
  }
  const uint span = uint(2 * p.i0 + 1);
  float4 o = float4(texel(src, x, y));
  o.rgb = float3((sum * 2 + span) / (span * 2));
  put(dst, id, o);
}

kernel void streakMain(ARGS) {
  if (id.x >= p.width || id.y >= p.height) return;
  const int x = int(id.x), y = int(id.y);
  float3 acc = float3(0, 0, 0);
  for (int t = 0; t < p.i0; ++t) {
    const float u = -1.0f + 2.0f * (t + 0.5f) / p.i0;
    const float atX = clamp(x + p.f0 * u, 0.0f, p.width - 1.0f);
    const float atY = clamp(y + p.f1 * u, 0.0f, p.height - 1.0f);
    const int x0 = int(atX), y0 = int(atY);
    const int x1 = min(int(p.width) - 1, x0 + 1), y1 = min(int(p.height) - 1, y0 + 1);
    const float tx = atX - x0, ty = atY - y0;
    const float3 a = float3(texel(src, x0, y0).rgb), b = float3(texel(src, x1, y0).rgb);
    const float3 c = float3(texel(src, x0, y1).rgb), d = float3(texel(src, x1, y1).rgb);
    const float3 top = a + (b - a) * tx;
    const float3 bottom = c + (d - c) * tx;
    acc += top + (bottom - top) * ty;
  }
  float4 o = float4(texel(src, x, y));
  o.rgb = floor(c255(acc / p.i0 + 0.5f));
  put(dst, id, o);
}

kernel void tileMain(ARGS) {
  if (id.x >= p.width || id.y >= p.height) return;
  const int x0 = int(id.x) * p.i0, y0 = int(id.y) * p.i0;
  const int x1 = min(int(p.srcW), x0 + p.i0), y1 = min(int(p.srcH), y0 + p.i0);
  uint4 sum = uint4(0, 0, 0, 0);
  for (int y = y0; y < y1; ++y) {
    for (int x = x0; x < x1; ++x) sum += texel(src, x, y);
  }
  put(dst, id, float4(sum / uint((y1 - y0) * (x1 - x0))));
}

kernel void nv12Main(ARGS) {
  if (id.x >= p.width || id.y >= p.height) return;
  float3 acc = float3(0, 0, 0);
  for (int j = 0; j < p.i0; ++j) {
    for (int i = 0; i < p.i0; ++i) {
      const int x = min(int(id.x) * p.i0 + i, int(p.srcW) - 1);
      const int y = min(int(id.y) * p.i0 + j, int(p.srcH) - 1);
      const float luma = src.read(uint2(x, y)).r;
      const float2 chroma = aux.read(uint2(x / 2, y / 2)).rg + p.f1;
      const float yv = (luma + p.f0) * p.f2;
      acc += saturate(float3(yv + p.f3 * chroma.y, yv - p.f4 * chroma.x - p.f5 * chroma.y, yv + p.f6 * chroma.x));
    }
  }
  put(dst, id, float4(floor(acc / float(p.i0 * p.i0) * 255.0f + 0.5f), 255.0f));
}

static float auxAt(SRC aux, constant Params& p, int i) {
  const int t = i >> 2;
  const float4 v = aux.read(uint2(t % int(p.auxW), t / int(p.auxW)));
  const int c = i & 3;
  return c == 0 ? v.x : (c == 1 ? v.y : (c == 2 ? v.z : v.w));
}
static int roundHalfAway(float v) {
  const float whole = trunc(v);
  const float frac = v - whole;
  return int(whole) + (frac >= 0.5f ? 1 : (frac <= -0.5f ? -1 : 0));
}

kernel void transMain(ARGS) {
  if (id.x >= p.width || id.y >= p.height) return;
  const int x = int(id.x), y = int(id.y);
  const int W = int(p.width), H = int(p.height);
  float4 o = float4(0.0f);
  if (p.kind == 1) {
    const int step = p.i0, gw = p.i1, gh = p.i2;
    const float invStep = 1.0f / float(step);
    const float gyf = float(y) * invStep;
    const int gy = min(gh - 2, int(gyf));
    const float fy = gyf - float(gy);
    const int cgx = min(gw - 2, x / step);
    const float fx = float(x) * invStep - float(cgx);
    const int a = gy * gw + cgx;
    const float d0 = auxAt(aux, p, a) + (auxAt(aux, p, a + 1) - auxAt(aux, p, a)) * fx;
    const float d1 = auxAt(aux, p, a + gw) + (auxAt(aux, p, a + gw + 1) - auxAt(aux, p, a + gw)) * fx;
    const float d = d0 + (d1 - d0) * fy;
    if (d > p.f0) {
      o = float4(texel(src, x, y));
    } else if (d >= -p.f1) {
      const int hb = gw * gh;
      const float h0 = auxAt(aux, p, hb + a) + (auxAt(aux, p, hb + a + 1) - auxAt(aux, p, hb + a)) * fx;
      const float h1 = auxAt(aux, p, hb + a + gw) + (auxAt(aux, p, hb + a + gw + 1) - auxAt(aux, p, hb + a + gw)) * fx;
      float hu = h0 + (h1 - h0) * fy;
      hu -= floor(hu);
      const int pb = hb * 2;
      const int wb = pb + 2048 * 4 + min(255, int(hu * 256.0f)) * 3;
      const float3 wc = float3(auxAt(aux, p, wb), auxAt(aux, p, wb + 1), auxAt(aux, p, wb + 2));
      const int pi = pb + clamp(int((d + p.f1) * p.f2 + 0.5f), 0, 2047) * 4;
      const float core = auxAt(aux, p, pi), hot = auxAt(aux, p, pi + 1);
      const float light = auxAt(aux, p, pi + 2), space = auxAt(aux, p, pi + 3);
      const float3 rim = wc + (255.0f - wc) * hot;
      if (d >= 0.0f) {
        const float3 s = float3(texel(src, x, y).rgb);
        o = float4(floor(min(float3(255.0f), s + (rim - s) * core + rim * light * 0.6f)), 255.0f);
      } else {
        const float alpha = light + space * (1.0f - light);
        if (alpha > 0.002f) {
          const float under = space * (1.0f - light);
          const float inv = 1.0f / alpha;
          o = float4(floor(min(float3(255.0f), (rim * light + float3(12.0f, 10.0f, 58.0f) * under) * inv)),
                     floor(clamp(alpha * 255.0f, 0.0f, 255.0f)));
        }
      }
    }
  } else if (p.kind == 2) {
    const int shard = p.i0;
    const int gx = x / shard, gy = y / shard;
    const int b = (gy * p.i1 + gx) * 8;
    const float gone = auxAt(aux, p, b);
    if (gone <= 0.0f) {
      o = float4(float3(texel(src, x, y).rgb), 255.0f);
    } else if (gone < 1.0f) {
      const float ox = auxAt(aux, p, b + 1), oy = auxAt(aux, p, b + 2);
      const float ca = auxAt(aux, p, b + 3), sa = auxAt(aux, p, b + 4);
      const float ccx = auxAt(aux, p, b + 5), ccy = auxAt(aux, p, b + 6);
      const float rx = float(x) - ccx, ry = float(y) - ccy;
      const int sx = roundHalfAway(ccx + rx * ca - ry * sa - ox);
      const int sy = roundHalfAway(ccy + rx * sa + ry * ca - oy);
      if (sx >= 0 && sx < W && sy >= 0 && sy < H) {
        const float3 s = float3(texel(src, sx, sy).rgb);
        const int edgeY = min(y - gy * shard, (gy + 1) * shard - 1 - y);
        const int edge = min(edgeY, min(x - gx * shard, (gx + 1) * shard - 1 - x));
        const float glint = clamp(1.0f - float(edge) / p.f0, 0.0f, 1.0f) * (0.55f * gone);
        o = float4(floor(min(float3(255.0f), s + (255.0f - s) * glint)),
                   floor(clamp((1.0f - gone) * 255.0f, 0.0f, 255.0f)));
      }
    }
  } else if (p.kind == 3) {
    const int step = p.i0, gw = p.i1;
    const float invStep = 1.0f / float(step);
    const float fy = float(y) * invStep;
    const int gy = int(fy);
    const float wy = fy - float(gy);
    const float fx = float(x) * invStep;
    const int gx = int(fx);
    const float wx = fx - float(gx);
    const int at = gy * gw + gx;
    const float c0 = auxAt(aux, p, at), c1 = auxAt(aux, p, at + 1);
    const float c2 = auxAt(aux, p, at + gw), c3 = auxAt(aux, p, at + gw + 1);
    const float top = c0 + (c1 - c0) * wx;
    const float bot = c2 + (c3 - c2) * wx;
    const float density = top + (bot - top) * wy;
    const float open = clamp((p.f0 - density) / p.f1 + 0.5f, 0.0f, 1.0f);
    const float keep = 1.0f - open;
    if (keep > 0.0f) {
      const float3 s = float3(texel(src, x, y).rgb);
      const float fringe = 4.0f * open * (1.0f - open) * 0.55f;
      o = float4(floor(min(float3(255.0f), s + (255.0f - s) * fringe)), floor(clamp(keep * 255.0f, 0.0f, 255.0f)));
    }
  } else if (p.kind == 4) {
    const float wisp = auxAt(aux, p, x);
    const float keep = clamp((wisp - float(y)) / p.f3, 0.0f, 1.0f);
    const int sy = lroundf(float(y) + p.f0);
    if (keep > 0.0f && sy < H) {
      const float3 s = float3(texel(src, x, clamp(sy, 0, H - 1)).rgb);
      const float luma = 0.299f * s.r + 0.587f * s.g + 0.114f * s.b;
      const float3 cold = float3(luma * 0.82f, luma * 0.90f, min(255.0f, luma * 1.12f + 10.0f));
      float3 c = s + (cold - s) * p.f1;
      const float bite = 4.0f * keep * (1.0f - keep) * 0.5f;
      c += (float3(235.0f, 240.0f, 255.0f) - c) * bite;
      o = float4(floor(clamp(c, float3(0.0f), float3(255.0f))), floor(clamp(keep * p.f2 * 255.0f, 0.0f, 255.0f)));
    }
  } else if (p.kind == 5) {
    // MATTE. Output-space source/field are straight RGBA8. Rational
    // pixel-centre aspect mapping, 16-bit luma and retained alpha match
    // core/matte_wipe.hpp exactly; the auxiliary float table is not used.
    const int mw = int(p.auxW), mh = int(p.auxH);
    const int layout = (p.i3 >> 1) & 3;
    const bool invert = (p.i3 & 1) != 0;
    const bool builtin = (p.i3 & 8) != 0;
    uint4 m = uint4(0u,0u,0u,0u);
    if (builtin) {
      const uint u = uint((2*x+1)*4096/(2*W));
      const uint v = uint((2*y+1)*4096/(2*H));
      const uint stripe = (u*3u+v*2u+((p.frame*23u)&4095u))&4095u;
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
      if (inside) m=texel(aux,mx,my);
    }
    const uint luma=(13933u*m.r+46871u*m.g+4731u*m.b+127u)/255u;
    const uint black=(luma*m.a+127u)/255u;
    const uint k=invert?65535u-black:black;
    // Inverse affine projection of the outgoing picture into output pixel
    // centres. No intermediate SDL renderer target (its commands may still
    // be unsubmitted when the compute pass runs). Match the ordinary
    // compositor's crop, rotation, flips and nearest/linear scale mode.
    const float dx=p.f4,dy=p.f5,dw=p.f6,dh=p.f7;
    const float rx=float(x)+0.5-(dx+dw*0.5), ry=float(y)+0.5-(dy+dh*0.5);
    float ux=(rx*p.f8+ry*p.f9)/dw+0.5;
    float uy=(-rx*p.f9+ry*p.f8)/dh+0.5;
    uint4 q=uint4(0u,0u,0u,(p.i3&16)!=0?255u:0u);
    if(ux>=0.0 && ux<1.0 && uy>=0.0 && uy<1.0) {
      if((p.i3&32)!=0) ux=1.0-ux;
      if((p.i3&64)!=0) uy=1.0-uy;
      const float sx=p.f0+ux*p.f2,sy=p.f1+uy*p.f3;
      const int sw=int(p.srcW),sh=int(p.srcH);
      if((p.i3&128)!=0) q=texel(src,clamp(int(sx),0,sw-1),clamp(int(sy),0,sh-1));
      else {
        const float fx=clamp(sx-0.5,0.0,float(sw-1)),fy=clamp(sy-0.5,0.0,float(sh-1));
        const int x0=int(fx),y0=int(fy),x1=min(x0+1,sw-1),y1=min(y0+1,sh-1);
        const float4 a=mix(float4(texel(src,x0,y0)),float4(texel(src,x1,y0)),fx-float(x0));
        const float4 b=mix(float4(texel(src,x0,y1)),float4(texel(src,x1,y1)),fx-float(x0));
        q=uint4(clamp(floor(mix(a,b,fy-float(y0))+0.5),float4(0.0f),float4(255.0f)));
      }
    }

    if (p.i2==2) q.a=0u;
    else if (p.i2!=0) {
      const int distance=int(k)-p.i0;
      if(p.i1==0) q.a=distance>=0?q.a:0u;
      else {
        const int span=2*p.i1;
        const int kept=clamp(distance+p.i1,0,span);
        q.a=uint((int(q.a)*kept+span/2)/span);
      }
    }
    o=float4(q);
  }
  put(dst, id, o);
}

#define STEREO_MAX 3840
#define STEREO_THREADS 64

kernel void stereoMain(SRC src [[texture(0)]], sampler srcSampler [[sampler(0)]],
                       SRC aux [[texture(1)]], sampler auxSampler [[sampler(1)]],
                       DST dst [[texture(2)]], constant Params& p [[buffer(0)]],
                       uint2 group [[threadgroup_position_in_grid]],
                       uint2 local [[thread_position_in_threadgroup]]) {
  threadgroup uint sLink[STEREO_MAX];
  threadgroup uint sCol[STEREO_MAX];
  threadgroup atomic_uint sHidden[STEREO_MAX / 32];
  const int y = int(group.y);
  const int W = int(p.width);
  const int lane = int(local.x);
  for (int x = lane; x < W; x += STEREO_THREADS) {
    const uint4 q = texel(src, x, y);
    sCol[x] = (54 * q.r + 183 * q.g + 19 * q.b) >> 8;
    sLink[x] = uint(x);
  }
  for (int b = lane; b < STEREO_MAX / 32; b += STEREO_THREADS) atomic_store_explicit(&sHidden[b], 0u, memory_order_relaxed);
  threadgroup_barrier(mem_flags::mem_threadgroup);
  if (p.f0 > 0.0f) {
    for (int x = lane; x < W; x += STEREO_THREADS) {
      const float v = float(sCol[x]);
      const float rise = 255.0f * 2.0f * (2.0f - p.f0 * v / 255.0f) / (p.f0 * p.f1);
      bool visible = true;
      float zt = v + rise;
      for (int t = 1; visible && zt < 255.0f; ++t) {
        visible = (x - t < 0 || float(sCol[x - t]) < zt) && (x + t >= W || float(sCol[x + t]) < zt);
        zt += rise;
      }
      if (!visible) atomic_fetch_or_explicit(&sHidden[x >> 5], 1u << uint(x & 31), memory_order_relaxed);
    }
  }
  threadgroup_barrier(mem_flags::mem_threadgroup);
  if (lane == 0) {
    for (int x = 0; x < W; ++x) {
      const float z = float(sCol[x]) / 255.0f;
      const int sep = int(floor((1.0f - p.f0 * z) * p.f1 / (2.0f - p.f0 * z) + 0.5f));
      int left = x - sep / 2;
      int right = left + sep;
      if (left < 0 || right >= W) continue;
      if (((atomic_load_explicit(&sHidden[x >> 5], memory_order_relaxed) >> uint(x & 31)) & 1u) != 0) continue;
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
    const uint cy = uint(y / p.i0);
    for (int x = W - 1; x >= 0; --x) {
      const int link = int(sLink[x]);
      if (link != x) {
        sCol[x] = sCol[link];
        continue;
      }
      uint h = (uint(x / p.i0) * 0x9E3779B1u) ^ (cy * 0x85EBCA77u) ^ (uint(p.i1) * 0xC2B2AE3Du);
      h ^= h >> 15;
      h *= 0x2C1B3C6Du;
      h ^= h >> 12;
      h *= 0x297A2D39u;
      h ^= h >> 15;
      const float grey = (h & 1u) != 0 ? 235.0f : 20.0f;
      const float3 c = floor(grey + (float3(float((h >> 8) & 255u), float((h >> 16) & 255u), float((h >> 24) & 255u)) - grey) * p.f2);
      sCol[x] = uint(c.r) | (uint(c.g) << 8) | (uint(c.b) << 16);
    }
  }
  threadgroup_barrier(mem_flags::mem_threadgroup);
  const int a = int(floor(p.amt * 256.0f + 0.5f));
  for (int x = lane; x < W; x += STEREO_THREADS) {
    const uint c = sCol[x];
    const int3 o = int3(int(c & 255u), int((c >> 8) & 255u), int((c >> 16) & 255u));
    const uint4 px = texel(src, x, y);
    int3 d = int3(px.rgb);
    d = p.amt >= 0.9995f ? o : d + (((o - d) * a) >> 8);
    put(dst, uint2(x, y), float4(float3(d), float(px.a)));
  }
}

// ---- TAPE: VHS from its causes (gpu_effects.hlsl tapeMain, line for line) --
static float tapeHash(uint n) {
  n = (n ^ 61u) ^ (n >> 16); n = n + (n << 3); n = n ^ (n >> 4); n *= 0x27d4eb2du; n = n ^ (n >> 15);
  return float(n) / 4294967296.0f;
}
static float tapeLuma(SRC src, int x, int y) {
  const uint4 q = texel(src, x, y);
  return (0.299f * q.r + 0.587f * q.g + 0.114f * q.b) / 255.0f;
}
static float tapeBoxY(SRC src, constant Params& p, int xc, int y, float sh, int blur) {
  const int W = int(p.width);
  const int x0 = clamp(xc - blur, 0, W - 1), x1 = clamp(xc + blur, 0, W - 1);
  float a = 0.0f;
  for (int x = x0; x <= x1; ++x) a += tapeLuma(src, clamp(int(round(float(x) - sh)), 0, W - 1), y);
  return a / float(x1 - x0 + 1);
}
kernel void tapeMain(ARGS) {
  if (id.x >= p.width || id.y >= p.height) return;
  const int x = int(id.x), y = int(id.y);
  const int W = int(p.width), H = int(p.height);
  const float s = p.f8, t = p.f7;
  const uint frame = p.frame;
  const int gens = int(tabAt(p, 0)), interference = int(tabAt(p, 1));
  const int noiseCell = int(tabAt(p, 2)), noiseCell2 = int(tabAt(p, 3));
  const float wobble = sin(t * 2.1f + float(y) * 0.03f / s) * 0.6f + sin(t * 0.7f + float(y) * 0.011f / s) * 0.8f;
  float sh = wobble * (0.3f + p.f9 * 2.5f) * p.f11;
  const float top = max(0.0f, 1.0f - float(y) / (float(H) * 0.12f));
  sh += top * top * (2.0f + p.f9 * 14.0f) * sin(t * 0.9f);
  if (float(y) > float(H) - 7.0f * s) sh += (6.0f + p.f10 * 18.0f) * (0.5f + 0.5f * tapeHash(frame * 31u + uint(y)));
  sh *= s;
  const float yb = tapeBoxY(src, p, x, y, sh, p.i0);
  const float yl = tapeBoxY(src, p, max(0, x - p.i1), y, sh, p.i0);
  const float yr = tapeBoxY(src, p, min(W - 1, x + p.i1), y, sh, p.i0);
  float yy = yb + (yb - (yl + yr) * 0.5f) * p.f0 * 2.0f;
  const int cx = int(round(float(x) - sh - float(p.i3)));
  const int c0 = clamp(cx - p.i2, 0, W - 1), c1 = clamp(cx + p.i2, 0, W - 1);
  float ia = 0.0f, qa = 0.0f;
  for (int k = c0; k <= c1; ++k) {
    const float3 c = float3(texel(src, k, y).rgb) / 255.0f;
    ia += 0.596f * c.r - 0.274f * c.g - 0.322f * c.b;
    qa += 0.211f * c.r - 0.523f * c.g + 0.312f * c.b;
  }
  ia /= float(c1 - c0 + 1);
  qa /= float(c1 - c0 + 1);
  const float inBand = max(0.0f, 1.0f - abs(float(y) - p.f4) / p.f5) * p.f14;
  const float keep = (1.0f - inBand * 0.8f) * (1.0f - float(gens) * 0.08f);
  float ii = (ia * p.f2 - qa * p.f3) * keep, qq = (ia * p.f3 + qa * p.f2) * keep;
  const float humK = 1.0f - p.f6 * (0.5f + 0.5f * sin(float(y) / float(H) * 6.2831853f * 1.5f - t * 1.2f));
  const uint pix = uint(y) * uint(W) + uint(x);
  const float n1 = (tapeHash(frame * 7919u + uint(y) * 1009u + uint(x / noiseCell)) - 0.5f) * 0.55f +
                   (tapeHash(frame * 7919u + uint(y) * 1009u + uint(x / noiseCell2) + 50000u) - 0.5f) * 0.3f +
                   (tapeHash(frame * 131u + pix * 3u) - 0.5f) * 0.15f;
  yy += n1 * p.f1 * 2.0f + n1 * inBand * 0.9f;
  const float cn = (tapeHash(frame * 104729u + (pix >> 2)) - 0.5f) * (0.02f + p.f12 * 0.06f) * p.f11 * p.f13;
  ii += cn; qq -= cn * 0.7f;
  const bool drop = tapeHash(frame * 977u + uint(y) * 131u) < p.f12 * p.f12 * 0.25f * p.f11;
  const int dStart = int(tapeHash(frame * 13u + uint(y) * 7u) * float(W));
  const int dLen = int((6.0f + tapeHash(frame * 3u + uint(y)) * 60.0f * (0.3f + p.f12)) * s);
  if (drop && x >= dStart && x < dStart + dLen) {
    yy = tapeLuma(src, x, max(0, y - 1));
    if (float(x) < float(dStart) + 3.0f * s) yy = 1.0f;
  }
  if (interference == 1) {
    const float burst = sin(t * 3.0f) > 0.6f ? 1.0f : 0.0f;
    yy += burst * 0.12f * sin(float(x) * 0.9f / s + float(y) * 2.3f / s + t * 90.0f) *
          (tapeHash(uint(float(y) / max(1.0f, 2.0f * s)) + frame) > 0.4f ? 1.0f : 0.0f);
  } else if (interference == 2) {
    yy += 0.05f * sin((float(x) + float(y) * 1.7f) * 0.55f / s + t * 40.0f) * sin(float(y) * 0.2f / s);
  } else if (interference == 3) {
    yy += 0.07f * sin(float(x) * 0.3f / s + t * 8.0f + sin(float(y) * 0.05f / s + t) * 4.0f);
  }
  yy *= humK;
  const float3 rgb = float3(yy + 0.956f * ii + 0.621f * qq, yy - 0.272f * ii - 0.647f * qq, yy - 1.106f * ii + 1.703f * qq);
  const int3 v = int3(clamp(rgb * 255.0f, 0.0f, 255.0f));   // truncated, as clamp8 does
  const uint4 o = texel(src, x, y);
  const int a256 = int(round(p.amt * 256.0f));
  const int3 d = int3(o.rgb) + (((v - int3(o.rgb)) * a256) >> 8);
  put(dst, id, float4(float3(d), float(o.a)));
}

// ---- CIRCUIT BEND (gpu_effects.hlsl bendMain, line for line) -----------------
static int bendShift(constant Params& p, int y) {
  const uint band = uint(y / p.i3);
  const uint tf = p.frame / 4u;
  if (tapeHash(tf * 7919u + band * 31u) >= p.f3) return 0;
  return int(round((tapeHash(tf * 104729u + band * 17u + 1u) - 0.5f) * p.f4));
}
static float bendLuma(SRC src, constant Params& p, int x, int y, int sh) {
  const uint4 q = texel(src, clamp(x - sh, 0, int(p.width) - 1), y);
  return (0.299f * q.r + 0.587f * q.g + 0.114f * q.b) / 255.0f;
}
kernel void bendMain(ARGS) {
  if (id.x >= p.width || id.y >= p.height) return;
  const int x = int(id.x), y = int(id.y);
  const int W = int(p.width), H = int(p.height);
  const int sh = bendShift(p, y);
  float ring = 0.0f;
  for (int k = 1; k <= 16; ++k) {
    const int xa = clamp(x - k * p.i2, 0, W - 1);
    const int xb = clamp(x - (k + 1) * p.i2, 0, W - 1);
    ring += (bendLuma(src, p, xa, y, sh) - bendLuma(src, p, xb, y, sh)) * tabAt(p, uint(k - 1));
  }
  const int by = min(H - 1, (y / p.i1) * p.i1 + p.i1 / 2);
  const int bx = min(W - 1, (x / p.i1) * p.i1 + p.i1 / 2);
  const float yb = bendLuma(src, p, bx, by, bendShift(p, by));
  const float yf = clamp(bendLuma(src, p, x, y, sh) + p.f1 * ring, 0.0f, 1.0f);
  const int band = min(p.i0 - 1, int(floor(yb * float(p.i0))));
  float hue = float(band) * 0.618034f + p.f0 + ring * p.f2;
  hue -= floor(hue);
  const float h6 = hue * 6.0f;
  const int sector = min(5, int(floor(h6)));
  const float fr = h6 - float(sector);
  const float lo = 1.0f - 0.9f, dn = 1.0f - 0.9f * fr, up = 1.0f - 0.9f * (1.0f - fr);
  float3 c = float3(1.0f, lo, dn);
  if (sector == 0) c = float3(1.0f, up, lo);
  else if (sector == 1) c = float3(dn, 1.0f, lo);
  else if (sector == 2) c = float3(lo, 1.0f, up);
  else if (sector == 3) c = float3(lo, dn, 1.0f);
  else if (sector == 4) c = float3(up, lo, 1.0f);
  const float bright = 0.6f + 0.5f * yf;
  const float white = 0.35f * yf * yf;
  const float3 rgb = c * bright * (1.0f - white) + white;
  const int3 v = int3(clamp(rgb * 255.0f, 0.0f, 255.0f));   // truncated, as clamp8 does
  const uint4 o = texel(src, x, y);
  const int a256 = int(round(p.amt * 256.0f));
  const int3 d = int3(o.rgb) + (((v - int3(o.rgb)) * a256) >> 8);
  put(dst, id, float4(float3(d), float(o.a)));
}

// ---- MELT (gpu_effects.hlsl meltInit / meltStep / meltShow, line for line) --
static float meltSpeed(constant Params& p, int b) {
  const float fb = float(b);
  const float n = 0.5f + 0.5f * (sin(fb * p.f3 + p.f1 * 0.03f) * 0.5f + sin(fb * p.f3 * 2.31f + 1.7f - p.f1 * 0.02f) * 0.3f +
                                 sin(fb * p.f3 * 5.17f + 4.2f + p.f1 * 0.01f) * 0.2f);
  const float ch = pow(max(0.0f, (n - p.f6) / (1.0f - p.f6)), 2.0f);
  const float surge = 0.45f + 0.55f * max(0.0f, sin(p.f1 * 1.7f + fb * p.f7));
  return p.pA * (0.03f + ch * 4.0f * surge);
}
static int2 meltXY(constant Params& p, int a, int b) {
  if (p.i0 == 0) return int2(b, a);
  if (p.i0 == 1) return int2(b, int(p.height) - 1 - a);
  return int2(a, b);
}
static float3 meltShrunk(SRC src, constant Params& p, int kx, int ky) {
  const int x = min(int(p.srcW) - 1, kx * 2), y = min(int(p.srcH) - 1, ky * 2);
  const int x1 = min(int(p.srcW) - 1, x + 1), y1 = min(int(p.srcH) - 1, y + 1);
  return (float3(texel(src, x, y).rgb) + float3(texel(src, x1, y).rgb) + float3(texel(src, x, y1).rgb) +
          float3(texel(src, x1, y1).rgb)) * 0.25f;
}
static float3 meltKeptLoad(SRC aux, constant Params& p, int a, int b) {
  const int2 at = meltXY(p, clamp(a, 0, p.i2 - 1), clamp(b, 0, p.i3 - 1));
  return aux.read(uint2(at)).rgb * 255.0f;
}
static float3 meltKeptAt(SRC aux, constant Params& p, float a, float b) {
  a = clamp(a, 0.0f, float(p.i2) - 1.001f);
  b = clamp(b, 0.0f, float(p.i3) - 1.001f);
  const int ia = int(a), ib = int(b);
  const float fa = a - float(ia), fb = b - float(ib);
  return (meltKeptLoad(aux, p, ia, ib) * (1.0f - fb) + meltKeptLoad(aux, p, ia, ib + 1) * fb) * (1.0f - fa) +
         (meltKeptLoad(aux, p, ia + 1, ib) * (1.0f - fb) + meltKeptLoad(aux, p, ia + 1, ib + 1) * fb) * fa;
}
static float meltDither(uint2 at, uint frame, uint c) {
  uint n = at.x * 0x9E3779B1u ^ at.y * 0x85EBCA77u ^ (frame + c * 7919u) * 0xC2B2AE3Du;
  n ^= n >> 15; n *= 0x2C1B3C6Du; n ^= n >> 12; n *= 0x297A2D39u; n ^= n >> 15;
  return float(n) / 4294967296.0f - 0.5f;
}
kernel void meltInitMain(ARGS) {
  if (id.x >= p.width || id.y >= p.height) return;
  put(dst, id, float4(meltShrunk(src, p, int(id.x), int(id.y)), 255.0f));
}
kernel void meltStepMain(ARGS) {
  if (id.x >= p.width || id.y >= p.height) return;
  const int kx = int(id.x), ky = int(id.y);
  int a, b;
  if (p.i0 == 0) { a = ky; b = kx; } else if (p.i0 == 1) { a = int(p.height) - 1 - ky; b = kx; } else { a = kx; b = ky; }
  const float3 up = meltKeptLoad(aux, p, max(0, a - 1), b);
  const float m = (up.r + up.g + up.b) / (3.0f * 255.0f);
  const float v = meltSpeed(p, b) * (0.35f + 0.65f * min(1.0f, m * 2.0f));
  const float slope = (meltSpeed(p, min(p.i3 - 1, b + 1)) - meltSpeed(p, max(0, b - 1))) * 0.5f;
  const float3 moved = meltKeptAt(aux, p, float(a) - v * p.f2,
                                  float(b) - clamp(slope * p.f4 * 0.12f * min(1.0f, v), -0.3f, 0.3f));
  const float3 now = meltShrunk(src, p, kx, ky);
  float3 next;
  if (p.i1 == 2) {
    const float fa = float(a), fb = float(b);
    const float flowN = 0.5f + 0.5f * (sin(fb * p.f3 * 0.35f + fa * p.f3 * 0.2f + p.f1 * 0.4f) * 0.6f +
                                       sin(fb * p.f3 * 0.9f - fa * p.f3 * 0.15f - p.f1 * 0.3f) * 0.4f);
    const float lv = p.pA * (0.12f + 0.8f * flowN) * (0.4f + 0.6f * min(1.0f, m * 2.0f));
    const float side = p.pA * 0.35f * sin(fa * p.f3 * 0.5f + fb * p.f3 * 0.27f + p.f1 * 0.7f);
    const float3 lm = meltKeptAt(aux, p, fa - lv * p.f2, fb - side);
    next = lm + (now - lm) * (0.02f + p.pD * 0.2f);
  } else if (p.i1 == 1) {
    const float w = min(1.0f, v * 1.5f);
    const float3 settled = moved + (now - moved) * (1.0f - p.f5);
    next = now + (settled - now) * w;
  } else {
    next = max(now * (1.0f - min(1.0f, v * 0.25f)), moved * p.f5);
  }
  const float3 d = float3(meltDither(id, p.frame, 0u), meltDither(id, p.frame, 1u), meltDither(id, p.frame, 2u));
  put(dst, id, float4(clamp(round(next + d), 0.0f, 255.0f), 255.0f));
}
static float meltKL(SRC aux, constant Params& p, int xx, int yy) {
  xx = clamp(xx, 0, int(p.auxW) - 1); yy = clamp(yy, 0, int(p.auxH) - 1);
  const float3 q = aux.read(uint2(xx, yy)).rgb * 255.0f;
  return (q.r + q.g + q.b) / (3.0f * 255.0f);
}
static float meltLb(SRC aux, constant Params& p, int xx, int yy, int hs) {
  return (meltKL(aux, p, xx, yy) + meltKL(aux, p, xx - hs, yy) + meltKL(aux, p, xx + hs, yy) +
          meltKL(aux, p, xx, yy - hs) + meltKL(aux, p, xx, yy + hs)) / 5.0f;
}
// cue_effects.hpp detail::meltLiquidSurface, line for line.
static void meltLiquidSurface(float hx, float hy, float h, float t, float gloss, thread float* s) {
  const float nx = clamp(hx * 10.0f, -1.5f, 1.5f), ny = clamp(hy * 10.0f, -1.5f, 1.5f);
  const float len = sqrt(nx * nx + ny * ny + 1.0f);
  const float nnx = -nx / len, nny = -ny / len, nz = 1.0f / len;
  const float lx = -0.3499f, ly = -0.5997f, lz = 0.7197f;
  const float ndl = nnx * lx + nny * ly + nz * lz;
  const float rz = 2.0f * ndl * nz - lz;
  const float spec = pow(max(0.0f, rz), 24.0f) * gloss;
  const float fres = 1.0f - nz;
  const float film = h * 1.6f + (nx + ny) * 0.12f + t * 0.05f;
  s[0] = nx; s[1] = ny; s[2] = spec;
  s[3] = clamp(max(0.0f, fres - 0.25f) * 0.8f * gloss + spec * 0.6f, 0.0f, 0.35f);
  s[4] = 0.5f + 0.5f * cos(6.283185307179586f * (film + 0.0f));
  s[5] = 0.5f + 0.5f * cos(6.283185307179586f * (film + 0.33f));
  s[6] = 0.5f + 0.5f * cos(6.283185307179586f * (film + 0.67f));
}
kernel void meltShowMain(ARGS) {
  if (id.x >= p.width || id.y >= p.height) return;
  const int x = int(id.x), y = int(id.y);
  const int KW = int(p.auxW), KH = int(p.auxH);
  const float gxk = min(float(KW) - 1.001f, float(x) * 0.5f), gyk = min(float(KH) - 1.001f, float(y) * 0.5f);
  const int kx = int(gxk), ky = int(gyk);
  if (p.i1 == 2) {
    const int R = p.i2, hs = p.i2;
    float s[7];
    meltLiquidSurface(meltLb(aux, p, kx + R, ky, hs) - meltLb(aux, p, kx - R, ky, hs),
                      meltLb(aux, p, kx, ky + R, hs) - meltLb(aux, p, kx, ky - R, hs),
                      meltLb(aux, p, kx, ky, hs), p.f1, p.f0, s);
    const float sx = clamp(gxk + s[0] * p.f4, 0.0f, float(KW) - 1.001f);
    const float sy = clamp(gyk + s[1] * p.f4, 0.0f, float(KH) - 1.001f);
    const int ix = int(sx), iy = int(sy);
    const float fx3 = sx - float(ix), fy3 = sy - float(iy);
    const float3 q00 = aux.read(uint2(ix, iy)).rgb * 255.0f, q10 = aux.read(uint2(min(KW - 1, ix + 1), iy)).rgb * 255.0f;
    const float3 q01 = aux.read(uint2(ix, min(KH - 1, iy + 1))).rgb * 255.0f;
    const float3 q11 = aux.read(uint2(min(KW - 1, ix + 1), min(KH - 1, iy + 1))).rgb * 255.0f;
    const float3 refracted = (q00 * (1.0f - fx3) + q10 * fx3) * (1.0f - fy3) + (q01 * (1.0f - fx3) + q11 * fx3) * fy3;
    const float3 col = refracted * (1.0f - s[3]) + float3(s[4], s[5], s[6]) * 255.0f * s[3] * 0.95f + s[2] * 255.0f * 0.9f;
    const int3 lvv = int3(clamp(col, 0.0f, 255.0f));
    const uint4 lo = texel(src, x, y);
    const int la = int(round(p.amt * 256.0f));
    put(dst, id, float4(float3(int3(lo.rgb) + (((lvv - int3(lo.rgb)) * la) >> 8)), float(lo.a)));
    return;
  }
  const float fx = gxk - float(kx), fy = gyk - float(ky);
  const float3 k00 = aux.read(uint2(kx, ky)).rgb * 255.0f, k10 = aux.read(uint2(min(KW - 1, kx + 1), ky)).rgb * 255.0f;
  const float3 k01 = aux.read(uint2(kx, min(KH - 1, ky + 1))).rgb * 255.0f;
  const float3 k11 = aux.read(uint2(min(KW - 1, kx + 1), min(KH - 1, ky + 1))).rgb * 255.0f;
  const float3 kv = (k00 * (1.0f - fx) + k10 * fx) * (1.0f - fy) + (k01 * (1.0f - fx) + k11 * fx) * fy;
  const float3 w3 = float3(1.0f / (3.0f * 255.0f));
  const float ld = dot(aux.read(uint2(kx, min(KH - 1, ky + 1))).rgb * 255.0f, w3);
  const float lu = dot(aux.read(uint2(kx, max(0, ky - 1))).rgb * 255.0f, w3);
  const float lr = dot(aux.read(uint2(min(KW - 1, kx + 1), ky)).rgb * 255.0f, w3);
  const float ll = dot(aux.read(uint2(max(0, kx - 1), ky)).rgb * 255.0f, w3);
  const float gy = (ld - lu) * 3.0f, gx = (lr - ll) * 3.0f;
  const float face = max(0.0f, -gy * 0.8f - gx * 0.3f);
  const float spec = pow(min(1.0f, face * 1.4f), 3.0f) * p.f0 * 255.0f;
  const float shade = 1.0f - min(0.5f, abs(gx) * 0.35f * p.f0);
  const int3 v = int3(clamp(kv * shade + spec * (0.55f + kv / 255.0f * 0.45f), 0.0f, 255.0f));
  const uint4 o = texel(src, x, y);
  const int a256 = int(round(p.amt * 256.0f));
  const int3 d = int3(o.rgb) + (((v - int3(o.rgb)) * a256) >> 8);
  put(dst, id, float4(float3(d), float(o.a)));
}

// ---- LUMIA TRACED ON THE CARD (gpu_effects.hlsl lumia*Main, line for line) -
#define LUMIA_FIXED 4096.0f
#define LARGS ARGS, device atomic_uint* lumiaAccum [[buffer(1)]], device float4* lumiaA [[buffer(2)]], \
              device float4* lumiaB [[buffer(3)]], device float4* lumiaCore [[buffer(4)]], \
              device float4* lumiaShown [[buffer(5)]]
static void lumiaAdd(device atomic_uint* acc, int at, float v) {
  atomic_fetch_add_explicit(&acc[at], uint(v * LUMIA_FIXED + 0.5f), memory_order_relaxed);
}
static void lumiaSplat(device atomic_uint* acc, constant Params& p, float x, float y, int c0, int nc, float3 e) {
  if (!(x >= 0.0f && y >= 0.0f)) return;
  const int SW = int(p.srcW), SH = int(p.srcH);
  const int ix = int(x), iy = int(y);
  if (ix >= SW - 1 || iy >= SH - 1) return;
  const float fx = x - float(ix), fy = y - float(iy);
  const int at = (iy * SW + ix) * 4 + c0;
  const int down = SW * 4;
  for (int c = 0; c < nc; ++c) {
    lumiaAdd(acc, at + c, (1.0f - fx) * (1.0f - fy) * e[c]);
    lumiaAdd(acc, at + 4 + c, fx * (1.0f - fy) * e[c]);
    lumiaAdd(acc, at + down + c, (1.0f - fx) * fy * e[c]);
    lumiaAdd(acc, at + down + 4 + c, fx * fy * e[c]);
  }
}
kernel void lumiaClearMain(LARGS) {
  if (id.x >= p.srcW || id.y >= p.srcH) return;
  const int i = int(id.y * p.srcW + id.x);
  for (int c = 0; c < 4; ++c) atomic_store_explicit(&lumiaAccum[i * 4 + c], 0u, memory_order_relaxed);
  lumiaShown[i] = float4(0.0f);
}
kernel void lumiaWaterMain(LARGS) {
  if (int(id.x) >= p.i0 || int(id.y) >= p.i1) return;
  const float u = (float(id.x) + 0.5f) / float(p.i0), v = (float(id.y) + 0.5f) / float(p.i1);
  const float x = u * 2.0f * p.f0, y = v * 2.0f * p.f0;
  const float inner = 3.0f * y + p.f2;
  const float ca = cos(9.0f * x + p.f3 + sin(inner) * 1.5f);
  const float cb = cos(11.0f * y - p.f4 + 2.0f * x);
  const float cc = cos((x - y) * 7.0f + p.f5);
  const float cd = cos(17.0f * x + 5.0f * y - p.f6);
  const float gx = 2.25f * ca + 0.4f * cb + 1.26f * cc + 1.36f * cd;
  const float gy = 1.125f * cos(inner) * ca + 2.2f * cb - 1.26f * cc + 0.4f * cd;
  lumiaSplat(lumiaAccum, p, (u + gx * p.f1) * float(p.srcW), (v + gy * p.f1) * float(p.srcH), 3, 1,
             float3(1.0f, 0.0f, 0.0f));
}
kernel void lumiaPrismMain(LARGS) {
  if (int(id.x) >= p.i0 || int(id.y) >= p.i1 * p.i2) return;
  const int bi = int(id.y) / p.i1, j = int(id.y) % p.i1;
  const float u = (float(id.x) + 0.5f) / float(p.i0), v = (float(j) + 0.5f) / float(p.i1);
  const float x = u * 3.0f, y = v * 2.0f;
  const uint b = uint(bi * 10);
  const float ca = cos(x * 2.3f + tabAt(p, b + 4));
  const float cb = cos(y * 2.9f - tabAt(p, b + 5) + x * 0.8f);
  const float cc = cos((x + y) * 1.7f + tabAt(p, b + 6));
  float gx = 1.38f * ca + 0.4f * cb + 0.51f * cc;
  float gy = 1.45f * cb + 0.51f * cc;
  if (p.f0 > 0.0f) {
    const float xj = v * 3.0f + 7.0f, yj = u * 2.0f + 3.0f;
    const float ja = cos(xj * 2.3f + tabAt(p, b + 7));
    const float jb = cos(yj * 2.9f - tabAt(p, b + 8) + xj * 0.8f);
    const float jc = cos((xj + yj) * 1.7f + tabAt(p, b + 9));
    gx += (1.45f * jb + 0.51f * jc) * p.f0;
    gy += (1.38f * ja + 0.4f * jb + 0.51f * jc) * p.f0;
  }
  const float kd = tabAt(p, b + 3);
  lumiaSplat(lumiaAccum, p, (u + gx * kd) * float(p.srcW), (v + gy * kd) * float(p.srcH), 0, 3,
             float3(tabAt(p, b), tabAt(p, b + 1), tabAt(p, b + 2)));
}
kernel void lumiaResolveMain(LARGS) {
  if (id.x >= p.srcW || id.y >= p.srcH) return;
  const int i = int(id.y * p.srcW + id.x);
  const float3 prism = float3(float(atomic_load_explicit(&lumiaAccum[i * 4], memory_order_relaxed)),
                              float(atomic_load_explicit(&lumiaAccum[i * 4 + 1], memory_order_relaxed)),
                              float(atomic_load_explicit(&lumiaAccum[i * 4 + 2], memory_order_relaxed))) /
                       LUMIA_FIXED;
  const float water = float(atomic_load_explicit(&lumiaAccum[i * 4 + 3], memory_order_relaxed)) / LUMIA_FIXED;
  for (int c = 0; c < 4; ++c) atomic_store_explicit(&lumiaAccum[i * 4 + c], 0u, memory_order_relaxed);
  const float3 pr = max(float3(0.0f), prism - p.f1 * 1.25f) * p.f3;
  lumiaA[i] = float4(pr, max(0.0f, water / p.f0 - 0.9f) * p.f2);
  lumiaCore[i] = float4(pr, 0.0f);
}
kernel void lumiaBlurMain(LARGS) {
  if (id.x >= p.srcW || id.y >= p.srcH) return;
  const int W = int(p.srcW), H = int(p.srcH), x = int(id.x), y = int(id.y);
  const int r = max(p.i0, p.i1);
  float3 rgb = float3(0.0f);
  float a = 0.0f;
  for (int k = -r; k <= r; ++k) {
    const int xx = p.i2 == 0 ? clamp(x + k, 0, W - 1) : x;
    const int yy = p.i2 == 0 ? y : clamp(y + k, 0, H - 1);
    const float4 s = p.i3 == 0 ? lumiaA[yy * W + xx] : lumiaB[yy * W + xx];
    if (abs(k) <= p.i0) rgb += s.rgb;
    if (abs(k) <= p.i1) a += s.a;
  }
  const float4 o = float4(rgb / float(2 * p.i0 + 1), a / float(2 * p.i1 + 1));
  if (p.i3 == 0) lumiaB[y * W + x] = o; else lumiaA[y * W + x] = o;
}
kernel void lumiaTrailMain(LARGS) {
  if (id.x >= p.srcW || id.y >= p.srcH) return;
  const int i = int(id.y * p.srcW + id.x);
  const float4 prev = p.i0 != 0 ? float4(0.0f) : lumiaShown[i];
  const float4 blurred = lumiaA[i];
  float4 o = float4(prev.rgb * p.f1 + (blurred.rgb * p.f0 + lumiaCore[i].rgb * 0.5f) * p.f2,
                    prev.a * p.f1 + blurred.a * p.f2);
  o *= step(float4(1.0f / 4096.0f), o);
  lumiaShown[i] = o;
}

// ---- GENERATED SOURCES (gpu_effects.hlsl sourceMain, line for line) -------
static float4 lumiaAt(device float4* shown, constant Params& p, int x, int y) {
  return shown[y * int(p.srcW) + x];
}
kernel void sourceMain(LARGS) {
  if (id.x >= p.width || id.y >= p.height) return;
  const int SW = int(p.srcW), SH = int(p.srcH);
  const float cx = float(p.width) * 0.5f, cy = float(p.height) * 0.5f;
  float nx = (float(id.x) + 0.5f - cx) / cx;
  const float ny0 = (float(id.y) + 0.5f - cy) / cy;
  const float nxx = nx * nx, nyy = ny0 * ny0;
  const float r2 = min(2.0f, nxx * 0.5f + nyy * 1.05f);
  const float rim = max(0.0f, 1.0f - pow(r2, p.f5 * 0.5f));
  const float barrel = 1.0f + p.f3 * (nxx * 0.55f + nyy);
  nx *= barrel;
  float ny = ny0 * barrel;
  const float rx = nx * p.f1 - ny * p.f2 / p.f0, ry = nx * p.f2 * p.f0 + ny * p.f1;
  nx = rx;
  ny = ry;
  float sxx, syy;
  float seam = 1.0f;
  if (p.i0 == 1 && p.i1 > 0) {
    const float wedge = 3.14159265358979f / float(p.i1 + 1);
    float ang = atan2(ny, nx * p.f0);
    const float r = sqrt(nx * nx * p.f0 * p.f0 + ny * ny) * 0.45f;
    ang -= 2.0f * wedge * floor(ang / (2.0f * wedge));
    if (ang > wedge) ang = 2.0f * wedge - ang;
    sxx = ang / wedge;
    syy = r;
  } else {
    float sy;
    if (p.i2 != 0) {
      sy = fabs(ny);
      seam = clamp(sy * 6.0f - 0.15f, 0.0f, 1.0f);
    } else {
      sy = ny * 0.5f + 0.5f;
    }
    const float sx = fabs(nx);
    syy = sy;
    if (p.i0 == 0 && p.i1 > 0) {
      const float t = sx * (float(p.i1) + 0.5f) / (1.15f - min(1.1f, sx * 0.35f));
      const int tile = int(t);
      float f = t - float(tile);
      if ((tile & 1) != 0) f = 1.0f - f;
      const int k = min(tile, 63);
      const float ca = tabAt(p, uint(k * 2)), sa = tabAt(p, uint(k * 2 + 1));
      const float qx = f - 0.5f, qy = sy - 0.5f;
      sxx = qx * ca - qy * sa + 0.5f;
      syy = qx * sa + qy * ca + 0.5f;
    } else {
      sxx = 0.5f + nx * 0.5f;
    }
  }
  const float fold = sxx - 2.0f * floor(sxx * 0.5f);
  const float su = min(0.9999f, fold > 1.0f ? 2.0f - fold : fold);
  const float fxs = max(0.0f, su * float(SW) - 0.5f);
  const float fys = max(0.0f, clamp(syy, 0.0f, 0.999f) * float(SH) - 0.5f);
  const int x0 = min(int(fxs), SW - 1), y0 = min(int(fys), SH - 1);
  const float tx = fxs - float(x0), ty = fys - float(y0);
  const int x1 = min(x0 + 1, SW - 1), y1 = min(y0 + 1, SH - 1);
  const float4 v = (lumiaAt(lumiaShown, p, x0, y0) * (1.0f - tx) + lumiaAt(lumiaShown, p, x1, y0) * tx) *
                       (1.0f - ty) +
                   (lumiaAt(lumiaShown, p, x0, y1) * (1.0f - tx) + lumiaAt(lumiaShown, p, x1, y1) * tx) * ty;
  const float fade = rim * seam * p.f4;
  const float3 light = min(float3(12.0f), (v.rgb + v.a * float3(0.55f, 0.75f, 1.0f)) * fade);
  put(dst, id, float4(floor(255.0f * (1.0f - exp(-light * 0.9f)) + 0.5f), 255.0f));
}

// ---- AN ILLUSION (gpu_effects.hlsl illusionMain, line for line) ------------
static float3 illusionInk(constant Params& p, int k) {
  return float3(tabAt(p, uint(k * 3)), tabAt(p, uint(k * 3 + 1)), tabAt(p, uint(k * 3 + 2)));
}
static float illusionCover(float u, float v, float a, float b) {
  const float q = sqrt((u * u) / (a * a) + (v * v) / (b * b));
  return clamp((1.0f - q) * min(a, b) + 0.5f, 0.0f, 1.0f);
}
static int illusionRound(float v) { return int(sign(v) * floor(fabs(v) + 0.5f)); }
kernel void illusionMain(LARGS) {
  if (id.x >= p.width || id.y >= p.height) return;
  const float W = float(p.width), H = float(p.height);
  const float S = min(W, H);
  const float size = tabAt(p, 12), count = tabAt(p, 13), edge = tabAt(p, 14);
  const float cx = tabAt(p, 15) * W, cy = tabAt(p, 16) * H, tone = tabAt(p, 17), t = tabAt(p, 18);
  const float px = float(id.x) + 0.5f, py = float(id.y) + 0.5f;
  float3 col;
  if (p.i0 == 0) {
    const float pitch = S / (6.0f + count * 34.0f);
    const float rowH = pitch * 0.866f;
    const float rx = pitch * 0.5f * (0.45f + 0.55f * size);
    const float aspect = p.i1 == 0 ? 0.53f : (p.i1 == 1 ? 0.75f : 1.0f);
    const float ry = rx * aspect;
    const float e = rx * (0.05f + 0.3f * edge);
    // ROTATION: the pixel turned back into the field's own frame (tab 26).
    const float rot = tabAt(p, 26);
    const float cr = cos(rot), sr = sin(rot);
    const float qx = cx + (px - cx) * cr + (py - cy) * sr;
    const float qy = cy - (px - cx) * sr + (py - cy) * cr;
    const int r0 = int(floor((qy - 0.5f) / rowH)) + 1;
    float bestD = 1e30f, bx = 0.0f, by = 0.0f;
    for (int r = r0 - 1; r <= r0 + 1; ++r) {
      const float off = ((r - 1) & 1) != 0 ? pitch * 0.5f : 0.0f;
      const int c = illusionRound((qx - off) / pitch) + 1;
      const float ex = float(c - 1) * pitch + off, ey = float(r - 1) * rowH;
      const float d = (qx - ex) * (qx - ex) + (qy - ey) * (qy - ey);
      if (d < bestD) { bestD = d; bx = ex; by = ey; }
    }
    const float ddx = bx - cx, ddy = by - cy;
    const float radial = atan2(ddy, ddx);
    float a = p.i2 == 0 ? radial + 1.5707963f
            : (p.i2 == 1 ? radial : (p.i2 == 2 ? radial + 3.14159265f : sin(ddy / S * 12.0f + t) * 1.2f));
    if (p.i2 != 3) a += t;
    if (p.i3 != 0) a += 3.14159265f;
    const float ca = cos(a), sa = sin(a);
    const float dx = qx - bx, dy = qy - by;
    const float u = dx * ca + dy * sa, v = -dx * sa + dy * ca;
    col = illusionInk(p, 3);
    col += (float3(0.0f) - col) * illusionCover(u - e, v, rx, ry);
    col += (float3(255.0f) - col) * illusionCover(u + e, v, rx, ry);
    col += (illusionInk(p, 2) - col) * illusionCover(u, v, rx * 0.97f, ry * 0.85f);
    if (p.i1 == 3) col += (illusionInk(p, 3) - col) * illusionCover(u, v, rx * 0.45f, ry * 0.45f);
  } else if (p.i0 == 1) {
    const float tw = S * (0.025f + 0.11f * size);
    const float th = tw * (0.12f + 0.5f * count);
    const float R = S * (0.08f + 0.4f * edge);
    const float discX = cx + S * 0.04f * cos(t), discY = cy + S * 0.04f * sin(t * 1.3f);
    const float qx = px - W * 0.5f, qy = py - H * 0.5f;
    const bool down = ((int(floor(qx / th)) + int(floor(qy / tw))) & 1) != 0;
    col = down ? illusionInk(p, 0) : illusionInk(p, 1);
    const float ux = px - discX, uy = py - discY;
    const float cover = illusionCover(ux, uy, R, R);
    if (cover > 0.0f) {
      const bool across = ((int(floor(ux / tw)) + int(floor(uy / th))) & 1) != 0;
      col += ((across ? illusionInk(p, 0) : illusionInk(p, 1)) - col) * cover;
    }
  } else if (p.i0 == 3) {
    const float pitch = S / (4.0f + count * 20.0f);
    const float arm = pitch * (0.15f + 0.3f * edge);
    const float thick = max(1.0f, arm * 0.28f);
    const float dotR = S * (0.008f + 0.03f * size);
    const float ca = cos(t), sa = sin(t);
    const float qx = px - cx, qy = py - cy;
    const float u = qx * ca + qy * sa, v = -qx * sa + qy * ca;
    const float lu = fabs(u - pitch * floor(u / pitch + 0.5f));
    const float lv = fabs(v - pitch * floor(v / pitch + 0.5f));
    const float across = clamp(arm - lu + 0.5f, 0.0f, 1.0f) * clamp(thick * 0.5f - lv + 0.5f, 0.0f, 1.0f);
    const float down = clamp(arm - lv + 0.5f, 0.0f, 1.0f) * clamp(thick * 0.5f - lu + 0.5f, 0.0f, 1.0f);
    col = illusionInk(p, 0);
    const float3 gridInk = float3(tabAt(p, 22), tabAt(p, 23), tabAt(p, 24));
    const float3 dotInk = float3(tabAt(p, 19), tabAt(p, 20), tabAt(p, 21));
    col += (gridInk - col) * max(across, down);
    for (int k = 0; k < 3; ++k) {
      const float a = -1.5707963f + float(k) * 2.0943951f;
      const float dx = px - (cx + S * 0.28f * cos(a)), dy = py - (cy + S * 0.28f * sin(a));
      if (fabs(dx) <= dotR + 1.0f && fabs(dy) <= dotR + 1.0f) col += (dotInk - col) * illusionCover(dx, dy, dotR, dotR);
    }
    if (fabs(qx) <= dotR + 1.0f && fabs(qy) <= dotR + 1.0f) col += (illusionInk(p, 1) - col) * illusionCover(qx, qy, dotR * 0.6f, dotR * 0.6f);
  } else if (p.i0 == 4) {
    const float pitch = S / (4.0f + count * 20.0f);
    const float bar = pitch * (0.06f + 0.25f * edge);
    const float disc = bar * (0.5f + 0.4f * size);
    const float drift = t * pitch * 0.3f;
    const float qx = px - cx + drift, qy = py - cy + drift;
    const float lx = fabs(qx - pitch * floor(qx / pitch + 0.5f));
    const float ly = fabs(qy - pitch * floor(qy / pitch + 0.5f));
    col = illusionInk(p, 0);
    const float3 grey = floor(clamp(illusionInk(p, 1) * tone, 0.0f, 255.0f) + 0.5f);
    col += (grey - col) * clamp(bar * 0.5f - min(lx, ly) + 0.5f, 0.0f, 1.0f);
    if (lx <= disc + 1.0f && ly <= disc + 1.0f) col += (illusionInk(p, 1) - col) * illusionCover(lx, ly, disc, disc);
  } else if (p.i0 == 5) {
    col = illusionInk(p, 1);
    const float qx = (px - cx) / S, qy = (py - cy) / S;
    float cover = 0.0f;
    const int limbs = int(tabAt(p, 25));
    for (int k = 0; k < limbs; ++k) {
      const uint b = uint(32 + k * 5);
      const float ax = qx - tabAt(p, b), ay = qy - tabAt(p, b + 1);
      const float dx = tabAt(p, b + 2) - tabAt(p, b), dy = tabAt(p, b + 3) - tabAt(p, b + 1);
      const float len2 = dx * dx + dy * dy;
      const float h = len2 > 0.0f ? clamp((ax * dx + ay * dy) / len2, 0.0f, 1.0f) : 0.0f;
      const float ex = ax - dx * h, ey = ay - dy * h;
      cover = max(cover, clamp(0.5f - (sqrt(ex * ex + ey * ey) - tabAt(p, b + 4)) * S, 0.0f, 1.0f));
    }
    col += (illusionInk(p, 0) - col) * cover;
  } else {
    const float T = S * (0.04f + 0.16f * size);
    const float mortar = T * (0.01f + 0.12f * edge);
    const float d = count * T * 0.5f * cos(t);
    const float qy = py - H * 0.5f;
    const int r = int(floor(qy / T));
    const float within = qy - float(r) * T;
    const int w4 = ((r % 4) + 4) % 4;
    const float shift = d * (w4 == 0 ? 0.0f : (w4 == 2 ? 2.0f : 1.0f));
    const float toEdge = min(within, T - within);
    const float mortarCover = clamp(mortar * 0.5f - toEdge + 0.5f, 0.0f, 1.0f);
    const bool dark = (int(floor((px - W * 0.5f - shift) / T)) & 1) == 0;
    col = dark ? illusionInk(p, 0) : illusionInk(p, 1);
    const float3 grey = floor(clamp(illusionInk(p, 1) * tone, 0.0f, 255.0f) + 0.5f);
    col += (grey - col) * mortarCover;
  }
  put(dst, id, float4(floor(clamp(col, 0.0f, 255.0f) + 0.5f), 255.0f));
}


// ---- SWIRL'S ECHO (media_engine.cpp buildSwirlEchoAt and echoPixel, step for step)
// tab: 0 how far the newest copy has fallen (copies), 1 the turn a copy, 2
// zoom, 3-4 the eye, 5 the warp's size, 6 the spin, 7-8 the warp's phases, 9
// the hue's drift (sixths), 10-17 the other two eyes (x, y, strength, which
// way), from 18 the palette's bands (0-255). i0 the newest copy's number, i2
// the bands. Drawn per pixel at the output's size, edges a pixel soft. Each
// copy's cut is worked out at the CPU's two table angles and blended, as the
// CPU reads its table; copy -1 is the ring being laid this moment.
static void echoStamp(float tau, float a, thread float& lo, thread float& hi, thread float& body, thread float& open) {
  const float mid = 0.70078f + 0.18f * sin(tau * 0.71f + 0.4f) + 0.08f * sin(tau * 1.9f);
  const float thick = 0.16f + 0.08f * sin(tau * 0.53f + 2.0f);
  const float gate = -0.66f + 0.18f * sin(tau * 0.37f + 1.3f);
  const float g = 0.55f * cos(5.0f * a + tau * 0.90f) + 0.35f * cos(3.0f * a - tau * 1.30f + 1.1f) +
                  0.25f * cos(2.0f * a - tau * 0.43f - 0.7f);
  const float beat = sin(tau * 9.0f + 0.5f * cos(2.0f * a + tau * 0.8f) + 0.3f * sin(3.0f * a - tau * 0.5f));
  open = min((g - gate) / 4.3f, (beat + 0.80f) / 1.3f);
  const float x1 = a * (38.0f / 6.2831853f) + tau * 0.06f, x2 = a * (41.0f / 6.2831853f) - tau * 0.17f;
  const float tooth1 = fabs(x1 - floor(x1) - 0.5f) * 2.0f - 0.5f;
  const float tooth2 = fabs(x2 - floor(x2) - 0.5f) * 2.0f - 0.5f;
  lo = mid + 0.007f * tooth1 + 0.030f * sin(a * 9.0f + tau * 0.5f);
  hi = mid + thick * (0.35f + 0.65f * clamp((g - gate) * 2.5f, 0.0f, 1.0f)) + 0.012f * tooth2 + 0.040f * sin(a * 7.0f - tau * 0.4f);
  body = sqrt(clamp((beat + 0.80f) / 1.80f, 0.0f, 1.0f));
}
static float3 echoColour(constant Params& p, float tau) {
  const int bands = p.i2;
  float at = fmod(tau * 2.4f, float(bands));
  if (at < 0.0f) at += float(bands);
  const int k0 = int(at) % bands, k1 = (k0 + 1) % bands;
  float fr = at - floor(at);
  fr = fr * fr * (3.0f - 2.0f * fr);
  const float3 c0 = float3(tabAt(p, uint(18 + k0 * 3)), tabAt(p, uint(19 + k0 * 3)), tabAt(p, uint(20 + k0 * 3)));
  const float3 c1 = float3(tabAt(p, uint(18 + k1 * 3)), tabAt(p, uint(19 + k1 * 3)), tabAt(p, uint(20 + k1 * 3)));
  const float3 base = floor(c0 + (c1 - c0) * fr + 0.5f) / 255.0f;
  const float seam = pow(max(0.0f, sin(tau * 0.9f + 2.0f * sin(tau * 0.31f))), 6.0f);
  const float r = base.r, g = base.g, b = base.b;
  const float hiC = max(r, max(g, b)), loC = min(r, min(g, b)), delta = hiC - loC;
  float h = 0.0f;
  if (delta > 0.0f) h = hiC == r ? (g - b) / delta : (hiC == g ? (b - r) / delta + 2.0f : (r - g) / delta + 4.0f);
  float s = hiC > 0.0f ? delta / hiC : 0.0f;
  if (s > 0.05f) {
    s = max(s, 0.90f) * (0.93f + 0.07f * sin(tau * 1.7f + 0.5f));
    h += tabAt(p, 9) + 1.2f * seam;
  }
  const float v = 0.74f + 0.26f * max(hiC, 0.5f + 0.5f * sin(tau * 0.9f));
  h = fmod(fmod(h, 6.0f) + 6.0f, 6.0f);
  const float fh = h - floor(h), pp = v * (1.0f - s), q = v * (1.0f - s * fh), u = v * (1.0f - s * (1.0f - fh));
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
static float echoSample(constant Params& p, int k, float U0, float A0, float frac, float turn, thread float3& d, thread float& body, thread float& tau) {
  const float age = k < 0 ? 0.0f : frac + float(k);
  const float uu = U0 + age * 0.030f;
  float at = (A0 + age * turn) * (512.0f / 6.2831853f);
  at -= floor(at / 512.0f) * 512.0f;
  tau = k < 0 ? (float(p.i0) + frac) / 33.0f : float(p.i0 - k) / 33.0f;
  const int a0 = int(at) % 512, a1 = (a0 + 1) % 512;
  const float fa = at - floor(at);
  float lo0, hi0, b0, o0, lo1, hi1, b1, o1;
  echoStamp(tau, float(a0) * (6.2831853f / 512.0f), lo0, hi0, b0, o0);
  echoStamp(tau, float(a1) * (6.2831853f / 512.0f), lo1, hi1, b1, o1);
  const float lo = lo0 + (lo1 - lo0) * fa, hi = hi0 + (hi1 - hi0) * fa;
  body = b0 + (b1 - b0) * fa;
  d = float3(uu - lo, hi - uu, o0 + (o1 - o0) * fa);
  return uu;
}
static float echoFade(float age) {
  return clamp((96.0f - age) / 36.0f, 0.0f, 1.0f) * (0.62f + 0.38f * exp(-age / 30.0f));
}
// The trail between two copies next to each other (echoSweep in media_engine.cpp).
static void echoSweep(float3 a, float3 b, thread float& peak, thread float& at) {
  peak = min(a.x, min(a.y, a.z));
  at = 0.0f;
  const float end = min(b.x, min(b.y, b.z));
  if (end > peak) {
    peak = end;
    at = 1.0f;
  }
  for (int i = 0; i < 3; ++i)
    for (int j = i + 1; j < 3; ++j) {
      const float slope = (b[i] - a[i]) - (b[j] - a[j]);
      if (fabs(slope) < 1e-9f) continue;
      const float s = (a[j] - a[i]) / slope;
      if (s > 0.0f && s < 1.0f) {
        const float3 m = a + (b - a) * s;
        const float d = min(m.x, min(m.y, m.z));
        if (d > peak) {
          peak = d;
          at = s;
        }
      }
    }
  if (peak > 0.0f) {
    float front = 0.0f;
    for (int i = 0; i < 3; ++i)
      if (a[i] <= 0.0f && b[i] > a[i]) front = max(front, -a[i] / (b[i] - a[i]));
    at = front;
  }
}
kernel void swirlEchoMain(LARGS) {
  if (id.x >= p.width || id.y >= p.height) return;
  const float H = float(p.height);
  const float aspect = float(p.width) / H;
  const float v = 1.0f - (float(id.y) + 0.5f) / H * 2.0f;
  const float u = (float(id.x) + 0.5f) / H * 2.0f - aspect;
  const float frac = tabAt(p, 0), turn = tabAt(p, 1), zoom = tabAt(p, 2), marble = tabAt(p, 5);
  float zx = (u - tabAt(p, 3)) / zoom, zy = (v - tabAt(p, 4)) / zoom;
  if (marble > 0.0f) {
    const float wx = zx + marble * sin(zy * 2.3f + tabAt(p, 7));
    zy += marble * cos(zx * 1.9f - tabAt(p, 8));
    zx = wx;
  }
  float sink = 0.0f, steep = 0.0f;
  for (int e = 0; e < 2; ++e) {
    const float ex = tabAt(p, uint(10 + e * 4)), ey = tabAt(p, uint(11 + e * 4));
    const float come = tabAt(p, uint(12 + e * 4)), dir = tabAt(p, uint(13 + e * 4));
    if (come <= 1e-4f) continue;
    const float dx = zx - ex, dy = zy - ey;
    const float r = sqrt(dx * dx + dy * dy);
    const float ang = dir * come * 2.4f * exp(-r * r / 0.25f) / (0.22f + r);
    const float ca = cos(ang), sa = sin(ang);
    zx = ex + dx * ca - dy * sa;
    zy = ey + dx * sa + dy * ca;
    sink += 0.5f * come * log(max(1e-12f, r / (r + 0.40f)));
    steep += 0.5f * come * (1.0f / max(1e-6f, r) - 1.0f / (r + 0.40f));
  }
  float3 rgb = float3(0.0f, 0.0f, 0.0f);
  const float rz = sqrt(zx * zx + zy * zy);
  if (rz > 1e-9f && sink >= -27.0f) {
    const float U0 = log(rz) + sink;
    const float A0 = atan2(zy, zx) + tabAt(p, 6);
    const float pix = max(1e-6f, (1.0f / rz + steep) * 2.0f / (H * zoom));
    const float rimShow = clamp((0.030f / pix - 2.0f) / 3.0f, 0.0f, 1.0f);
    const float first = ceil((0.40f - U0 - pix) / 0.030f - frac);
    if (first < 96.0f) {
      int k = max(0, int(first));
      float3 da, db;
      float bodyA, bodyB, tauA, tauB;
      float uuA = echoSample(p, k - 1, U0, A0, frac, turn, da, bodyA, tauA);
      float cover = 0.0f, miss = 1e9f, lastNear = -1e9f, nearBefore = -1e9f, runBest = 0.0f;
      bool inRun = false;
      float3 runCol = float3(0.0f, 0.0f, 0.0f);
      for (; k < 96; ++k) {
        if (uuA > 1.27f + pix) break;
        const float uuB = echoSample(p, k, U0, A0, frac, turn, db, bodyB, tauB);
        float peak, s;
        echoSweep(da, db, peak, s);
        if (peak > -0.5f * pix) {
          if (!inRun) {
            inRun = true;
            runBest = peak;
            const float fadeA = echoFade(k - 1 < 0 ? 0.0f : frac + float(k - 1)), fadeB = echoFade(frac + float(k));
            const float body = bodyA + (bodyB - bodyA) * s;
            const float fade = fadeA + (fadeB - fadeA) * s;
            const float glow = clamp((body - 0.80f) / 0.20f, 0.0f, 1.0f);
            const float gloss = 0.24f * glow * glow * fade;
            const float deepen = 1.0f + 0.8f * (1.0f - body);
            const float shade = (0.74f + 0.26f * body) * fade;
            const float shadow = 1.0f - 0.72f * exp(-miss / 0.05f);
            const float edge = min(fabs(da.x), fabs(db.x));
            const float rim = 0.30f * rimShow * fade * clamp(1.0f - edge / (0.9f * pix), 0.0f, 1.0f);
            const float3 colA = echoColour(p, tauA), colB = echoColour(p, tauB);
            float3 e = pow(colA + (colB - colA) * s, float3(deepen, deepen, deepen)) * shade * shadow;
            e += (float3(1.0f, 1.0f, 1.0f) - e) * gloss;
            e += (float3(1.0f, 1.0f, 1.0f) - e) * rim;
            runCol = e;
          } else {
            runBest = max(runBest, peak);
          }
          if (runBest >= 0.5f * pix) {
            rgb += (1.0f - cover) * runCol;
            cover = 1.0f;
            break;
          }
        } else {
          if (inRun) {
            const float w = (1.0f - cover) * clamp(runBest / pix + 0.5f, 0.0f, 1.0f);
            rgb += w * runCol;
            cover += w;
            inRun = false;
            lastNear = -1e9f;
            nearBefore = -1e9f;
            if (cover > 0.996f) break;
          }
          const float near0 = min(da.x, da.z), near1 = min(db.x, db.z);
          float nearest = max(near0, near1);
          const float slope = (db.x - da.x) - (db.z - da.z);
          if (fabs(slope) > 1e-9f) {
            const float x = (da.z - da.x) / slope;
            if (x > 0.0f && x < 1.0f) nearest = max(nearest, da.x + (db.x - da.x) * x);
          }
          if (nearest < lastNear && lastNear >= nearBefore && lastNear < 0.0f) miss = min(miss, -lastNear);
          nearBefore = lastNear;
          lastNear = nearest;
        }
        da = db;
        bodyA = bodyB;
        tauA = tauB;
        uuA = uuB;
      }
      if (inRun && cover < 1.0f) rgb += (1.0f - cover) * clamp(runBest / pix + 0.5f, 0.0f, 1.0f) * runCol;
    }
  }
  put(dst, id, float4(floor(clamp(rgb, float3(0.0f), float3(1.0f)) * 255.0f + 0.5f), 255.0f));
}

// ---- SWIRL'S STRATA (media_engine.cpp buildSwirlStrata, step for step) -----
// Each layer is laid in lumiaA by the CPU (strataFrameFor), STRATA_STRIDE
// float4s apiece: centre and rMin, normal and rMax, e1 and rOut, e2 and the
// ink's width, colour and light, then the 256-entry radius table. tab: 0-1
// the view's shift, 2 the light shafts' phase. i0 the layers, i1 the cells.
// Drawn in the CPU's cells, each one colour.
#define STRATA_STRIDE 69
static float strataRadius(device float4* lumiaA, int base, int i) { return lumiaA[base + 5 + (i >> 2)][i & 3]; }
kernel void swirlStrataMain(LARGS) {
  if (id.x >= p.width || id.y >= p.height) return;
  const int W = int(p.width), H = int(p.height);
  const int cw = min(W, clamp(p.i1, 64, 960));
  const int ch = clamp((H * cw + W / 2) / W, 1, H);
  const int cx = ((int(id.x) + 1) * cw - 1) / W, cy = ((int(id.y) + 1) * ch - 1) / H;
  const float aspect = float(cw) / float(ch);
  const float v = 1.0f - (float(cy) + 0.5f) / float(ch) * 2.0f;
  const float u = (float(cx) + 0.5f) / float(ch) * 2.0f - aspect;
  const float ru = u + tabAt(p, 0), rv = v + tabAt(p, 1), rz = 1.0f;
  const float rayLen = sqrt(ru * ru + rv * rv + rz * rz);
  float3 c = float3(0.03f, 0.01f, 0.04f);   // the dark at the end of the tunnel
  int fallback = -1;
  bool found = false;
  for (int k = 0; k < p.i0; ++k) {
    const int base = k * STRATA_STRIDE;
    const float4 cr = lumiaA[base], nr = lumiaA[base + 1], e1 = lumiaA[base + 2], e2 = lumiaA[base + 3];
    const float denom = ru * nr.x + rv * nr.y + rz * nr.z;
    if (fabs(denom) < 1e-4f) continue;
    const float s = (cr.x * nr.x + cr.y * nr.y + cr.z * nr.z) / denom;
    if (s <= 0.0f) continue;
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
    if (rho < rMax + max(inkw, 0.05f) * s) {
      float at = atan2(ly, lx) / 6.2831853f * 256.0f;
      at -= floor(at / 256.0f) * 256.0f;
      const int a0 = int(at) % 256;
      const float f = at - floor(at);
      R = strataRadius(lumiaA, base, a0) + (strataRadius(lumiaA, base, (a0 + 1) % 256) - strataRadius(lumiaA, base, a0)) * f;
      if (rho <= R) continue;
    }
    if (fabs(denom) / rayLen < 0.25f) {   // edge-on: only a corner nothing else covers
      if (fallback < 0) fallback = k;
      continue;
    }
    const float4 col = lumiaA[base + 4];
    if (rho - R < inkw * s) {
      c = float3(0.02f, 0.02f, 0.03f);
    } else {
      const float shade = 0.78f + 0.22f * min(1.0f, (rho - R) / (0.05f * s + 1e-6f));
      const float shaft = max(0.0f, sin((u * 1.3f + v) * 2.2f + tabAt(p, 2)));
      c = col.rgb * (col.a * shade * (0.93f + 0.12f * shaft * shaft));
    }
    found = true;
    break;
  }
  if (!found && fallback >= 0) {
    const float4 col = lumiaA[fallback * STRATA_STRIDE + 4];
    c = col.rgb * col.a;
  }
  put(dst, id, float4(floor(clamp(c, float3(0.0f), float3(1.0f)) * 255.0f + 0.5f), 255.0f));
}

// ---- SWIRL'S PAINT (media_engine.cpp buildSwirlPaint, step for step) -------
// tab: 0-23 the palette's bands (0-255), 24 zoom, 25 twist, 26 flow, 27-28
// the eye, 29-33 the clock's five phases. i0 the cells, i1 the bands. Drawn
// in the CPU's cells, each one colour.
kernel void swirlPaintMain(LARGS) {
  if (id.x >= p.width || id.y >= p.height) return;
  const int W = int(p.width), H = int(p.height);
  const int cw = min(W, clamp(p.i0, 64, 960));
  const int ch = clamp((H * cw + W / 2) / W, 1, H);
  const int cx = ((int(id.x) + 1) * cw - 1) / W, cy = ((int(id.y) + 1) * ch - 1) / H;
  const int bands = p.i1;
  const float s = float(min(cw, ch));
  const float zoom = tabAt(p, 24), twist = tabAt(p, 25), flow = tabAt(p, 26);
  const float ox = tabAt(p, 27) * float(cw), oy = tabAt(p, 28) * float(ch);
  float x = (float(cx) + 0.5f - ox) / s * 2.0f / zoom, y = (float(cy) + 0.5f - oy) / s * 2.0f / zoom;
  const float r = sqrt(x * x + y * y);
  const float a = atan2(y, x) + twist * 1.4f / (r + 0.35f) + tabAt(p, 29);
  x = r * cos(a) * 3.2f;
  y = r * sin(a) * 3.2f;
  for (int i = 0; i < 4; ++i) {
    x += 0.55f * flow * sin(y * 1.27f + tabAt(p, 30) + float(i) * 1.71f);
    y += 0.55f * flow * cos(x * 1.09f - tabAt(p, 31) + float(i) * 2.29f);
  }
  float level = (sin(x * 0.83f + y * 0.61f) * 0.5f + 0.5f) * float(bands) + 0.35f * sin(r * 3.0f - tabAt(p, 32));
  level = fmod(level + float(bands) * 4.0f, float(bands));
  const int k0 = int(level) % bands, k1 = (k0 + 1) % bands;
  float f = level - floor(level);
  f = f < 0.8f ? 0.0f : (f - 0.8f) / 0.2f;   // mostly flat paint, a soft run into the next colour
  f = f * f * (3.0f - 2.0f * f);
  const float sheen = pow(max(0.0f, sin(x * 0.9f - y * 0.7f + tabAt(p, 33))), 14.0f) * 0.35f;
  const float3 p0 = float3(tabAt(p, uint(k0 * 3)), tabAt(p, uint(k0 * 3 + 1)), tabAt(p, uint(k0 * 3 + 2)));
  const float3 p1 = float3(tabAt(p, uint(k1 * 3)), tabAt(p, uint(k1 * 3 + 1)), tabAt(p, uint(k1 * 3 + 2)));
  const float3 base = (p0 + (p1 - p0) * f) / 255.0f;
  const float3 c = base + (float3(1.0f, 1.0f, 1.0f) - base) * sheen;
  put(dst, id, float4(floor(clamp(c, float3(0.0f), float3(1.0f)) * 255.0f + 0.5f), 255.0f));
}

// ---------------------------------------------------------------------------
// MEGA RIPPLE: gpu_effects.hlsl's three, line for line. A third sampled
// texture (the water grid) at texture(2), so the output moves to texture(3)
// (SDL_GPU binds the sampled textures first, then the read-write ones).
#define MRIP_ARGS SRC src [[texture(0)]], sampler srcSampler [[sampler(0)]], \
                  SRC aux [[texture(1)]], sampler auxSampler [[sampler(1)]], \
                  SRC table [[texture(2)]], sampler tableSampler [[sampler(2)]], \
                  DST dst [[texture(3)]], constant Params& p [[buffer(0)]], \
                  uint2 id [[thread_position_in_grid]]
static float4 mripCell(SRC table, constant Params& p, int x, int y) {
  return table.read(uint2(clamp(x, 0, p.i2 - 1), clamp(y, 0, p.i3 - 1)));
}
static float4 mripGrid(SRC table, constant Params& p, float gxf, float gyf) {
  const int rx0 = int(gxf), ry0 = int(gyf);
  const float rtx = gxf - rx0, rty = gyf - ry0;
  const int rx1 = min(p.i2 - 1, rx0 + 1), ry1 = min(p.i3 - 1, ry0 + 1);
  return (mripCell(table, p, rx0, ry0) * (1.0f - rtx) + mripCell(table, p, rx1, ry0) * rtx) * (1.0f - rty) +
         (mripCell(table, p, rx0, ry1) * (1.0f - rtx) + mripCell(table, p, rx1, ry1) * rtx) * rty;
}
static float3 mripPoolAt(SRC aux, constant Params& p, float sx, float sy) {
  const int x0 = int(sx), y0 = int(sy);
  const float tx = sx - x0, ty = sy - y0;
  const int x1 = min(int(p.auxW) - 1, x0 + 1), y1 = min(int(p.auxH) - 1, y0 + 1);
  const float3 a = float3(texel(aux, x0, y0).rgb), b = float3(texel(aux, x1, y0).rgb);
  const float3 c = float3(texel(aux, x0, y1).rgb), d = float3(texel(aux, x1, y1).rgb);
  return (a * (1.0f - tx) + b * tx) * (1.0f - ty) + (c * (1.0f - tx) + d * tx) * ty;
}
kernel void mripInitMain(MRIP_ARGS) {
  if (id.x >= p.width || id.y >= p.height) return;
  const int ix = min(int(p.srcW) - 1, int(id.x) * 2), iy = min(int(p.srcH) - 1, int(id.y) * 2);
  put(dst, id, float4(float3(texel(src, ix, iy).rgb), 255.0f));
}
kernel void mripStepMain(MRIP_ARGS) {
  if (id.x >= p.width || id.y >= p.height) return;
  const int x = int(id.x), y = int(id.y), PW = int(p.width), PH = int(p.height);
  const float qx = float(x) / PW, qy = float(y) / PH;
  const float4 cell = mripCell(table, p, min(p.i2 - 1, x * p.i2 / PW), min(p.i3 - 1, y * p.i3 / PH));
  const float fxv = p.f0 * (sin(qy * 5.0f + p.f5) + sin((qx + qy) * 3.5f - p.f6)) * 0.5f + cell.r * 2.0f * p.f2;
  const float fyv = p.f0 * (cos(qx * 5.0f - p.f7) + cos((qx - qy) * 4.0f + p.f8)) * 0.5f + cell.g * 2.0f * p.f2;
  const float sx = clamp(x - fxv, 0.0f, PW - 1.001f), sy = clamp(y - fyv, 0.0f, PH - 1.001f);
  const float3 old = mripPoolAt(aux, p, sx, sy);
  const int ix = min(int(p.srcW) - 1, x * 2), iy = min(int(p.srcH) - 1, y * 2);
  const float3 here = float3(texel(src, ix, iy).rgb);
  const float3 v = here * (1.0f - p.f1) + old * p.f1;
  const float3 d = float3(meltDither(id, p.frame, 0u), meltDither(id, p.frame, 1u), meltDither(id, p.frame, 2u));
  put(dst, id, float4(clamp(round(v + d), float3(0.0f), float3(255.0f)), 255.0f));
}
kernel void mripShowMain(MRIP_ARGS) {
  if (id.x >= p.width || id.y >= p.height) return;
  const int x = int(id.x), y = int(id.y);
  const float W = float(p.width), H = float(p.height);
  const float gyf = clamp((y + 0.5f) * p.i3 / H - 0.5f, 0.0f, p.i3 - 1.001f);
  const float gxf = clamp((x + 0.5f) * p.i2 / W - 0.5f, 0.0f, p.i2 - 1.001f);
  const float4 g = mripGrid(table, p, gxf, gyf);
  const float sx = clamp(x + g.r * p.f0, 0.0f, W - 1.001f), sy = clamp(y + g.g * p.f0, 0.0f, H - 1.001f);
  const int x0 = int(sx), y0 = int(sy);
  const float tx = sx - x0, ty = sy - y0;
  const float4 p00 = float4(texel(src, x0, y0)), p10 = float4(texel(src, x0 + 1, y0));
  const float4 p01 = float4(texel(src, x0, y0 + 1)), p11 = float4(texel(src, x0 + 1, y0 + 1));
  const float4 pic = (p00 * (1.0f - tx) + p10 * tx) * (1.0f - ty) + (p01 * (1.0f - tx) + p11 * tx) * ty;
  float3 c = pic.rgb;
  if (p.i1 != 0) {
    const float px = clamp(sx * 0.5f - 0.25f, 0.0f, float(p.auxW) - 1.001f), py = clamp(sy * 0.5f - 0.25f, 0.0f, float(p.auxH) - 1.001f);
    c = c * (1.0f - p.f1) + mripPoolAt(aux, p, px, py) * p.f1;
  }
  if (p.i0 != 0) {
    const float lum = (0.3f * c.r + 0.55f * c.g + 0.15f * c.b) / 255.0f;
    if (p.i0 == 1) {
      const float v = lum * lum * (3.0f - 2.0f * lum) * 255.0f;
      c = float3(v * 0.82f, v * 0.88f, v);
    } else {
      const float a = clamp(lum / 0.6f, 0.0f, 1.0f), b = clamp((lum - 0.6f) / 0.4f, 0.0f, 1.0f);
      c = float3((0.12f + (0.95f - 0.12f) * a + (1.0f - 0.95f) * b) * 255.0f,
                 (0.04f + (0.62f - 0.04f) * a + (0.93f - 0.62f) * b) * 255.0f,
                 (0.0f + 0.08f * a + (0.6f - 0.08f) * b) * 255.0f);
    }
  }
  const float3 o = floor(clamp(c * g.b + g.a, float3(0.0f), float3(255.0f)));
  put(dst, id, float4(o, floor(pic.a)));
}

// ---------------------------------------------------------------------------
// THE SUTEKH TIME TUNNELLER (gpu_effects.hlsl sutekh*Main, line for line;
// engine/sutekh_tunneller.hpp is the reference: its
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
#define SR_fA tabAt(p, 0)
#define SR_fB tabAt(p, 1)
#define SR_shapeA tabAt(p, 2)
#define SR_shapeB tabAt(p, 3)
#define SR_hA tabAt(p, 4)
#define SR_vA tabAt(p, 5)
#define SR_rA tabAt(p, 6)
#define SR_hB tabAt(p, 7)
#define SR_vB tabAt(p, 8)
#define SR_rB tabAt(p, 9)
#define SR_driftA tabAt(p, 10)
#define SR_driftB tabAt(p, 11)
#define SR_fm tabAt(p, 12)
#define SR_sum tabAt(p, 13)
#define SR_diff tabAt(p, 14)
#define SR_mul tabAt(p, 15)
#define SR_logic tabAt(p, 16)
#define SR_key tabAt(p, 17)
#define SR_keyLevel tabAt(p, 18)
#define SR_keySoft tabAt(p, 19)
#define SR_wobble tabAt(p, 20)
#define SR_wobbleFreq tabAt(p, 21)
#define SR_wobbleRate tabAt(p, 22)
#define SR_twist tabAt(p, 23)
#define SR_twistRate tabAt(p, 24)
#define SR_bend tabAt(p, 25)
#define SR_zoom tabAt(p, 26)
#define SR_spin tabAt(p, 27)
#define SR_figure tabAt(p, 28)
#define SR_figureSides tabAt(p, 29)
#define SR_figureSize tabAt(p, 30)
#define SR_orbit tabAt(p, 31)
#define SR_orbitRate tabAt(p, 32)
#define SR_lines tabAt(p, 33)
#define SR_lineCount tabAt(p, 34)
#define SR_lineLift tabAt(p, 35)
#define SR_lineWidth tabAt(p, 36)
#define SR_beam tabAt(p, 37)
#define SR_beamA tabAt(p, 38)
#define SR_beamB tabAt(p, 39)
#define SR_beamRate tabAt(p, 40)
#define SR_scope tabAt(p, 41)
#define SR_sprites tabAt(p, 42)
#define SR_spriteGrid tabAt(p, 43)
#define SR_fill tabAt(p, 44)
#define SR_hue tabAt(p, 45)
#define SR_hueSpread tabAt(p, 46)
#define SR_hueCycle tabAt(p, 47)
#define SR_sat tabAt(p, 48)
#define SR_levels tabAt(p, 49)
#define SR_quant tabAt(p, 50)
#define SR_mono tabAt(p, 51)
#define SR_tintR tabAt(p, 52)
#define SR_tintG tabAt(p, 53)
#define SR_tintB tabAt(p, 54)
#define SR_gain tabAt(p, 55)
#define SR_contrast tabAt(p, 56)
#define SR_kaleido tabAt(p, 57)
#define SR_mirrorX tabAt(p, 58)
#define SR_mirrorY tabAt(p, 59)
#define SR_fb tabAt(p, 60)
#define SR_fbZoom tabAt(p, 61)
#define SR_fbRotate tabAt(p, 62)
#define SR_fbHue tabAt(p, 63)
#define SR_echo tabAt(p, 64)
#define SR_echoGap tabAt(p, 65)
#define SR_echoHue tabAt(p, 66)
#define SR_pixel tabAt(p, 67)
#define SR_scan tabAt(p, 68)
#define SR_composite tabAt(p, 69)
#define SR_glow tabAt(p, 70)
#define SR_noise tabAt(p, 71)
#define SR_audio tabAt(p, 72)
#define ST_ASP tabAt(p, 80)
#define ST_REACH tabAt(p, 81)
#define ST_PHA tabAt(p, 82)
#define ST_PHB tabAt(p, 83)
#define ST_WOB tabAt(p, 84)
#define ST_SPIN tabAt(p, 85)
#define ST_CYC tabAt(p, 86)
#define ST_SPINCOS tabAt(p, 87)
#define ST_SPINSIN tabAt(p, 88)
#define ST_SWAY tabAt(p, 89)
#define ST_ORBITU tabAt(p, 90)
#define ST_ORBITV tabAt(p, 91)
#define ST_COLOURTURN tabAt(p, 92)
#define ST_AUDIO tabAt(p, 93)
#define ST_ZOOM tabAt(p, 94)
#define ST_SPRITEFRAME tabAt(p, 95)
#define ST_BEAMGROW tabAt(p, 96)
#define ST_FIGUREGROW tabAt(p, 97)
#define ST_SPRITEGROW tabAt(p, 98)
#define ST_SPRITEFULL tabAt(p, 99)
#define ST_BETWEEN tabAt(p, 100)
#define ST_FLOWCU tabAt(p, 101)
#define ST_FLOWCV tabAt(p, 102)
#define ST_FLOWTURN tabAt(p, 103)
#define ST_FLOW 104
#define ST_FBAMOUNT tabAt(p, 128)
#define ST_BRIGHT tabAt(p, 129)
#define ST_FZC tabAt(p, 130)
#define ST_FZS tabAt(p, 131)
#define ST_FBTURN 132
#define ST_LINEDY tabAt(p, 141)
#define ST_LINEHALF tabAt(p, 142)
#define ST_LINEROWS int(tabAt(p, 143))
#define ST_ECHOTURN 145
#define ST_BEAMRGB float3(tabAt(p, 172), tabAt(p, 173), tabAt(p, 174))
#define ST_B0 tabAt(p, 175)
#define ST_B1 tabAt(p, 176)
#define ST_BW tabAt(p, 177)
#define ST_BLOCKMIX tabAt(p, 178)
#define ST_NOISE tabAt(p, 179)
#define ST_CRAWL tabAt(p, 180)
#define ST_ECHOSLOT 183
#define ST_ECHONEXT 190
#define ST_ECHOMIX 193
#define ST_BEAMON tabAt(p, 189)
#define SUTEKH_TAU 6.283185307179586f

static float sutekhFract(float x) { return x - floor(x); }
// The figure's polygon: how far outside an n-sided one of circumradius `size`.
static float sutekhPolygon(float frad, float ang0, float n, float size) {
  const float seg = SUTEKH_TAU / n;
  const float ang = ang0 - seg * floor(ang0 / seg) - seg * 0.5f;
  return frad * cos(ang) / cos(seg * 0.5f) - size;
}
static float sutekhWave(float cycles, float shape) {
  const float q = sutekhFract(cycles);
  const float s = sin(SUTEKH_TAU * q);
  if (shape == 0.0f) return 0.5f + 0.5f * s;
  const float tri = 1.0f - 4.0f * fabs(sutekhFract(q + 0.25f) - 0.5f);
  if (shape <= 0.5f) return 0.5f + 0.5f * (s + (tri - s) * (shape * 2.0f));
  const float sq = tanh(s * 9.0f) / tanh(9.0f);
  return 0.5f + 0.5f * (tri + (sq - tri) * ((shape - 0.5f) * 2.0f));
}
static uint sutekhHash(uint x) {
  x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; x ^= x >> 16;
  return x;
}
static float3 sutekhHsv(float h, float s, float v) {
  h = sutekhFract(h) * 6.0f;
  const int i = min(5, int(h));
  const float f = h - float(i);
  const float a = v * (1.0f - s), b = v * (1.0f - s * f), c = v * (1.0f - s * (1.0f - f));
  if (i == 0) return float3(v, c, a);
  if (i == 1) return float3(b, v, a);
  if (i == 2) return float3(a, v, c);
  if (i == 3) return float3(a, b, v);
  if (i == 4) return float3(c, a, v);
  return float3(v, a, b);
}
static float3 sutekhTurn(constant Params& p, uint at, float3 c) {
  return float3(tabAt(p, at) * c.r + tabAt(p, at + 1) * c.g + tabAt(p, at + 2) * c.b,
                tabAt(p, at + 3) * c.r + tabAt(p, at + 4) * c.g + tabAt(p, at + 5) * c.b,
                tabAt(p, at + 6) * c.r + tabAt(p, at + 7) * c.g + tabAt(p, at + 8) * c.b);
}
static float sutekhAtan2(float y, float x) { return (x == 0.0f && y == 0.0f) ? 0.0f : atan2(y, x); }
static float sutekhFold(float a, float n) {
  const float seg = SUTEKH_TAU / n;
  a = a - seg * floor(a / seg);
  return a > seg * 0.5f ? seg - a : a;
}

static float sutekhChain(constant Params& p, thread float& u, thread float& v) {
  if (ST_SPIN != 0.0f) {
    const float x = u * ST_SPINCOS - v * ST_SPINSIN, y = u * ST_SPINSIN + v * ST_SPINCOS;
    u = x; v = y;
  }
  const float kal = SR_kaleido;
  if (kal >= 1.0f) {
    const float lo = floor(kal), w = kal - lo;
    const float rad = sqrt(u * u + v * v), a0 = sutekhAtan2(v, u);
    float a;
    if (w > 1e-4f) {
      const float a1 = sutekhFold(a0, lo), a2 = sutekhFold(a0, lo + 1.0f);
      a = a1 + (a2 - a1) * w;
    } else {
      a = sutekhFold(a0, lo);
    }
    u = rad * cos(a);
    v = rad * sin(a);
  } else if (kal > 0.0f) {
    const float edge = ST_REACH * (1.0f - kal);
    if (v < -edge) v = -2.0f * edge - v;
  }
  if (SR_mirrorX > 0.0f) {
    const float edge = ST_REACH * (1.0f - min(1.0f, SR_mirrorX));
    if (u < -edge) u = -2.0f * edge - u;
  }
  if (SR_mirrorY > 0.0f) {
    const float edge = ST_REACH * (1.0f - min(1.0f, SR_mirrorY));
    if (v < -edge) v = -2.0f * edge - v;
  }
  if (ST_BETWEEN > 0.0f) {
    const float k = ST_BETWEEN;
    const float du = u - ST_FLOWCU, dv = v - ST_FLOWCV;
    const float ang = ST_FLOWTURN * k * 1.1f * exp(-(du * du + dv * dv) * 0.5f);
    const float ca = cos(ang), sa = sin(ang);
    u = ST_FLOWCU + du * ca - dv * sa;
    v = ST_FLOWCV + du * sa + dv * ca;
    for (int twice = 0; twice < 2; ++twice) {   // not "pass": a keyword to fxc
      for (uint wv = 0; wv < 4; ++wv) {
        const uint at = ST_FLOW + wv * 6;
        const float w0 = tabAt(p, at), w1 = tabAt(p, at + 1);
        const float along = u * w0 + v * w1;
        const float push = k * tabAt(p, at + 5) * sin(along * tabAt(p, at + 2) + tabAt(p, at + 3) + float(twice) * 1.7f);
        u += -w1 * push;
        v += w0 * push;
      }
    }
  }
  u += SR_wobble * sin(v * SR_wobbleFreq * 3.14159f + ST_WOB);
  if (SR_twist != 0.0f) u *= cos(SR_twist * (v * 2.0f + 0.8f * ST_SWAY));
  v += SR_bend * (u * u - 0.3f);
  u *= ST_ZOOM;
  v *= ST_ZOOM;
  const float rad = sqrt(u * u + v * v);
  const float b = sutekhWave(SR_fB * (SR_hB * u + SR_vB * v + SR_rB * rad) + ST_PHB, SR_shapeB);
  const float a = sutekhWave(SR_fA * (SR_hA * u + SR_vA * v + SR_rA * rad) + ST_PHA + SR_fm * (b - 0.5f), SR_shapeA);
  const float total = SR_sum + SR_diff + SR_mul + SR_logic;
  float s;
  if (total < 1e-4f) {
    s = a;
  } else {
    float acc = SR_sum * (a + b) * 0.5f + SR_diff * fabs(a - b) * 1.6f + SR_mul * a * b * 1.8f;
    if (SR_logic > 0.0f) {
      const int qa = int(a * 15.99f), qb = int(b * 15.99f);
      acc += SR_logic * float(qa ^ qb) / 15.0f;
    }
    s = acc / total;
  }
  if (SR_figure > 0.0f) {
    const float fu = u - SR_orbit * ST_ORBITU, fv = v - SR_orbit * 0.6f * ST_ORBITV;
    const float frad = sqrt(fu * fu + fv * fv);
    // A disc turning into a triangle from 0 to 3 sides, n sides into n + 1
    // between whole numbers (sutekh::signalAt).
    const float size = SR_figureSize * ST_FIGUREGROW;
    const float sides = max(0.0f, SR_figureSides);
    const float ang0 = sutekhAtan2(fv, fu) + 1.5708f;
    float d;
    if (sides >= 3.0f) {
      const float lo = floor(sides), t = sides - lo;
      const float a = sutekhPolygon(frad, ang0, lo, size);
      d = t > 0.0f ? a + (sutekhPolygon(frad, ang0, lo + 1.0f, size) - a) * t : a;
    } else {
      const float disc = frad - size;
      d = sides > 0.0f ? disc + (sutekhPolygon(frad, ang0, 3.0f, size) - disc) * (sides / 3.0f) : disc;
    }
    const float core = clamp(0.5f - d * 25.0f, 0.0f, 1.0f);
    const float halo = exp(-fabs(d) * 9.0f) * 0.55f;
    const float f = clamp(core * (0.55f + 0.45f * s) + halo, 0.0f, 1.0f);
    s = s + (f - s) * SR_figure;
  }
  if (SR_key > 0.0f) {
    const float soft = max(0.005f, SR_keySoft);
    const float k = clamp((s - (SR_keyLevel - soft)) / (2.0f * soft), 0.0f, 1.0f);
    const float kk = k * k * (3.0f - 2.0f * k);
    s = s + (kk - s) * SR_key;
  }
  return s;
}

static float sutekhSignal(constant Params& p, float u, float v, thread float& hueOff) {
  hueOff = 0.0f;
  float s = sutekhChain(p, u, v);
  if (SR_sprites > 0.0f) {
    const float cell = 2.0f / max(2.0f, SR_spriteGrid);
    const float gx = (u + ST_ASP) / cell, gy = (v + 1.0f) / cell;
    const float cx = floor(gx), cy = floor(gy);
    const int px = clamp(int((gx - cx) * 10.0f) - 1, -1, 8);
    const int py = clamp(int((gy - cy) * 10.0f) - 1, -1, 8);
    const uint hc = sutekhHash(as_type<uint>(int(cx) * 7919 + int(cy) * 104729 + 13));
    const uint bits = sutekhHash(hc) & 0x7ffffffeu;
    const uint frameBits = (int(ST_SPRITEFRAME) & 1) != 0 ? bits ^ (sutekhHash(hc + 7) & 0x00ff0ff0u) : bits;
    float val = 0.0f;
    if (px >= 0 && px < 8 && py >= 0 && py < 8) {
      const int col = px < 4 ? px : 7 - px;
      if (((frameBits >> uint(py * 4 + col)) & 1u) != 0) {
        float cu = (cx + 0.5f) * cell - ST_ASP, cv = (cy + 0.5f) * cell - 1.0f;
        const float under = clamp(sutekhChain(p, cu, cv), 0.0f, 1.0f);
        val = under > 0.42f ? 0.55f + 0.45f * under : 0.0f;
      }
    }
    const float due = float(sutekhHash(hc + 3) & 0xffffu) / 65535.0f * 0.9f;
    const float here = clamp((ST_SPRITEGROW - due) * 10.0f, 0.0f, 1.0f) * ST_SPRITEFULL;
    hueOff = float(hc % 7u) / 7.0f * here;
    s = s + (val - s) * here;
  }
  return clamp(s, 0.0f, 1.0f);
}

static float sutekhPacked(device float4* a, int base, int i) { return a[base + (i >> 2)][i & 3]; }

kernel void sutekhClearMain(LARGS) {
  if (id.x >= p.srcW || id.y >= p.srcH) return;
  const int n = int(p.srcW * p.srcH), i = int(id.y * p.srcW + id.x);
  lumiaA[i] = float4(0.0f);
  lumiaA[n + i] = float4(0.0f);
}

kernel void sutekhLinesMain(LARGS) {
  const int IW = int(p.srcW), IH = int(p.srcH), n = IW * IH;
  const int e = int(id.y) * p.i0 + int(id.x);
  const int count = ST_LINEROWS * IW;
  if (e * 4 >= count) return;
  float4 out4 = float4(0.0f);
  for (int c = 0; c < 4; ++c) {
    const int i = e * 4 + c;
    if (i >= count) break;
    const int k = i / IW, x = i - k * IW;
    const float yk = 1.0f - (float(k - 1) + 0.5f) * ST_LINEDY;
    float ho;
    out4[c] = sutekhSignal(p, (float(x) + 0.5f) * 2.0f / float(IH) - ST_ASP, yk, ho);
  }
  lumiaA[3 * n + e] = out4;
}

kernel void sutekhMainMain(LARGS) {
  const int IW = int(p.srcW), IH = int(p.srcH), n = IW * IH;
  if (int(id.x) >= IW || int(id.y) >= IH) return;
  const int x = int(id.x), y = int(id.y), at = y * IW + x;
  const float v = 1.0f - (float(y) + 0.5f) * 2.0f / float(IH);
  const float u = (float(x) + 0.5f) * 2.0f / float(IH) - ST_ASP;
  float hueOff;
  const float s = sutekhSignal(p, u, v, hueOff);
  float sv = s * SR_fill;
  if (SR_lines > 0.001f) {
    const float lineDy = ST_LINEDY;
    const int rows = ST_LINEROWS;
    const int k0 = int(floor((1.0f - v) / lineDy));
    float best = 0.0f;
    for (int k = -1; k <= 2; ++k) {
      const int kk = clamp(k0 + k + 1, 0, rows - 1);
      const float yk = 1.0f - (float(kk - 1) + 0.5f) * lineDy;
      const float sk = sutekhPacked(lumiaA, 3 * n, kk * IW + x);
      const float lifted = yk + SR_lineLift * (sk - 0.3f) * 2.0f;
      const float d = (v - lifted) / ST_LINEHALF;
      best = max(best, (0.35f + 0.65f * sk) * exp(-d * d));
    }
    sv = sv + (best - sv) * SR_lines;
  }
  const float L = max(2.0f, SR_levels);
  const float xs = sv * L;
  const float xi = floor(xs), xf = xs - xi;
  const float ramp = clamp((xf - 0.75f) / 0.25f, 0.0f, 1.0f);
  const float q = clamp((xi + ramp * ramp * (3.0f - 2.0f * ramp) + 0.5f) / L, 0.0f, 1.0f);
  const float sq = sv + (q - sv) * SR_quant;
  const float base = clamp(sq, 0.0f, 1.0f);
  const float value = (SR_contrast == 1.0f ? base : pow(base, SR_contrast)) * SR_gain;
  float3 c = sutekhHsv(SR_hue + ST_COLOURTURN + SR_hueSpread * sq + ST_CYC + hueOff, clamp(SR_sat, 0.0f, 1.0f), value);
  if (SR_mono > 0.0f) c += (float3(SR_tintR, SR_tintG, SR_tintB) * value - c) * SR_mono;
  if (SR_beam > 0.001f && ST_BEAMON > 0.5f) {
    const float bv = min(1.5f, sutekhPacked(lumiaA, 2 * n, at)) * SR_beam;
    if (bv > 0.0f) c += ST_BEAMRGB * bv;
  }
  const uint3 dry = uint3(clamp(c, float3(0.0f), float3(1.0f)) * 255.0f + 0.5f);
  atomic_store_explicit(&lumiaAccum[p.i2 * n + at], dry.r | (dry.g << 8) | (dry.b << 16), memory_order_relaxed);
  if (ST_FBAMOUNT > 0.001f) {
    const float px = u * ST_FZC - v * ST_FZS, py = u * ST_FZS + v * ST_FZC;
    const float fx = (px + ST_ASP) * float(IH) * 0.5f - 0.5f;
    const float fy = (1.0f - py) * float(IH) * 0.5f - 0.5f;
    const int ix = int(floor(fx)), iy = int(floor(fy));
    const float wx = fx - float(ix), wy = fy - float(iy);
    const int x0 = clamp(ix, 0, IW - 1), x1 = clamp(ix + 1, 0, IW - 1);
    const int y0 = clamp(iy, 0, IH - 1), y1 = clamp(iy + 1, 0, IH - 1);
    float3 pc = lumiaA[p.i0 + y0 * IW + x0].rgb * ((1.0f - wx) * (1.0f - wy)) +
                lumiaA[p.i0 + y0 * IW + x1].rgb * (wx * (1.0f - wy)) +
                lumiaA[p.i0 + y1 * IW + x0].rgb * ((1.0f - wx) * wy) +
                lumiaA[p.i0 + y1 * IW + x1].rgb * (wx * wy);
    pc = sutekhTurn(p, ST_FBTURN, pc) * ST_FBAMOUNT;
    c = c + pc - c * pc;
  }
  if (SR_echo > 0.001f) {
    float fall = 0.62f * SR_echo;
    for (uint k = 0; k < 3; ++k) {
      const float slot = tabAt(p, ST_ECHOSLOT + k);
      if (slot < 0.0f) break;
      const uint e = atomic_load_explicit(&lumiaAccum[int(slot) * n + at], memory_order_relaxed);
      const uint e2 = atomic_load_explicit(&lumiaAccum[int(tabAt(p, ST_ECHONEXT + k)) * n + at], memory_order_relaxed);
      const float3 c1 = float3(float(e & 255u), float((e >> 8) & 255u), float((e >> 16) & 255u));
      const float3 c2 = float3(float(e2 & 255u), float((e2 >> 8) & 255u), float((e2 >> 16) & 255u));
      float3 ec = (c1 + (c2 - c1) * tabAt(p, ST_ECHOMIX + k)) / 255.0f * fall;
      ec = max(sutekhTurn(p, ST_ECHOTURN + k * 9, ec), float3(0.0f));
      c = c + ec - c * ec;
      fall *= 0.6f;
    }
  }
  lumiaA[p.i1 + at] = float4(clamp(c, float3(0.0f), float3(1.0f)), 0.0f);
}

kernel void sutekhBrightMain(LARGS) {
  if (id.x >= p.srcW || id.y >= p.srcH) return;
  const int at = int(id.y * p.srcW + id.x);
  lumiaB[at] = float4(max(lumiaA[p.i0 + at].rgb - 0.25f, float3(0.0f)) * 1.4f, 0.0f);
}

kernel void sutekhBlurMain(LARGS) {
  const int W = int(p.srcW), H = int(p.srcH);
  if (int(id.x) >= W || int(id.y) >= H) return;
  const int x = int(id.x), y = int(id.y);
  float3 acc = float3(0.0f);
  for (int k = -p.i1; k <= p.i1; ++k) {
    const int xx = p.i0 == 0 ? clamp(x + k, 0, W - 1) : x;
    const int yy = p.i0 == 0 ? y : clamp(y + k, 0, H - 1);
    acc += lumiaB[p.i2 + yy * W + xx].rgb;
  }
  lumiaB[p.i3 + y * W + x] = float4(acc / float(2 * p.i1 + 1), 0.0f);
}

kernel void sutekhGlowMain(LARGS) {
  if (id.x >= p.srcW || id.y >= p.srcH) return;
  const int n = int(p.srcW * p.srcH), at = int(id.y * p.srcW + id.x);
  const float3 c = lumiaA[p.i0 + at].rgb;
  const float3 g = min(lumiaB[at].rgb * SR_glow * 1.6f, float3(1.0f));
  lumiaB[2 * n + at] = float4(c + g - c * g, 0.0f);
}

static float3 sutekhYiq(float3 c) {
  return float3(0.299f * c.r + 0.587f * c.g + 0.114f * c.b, 0.596f * c.r - 0.274f * c.g - 0.322f * c.b,
                0.211f * c.r - 0.523f * c.g + 0.312f * c.b);
}
static float4 sutekhFrom(device float4* a, device float4* b, int buf, int at) { return buf == 0 ? a[at] : b[at]; }

kernel void sutekhCompositeMain(LARGS) {
  const int W = int(p.srcW), H = int(p.srcH), n = W * H;
  if (int(id.x) >= W || int(id.y) >= H) return;
  const int x = int(id.x), y = int(id.y);
  const float cmp = SR_composite;
  const int smear = 1 + int(cmp * 3.0f);
  float I = 0.0f, Q = 0.0f, cnt = 0.0f;
  for (int k = -smear; k <= smear; ++k) {
    const int xx = clamp(x + k - smear / 2, 0, W - 1);
    const float3 iq = sutekhYiq(sutekhFrom(lumiaA, lumiaB, p.i0, p.i1 + y * W + xx).rgb);
    I += iq.y; Q += iq.z; cnt += 1.0f;
  }
  I /= cnt; Q /= cnt;
  float Y = sutekhYiq(sutekhFrom(lumiaA, lumiaB, p.i0, p.i1 + y * W + x).rgb).x;
  Y += cmp * 0.18f * (fabs(I) + fabs(Q)) * sin(1.5708f * float(x + y) + ST_CRAWL);
  lumiaB[3 * n + y * W + x] = float4(clamp(float3(Y + 0.956f * I + 0.621f * Q, Y - 0.272f * I - 0.647f * Q,
                                                  Y - 1.106f * I + 1.703f * Q), float3(0.0f), float3(1.0f)), 0.0f);
}

// Match the exact rational CPU/HLSL block-centre sampling.
int sutekhBlockCoordinate(uint coordinate, uint outSize, uint inSize, uint blockSize) {
  const uint block = ((2u * coordinate + 1u) * inSize) / (2u * outSize * blockSize);
  return int(min(inSize - 1u, block * blockSize + blockSize / 2u));
}
kernel void sutekhDrawMain(LARGS) {
  if (id.x >= p.width || id.y >= p.height) return;
  const int IW = int(p.srcW), IH = int(p.srcH);
  const int x = int(id.x), y = int(id.y);
  const float sxK = float(IW) / float(p.width), syK = float(IH) / float(p.height);
  const float scanPeriod = max(2.0f, float(p.height) / float(min(IH, 288)));
  const float sy = (float(y) + 0.5f) * syK - 0.5f;
  const float sx = (float(x) + 0.5f) * sxK - 0.5f;
  const int iy = clamp(int(floor(sy)), 0, IH - 1), iy1 = min(IH - 1, iy + 1);
  const int ix = clamp(int(floor(sx)), 0, IW - 1), ix1 = min(IW - 1, ix + 1);
  const float wy = clamp(sy - floor(sy), 0.0f, 1.0f), wx = clamp(sx - floor(sx), 0.0f, 1.0f);
  const float3 c00 = sutekhFrom(lumiaA, lumiaB, p.i0, p.i1 + iy * IW + ix).rgb;
  const float3 c01 = sutekhFrom(lumiaA, lumiaB, p.i0, p.i1 + iy * IW + ix1).rgb;
  const float3 c10 = sutekhFrom(lumiaA, lumiaB, p.i0, p.i1 + iy1 * IW + ix).rgb;
  const float3 c11 = sutekhFrom(lumiaA, lumiaB, p.i0, p.i1 + iy1 * IW + ix1).rgb;
  const float3 top = c00 + (c01 - c00) * wx, bot = c10 + (c11 - c10) * wx;
  float3 px = top + (bot - top) * wy;
  const float blockMix = ST_BLOCKMIX;
  if (blockMix > 0.0f) {
    const uint b0 = uint(ST_B0), b1 = uint(ST_B1);
    const int qx0 = sutekhBlockCoordinate(id.x, p.width, p.srcW, b0);
    const int qx1 = sutekhBlockCoordinate(id.x, p.width, p.srcW, b1);
    const int qy0 = sutekhBlockCoordinate(id.y, p.height, p.srcH, b0);
    const int qy1 = sutekhBlockCoordinate(id.y, p.height, p.srcH, b1);
    const float3 a = sutekhFrom(lumiaA, lumiaB, p.i0, p.i1 + qy0 * IW + qx0).rgb;
    const float3 b = sutekhFrom(lumiaA, lumiaB, p.i0, p.i1 + qy1 * IW + qx1).rgb;
    px += (a + (b - a) * ST_BW - px) * blockMix;
  }
  const float scanK = 1.0f - SR_scan * 0.55f * (0.5f - 0.5f * cos(SUTEKH_TAU * (float(y) + 0.5f) / scanPeriod));
  float nz = 0.0f;
  if (ST_NOISE > 0.0f) {
    nz = (float(sutekhHash((uint(y) * 8191u + uint(x)) ^ p.frame) & 0xffffu) / 65535.0f - 0.5f) * ST_NOISE;
  }
  const float3 vv = (px * scanK + nz) * ST_BRIGHT;
  put(dst, id, float4(floor(clamp(vv, float3(0.0f), float3(1.0f)) * 255.0f + 0.5f), 255.0f));
}

// ---------------------------------------------------------------------------
// NEON DRIFT (engine/neon_drift.hpp and gpu_effects.hlsl neonMain, line for line; the reference: its thingRaw, thingIn,
// thingDistance, thingSurface and shadeRay, step for step). The CPU moves the
// camera on and works out the frame's numbers (neondrift::packForCard): tab
// 0-11 the eye and its three axes, 12 the lens, 13 the shape, 14 the view
// (0 flat, 1 360), 15-23 the frame's controls, 24 the march's steps.
// Params.frame is the cue's dice. One pass: every pixel is a ray.
// ---------------------------------------------------------------------------
#define ND_KINDS 18
#define ND_LOGO_N 128
#define ND_MODEL_N 48
#define ND_MODEL_HALF 1.2f
#define ND_RIBBONS 7
#define ND_PERIOD 3600.0f
#define ND_WAVE (6.2831853f / ND_PERIOD)
#define ND_CLEAR 1.2f
#define ND_HALF_T 0.16f
constant float ND_CELL[2] = {6.0f, 2.0f};
constant int ND_PERIOD_CELLS[2] = {600, 1800};
constant float ND_REACH[ND_KINDS] = {0.0f, 1.80f, 1.58f, 1.52f, 1.78f, 1.27f, 1.05f, 1.45f, 0.45f,
                                         1.20f, 1.31f, 1.78f, 1.27f, 1.22f, 1.00f, 0.0f, 0.0f, 0.0f};
constant float ND_RIBBON_BASE[ND_RIBBONS] = {2.3f, 4.0f, 5.7f, 7.4f, 9.6f, 12.3f, 15.0f};
constant int ND_NEONS[8] = {0, 0, 1, 1, 3, 3, 5, 2};
constant int ND_PAINTS[8] = {3, 3, 5, 5, 4, 4, 6, 1};
// The stripes' colours, four or five to a set (ndStripes reads n of them).
constant int ND_STRIPES[12 * 5] = {
    3, 4, 5, 4, 0,    5, 4, 3, 0, 0,    1, 6, 0, 6, 0,    3, 5, 3, 4, 0,   // ribbons 0-3
    5, 3, 4, 3, 0,    3, 4, 0, 4, 0,    6, 1, 3, 4, 0,                     // ribbons 4-6
    3, 4, 5, 0, 1,    6, 0, 1, 2, 0,    5, 3, 4, 3, 0,                     // disc, ball, arrow
    3, 5, 4, 1, 0,    4, 3, 5, 3, 6};                                      // pill, drum

struct NdFrame {
  float density, sizeK, wind, glowK, hueTurn, brightK, ribbonCount, turn, flow;
  uint seed;
  int pictureOn, models;   // where the picture shows (-1: none), models loaded
  float picHx, picHy, logoHx, logoHy;
  constant Params* P;
  device atomic_uint* acc;
  device float4* fl;
};
// The frame's numbers past the first 25, and the operator's own (the colour
// set, the kinds' running totals, the picture, the logo and the models): the
// tab and two buffers, read here so the .metal copy can reach them through F.
static float ndTab(NdFrame F, uint i) { return F.P->tab[i >> 2][i & 3]; }
static uint ndWord(NdFrame F, uint i) { return atomic_load_explicit(&F.acc[i], memory_order_relaxed); }
static float ndFloat(NdFrame F, uint i) { return F.fl[i >> 2][i & 3]; }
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

static uint ndHash(uint x) {
  x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; x ^= x >> 16;
  return x;
}
static uint ndCellHash(int ix, int iy, int iz, uint seed) {
  uint h = ndHash(uint(ix) * 0x8da6b343u ^ seed);
  h = ndHash(h ^ uint(iy) * 0xd8163841u);
  return ndHash(h ^ uint(iz) * 0xcb1ab31fu);
}
static float ndDie(uint h, uint k) { return float(ndHash(h + k * 0x9e3779b9u) & 0xFFFFFFu) / 16777215.0f; }
static float ndFract(float x) { return x - floor(x); }
static float ndSmooth(float a, float b, float x) { const float t = clamp((x - a) / (b - a), 0.0f, 1.0f); return t * t * (3.0f - 2.0f * t); }

static float3 ndHsv(float h, float s, float v) {
  h = ndFract(h) * 6.0f;
  const int i = int(h);
  const float f = h - float(i), p = v * (1.0f - s), q = v * (1.0f - s * f), t = v * (1.0f - s * (1.0f - f));
  const int k = i % 6;
  if (k == 0) return float3(v, t, p);
  if (k == 1) return float3(q, v, p);
  if (k == 2) return float3(p, v, t);
  if (k == 3) return float3(p, q, v);
  if (k == 4) return float3(t, p, v);
  return float3(v, p, q);
}
static float3 ndColour(NdFrame F, int i) {
  const uint k = uint(((i % 7) + 7) % 7);
  return float3(ndTab(F, 25u + k * 3u), ndTab(F, 26u + k * 3u), ndTab(F, 27u + k * 3u));
}
static float ndReach(NdFrame F, int kind) { return kind >= 15 ? ndTab(F, uint(90 + kind - 15)) : ND_REACH[kind]; }

// The operator's own, read as neon_drift.hpp reads them.
static float3 ndUnpack(uint c) { return float3(float(c & 255u), float((c >> 8) & 255u), float((c >> 16) & 255u)) / 255.0f; }
static float3 ndPicture(NdFrame F, float u, float v) {
  const int w = int(ndTab(F, 82u)), h = int(ndTab(F, 83u));
  const float x = clamp(u * float(w) - 0.5f, 0.0f, float(w - 1));
  const float y = clamp(v * float(h) - 0.5f, 0.0f, float(h - 1));
  const int x0 = int(x), y0 = int(y);
  const int x1 = min(w - 1, x0 + 1), y1 = min(h - 1, y0 + 1);
  const float fx = x - float(x0), fy = y - float(y0);
  const float3 a = mix(ndUnpack(ndWord(F, uint(y0 * w + x0))), ndUnpack(ndWord(F, uint(y0 * w + x1))), fx);
  const float3 b = mix(ndUnpack(ndWord(F, uint(y1 * w + x0))), ndUnpack(ndWord(F, uint(y1 * w + x1))), fx);
  return mix(a, b, fy);
}
static void ndLogoCell(float x, float y, thread int& x0, thread int& y0, thread float& fx, thread float& fy) {
  const float n = float(ND_LOGO_N);
  const float gx = clamp((x * 0.5f + 0.5f) * n - 0.5f, 0.0f, n - 1.001f);
  const float gy = clamp((0.5f - y * 0.5f) * n - 0.5f, 0.0f, n - 1.001f);
  x0 = int(gx);
  y0 = int(gy);
  fx = gx - float(x0);
  fy = gy - float(y0);
}
static float ndLogoField(NdFrame F, float x, float y) {
  int x0, y0; float fx, fy;
  ndLogoCell(x, y, x0, y0, fx, fy);
  const uint i = uint(y0 * ND_LOGO_N + x0);
  const float a = mix(ndFloat(F, i), ndFloat(F, i + 1u), fx), b = mix(ndFloat(F, i + uint(ND_LOGO_N)), ndFloat(F, i + uint(ND_LOGO_N) + 1u), fx);
  const float ox = max(0.0f, abs(x) - 1.0f), oy = max(0.0f, abs(y) - 1.0f);
  return mix(a, b, fy) + sqrt(ox * ox + oy * oy);
}
static float3 ndLogoColour(NdFrame F, float x, float y) {
  int x0, y0; float fx, fy;
  ndLogoCell(x, y, x0, y0, fx, fy);
  const uint i = uint(ndTab(F, 94u)) + uint(y0 * ND_LOGO_N + x0);
  const float3 a = mix(ndUnpack(ndWord(F, i)), ndUnpack(ndWord(F, i + 1u)), fx);
  const float3 b = mix(ndUnpack(ndWord(F, i + uint(ND_LOGO_N))), ndUnpack(ndWord(F, i + uint(ND_LOGO_N) + 1u)), fx);
  return mix(a, b, fy);
}
static float ndModelField(NdFrame F, int m, float3 q) {
  const float n = float(ND_MODEL_N);
  const float gx = clamp((q.x * 0.5f + 0.5f) * n - 0.5f, 0.0f, n - 1.001f);
  const float gy = clamp((q.y * 0.5f + 0.5f) * n - 0.5f, 0.0f, n - 1.001f);
  const float gz = clamp((q.z * 0.5f + 0.5f) * n - 0.5f, 0.0f, n - 1.001f);
  const int x0 = int(gx), y0 = int(gy), z0 = int(gz);
  const float fx = gx - float(x0), fy = gy - float(y0), fz = gz - float(z0);
  const uint N = uint(ND_MODEL_N);
  const uint base = uint(ND_LOGO_N * ND_LOGO_N) + uint(m) * N * N * N;
  const uint i = base + (uint(z0) * N + uint(y0)) * N + uint(x0);
  const uint dy = N, dz = N * N;
  const float c00 = mix(ndFloat(F, i), ndFloat(F, i + 1u), fx), c10 = mix(ndFloat(F, i + dy), ndFloat(F, i + dy + 1u), fx);
  const float c01 = mix(ndFloat(F, i + dz), ndFloat(F, i + dz + 1u), fx), c11 = mix(ndFloat(F, i + dz + dy), ndFloat(F, i + dz + dy + 1u), fx);
  const float inside = mix(mix(c00, c10, fy), mix(c01, c11, fy), fz);
  const float3 o = max(abs(q) - float3(1.0f, 1.0f, 1.0f), float3(0.0f));
  return inside + length(o);
}

static void ndPath(float z, float wind, thread float& x, thread float& y) {
  const float a = 1.2f + 6.0f * wind;
  x = a * (0.62f * sin(z * (26.0f * ND_WAVE)) + 0.38f * sin(z * (63.0f * ND_WAVE) + 1.3f));
  y = a * (0.50f * cos(z * (21.0f * ND_WAVE) + 0.4f) + 0.30f * sin(z * (53.0f * ND_WAVE) + 2.1f));
}

static float ndRibbonRadius(int i, float z) { return ND_RIBBON_BASE[i] + 0.7f * sin(z * (29.0f * ND_WAVE)); }
static float ndRibbonHalfWidth(int i) { return i < 4 ? 1.0f : 2.1f; }

static NdRibbon ndRibbonDistance(float3 p, float count, float wind) {
  NdRibbon best;
  best.d = 1e9f; best.which = -1; best.across = 0.0f;
  const int n = min(ND_RIBBONS, int(ceil(count - 0.001f)));
  if (n <= 0) return best;
  float px, py;
  ndPath(p.z, wind, px, py);
  const float dx = p.x - px, dy = p.y - py;
  for (int i = 0; i < n; ++i) {
    const float fi = float(i);
    const float grow = clamp(count - fi, 0.0f, 1.0f);
    const float radius = ndRibbonRadius(i, p.z);
    const float w = (11.0f + 6.0f * fi) * ND_WAVE * ((i % 2) != 0 ? -1.0f : 1.0f);
    const float ang = p.z * w + fi * 2.399f;
    const float cx = radius * cos(ang), cy = radius * sin(ang);
    const float vx = dx - cx, vy = dy - cy;
    const float tw = ang + 1.5707963f + 0.5f * sin(p.z * (40.0f * ND_WAVE) + fi);
    const float ux = cos(tw), uy = sin(tw);
    const float a = vx * ux + vy * uy, b = -vx * uy + vy * ux;
    const float halfW = ndRibbonHalfWidth(i) * grow;
    const float qa = abs(a) - halfW, qb = abs(b) - ND_HALF_T * min(1.0f, grow * 3.0f);
    const float d2 = sqrt(max(qa, 0.0f) * max(qa, 0.0f) + max(qb, 0.0f) * max(qb, 0.0f)) + min(max(qa, qb), 0.0f);
    const float slope = radius * abs(w) + 0.15f;
    const float d = (d2 - 0.06f) / sqrt(1.0f + slope * slope) * 0.85f;
    if (d < best.d) { best.d = d; best.which = i; best.across = halfW > 0.0f ? a / halfW : 0.0f; }
  }
  return best;
}

static void ndRotAxes(float a, float b, float c, thread float3& ax, thread float3& ay, thread float3& az) {
  const float ca = cos(a), sa = sin(a), cb = cos(b), sb = sin(b), cc = cos(c), sc = sin(c);
  ax = float3(ca * cc + sa * sb * sc, cb * sc, -sa * cc + ca * sb * sc);
  ay = float3(-ca * sc + sa * sb * cc, cb * cc, sa * sc + ca * sb * cc);
  az = float3(sa * cb, -sb, ca * cb);
}

static NdThing ndEmpty() {
  NdThing t;
  t.kind = 0; t.centre = float3(0.0f, 0.0f, 0.0f);
  t.ax = float3(1.0f, 0.0f, 0.0f); t.ay = float3(0.0f, 1.0f, 0.0f); t.az = float3(0.0f, 0.0f, 1.0f);
  t.s = 1.0f; t.dim = float3(1.0f, 1.0f, 1.0f); t.c0 = 0; t.c1 = 1; t.c2 = 2; t.phase = 0.0f; t.model = 0;
  return t;
}

static NdThing ndThingRaw(int ix, int iy, int iz, int layer, NdFrame F) {
  NdThing t = ndEmpty();
  const float kCell = ND_CELL[layer];
  const int pc = ND_PERIOD_CELLS[layer];
  const int wz = ((iz % pc) + pc) % pc;
  const uint h = ndCellHash(ix, iy, wz, F.seed + uint(layer) * 0x2545f491u);
  if (ndDie(h, 0) > F.density * (layer == 0 ? 1.0f : 0.55f)) return t;
  const float pick = ndDie(h, 1);
  int kind = 0;
  for (int k = 1; k < ND_KINDS; ++k) {
    const float c = ndTab(F, uint(46 + layer * ND_KINDS + k)), before = ndTab(F, uint(46 + layer * ND_KINDS + k - 1));
    if (pick <= c && c > before) { kind = k; break; }
  }
  if (kind == 0) return t;
  const float reach = ndReach(F, kind);
  const float halfCell = kCell * 0.5f;
  float s = kCell * (layer == 0 ? 0.13f + 0.15f * ndDie(h, 2) : 0.12f + 0.12f * ndDie(h, 2)) * F.sizeK *
            (kind == 4 ? 1.15f : 1.0f);
  s = min(s, halfCell * 0.98f / reach);
  const float room = max(0.0f, halfCell - s * reach);
  const float3 c = float3((float(ix) + 0.5f) * kCell + (ndDie(h, 3) - 0.5f) * 2.0f * room,
                          (float(iy) + 0.5f) * kCell + (ndDie(h, 4) - 0.5f) * 2.0f * room,
                          (float(iz) + 0.5f) * kCell + (ndDie(h, 5) - 0.5f) * 2.0f * room);
  float px, py;
  ndPath(c.z, F.wind, px, py);
  const float off = sqrt((c.x - px) * (c.x - px) + (c.y - py) * (c.y - py));
  if (off < ND_CLEAR + s * reach) return t;
  if (ndRibbonDistance(c, float(ND_RIBBONS), F.wind).d < s * reach + 0.15f) return t;
  t.kind = kind;
  t.centre = c;
  t.s = s;
  if (kind == 1) t.dim = float3(0.45f + 0.55f * ndDie(h, 14), 0.45f + 0.55f * ndDie(h, 15), 0.45f + 0.55f * ndDie(h, 16)) * s;
  else t.dim = float3(s, s, s);
  const float rate = (floor(ndDie(h, 6) * 8.999f) - 4.0f) * 0.25f;
  ndRotAxes(ndDie(h, 7) * 6.2832f + F.turn * rate, ndDie(h, 8) * 6.2832f + F.turn * 0.5f * rate,
            ndDie(h, 9) * 6.2832f, t.ax, t.ay, t.az);
  t.c0 = ND_NEONS[int(ndDie(h, 10) * 7.999f)];
  t.c1 = ND_PAINTS[int(ndDie(h, 11) * 7.999f)];
  t.c2 = int(ndDie(h, 12) * 7.0f);
  t.phase = ndDie(h, 13) * 6.2832f;
  t.model = F.models > 0 ? min(F.models - 1, int(ndDie(h, 17) * float(F.models))) : 0;
  return t;
}

static NdThing ndThingIn(int ix, int iy, int iz, int layer, NdFrame F) {
  NdThing t = ndThingRaw(ix, iy, iz, layer, F);
  if (layer == 1 && t.kind != 0) {
    const NdThing big = ndThingRaw(int(floor(t.centre.x / ND_CELL[0])), int(floor(t.centre.y / ND_CELL[0])),
                                   int(floor(t.centre.z / ND_CELL[0])), 0, F);
    if (big.kind != 0 && length(t.centre - big.centre) < t.s * ndReach(F, t.kind) + big.s * ndReach(F, big.kind) + 0.1f) t.kind = 0;
  }
  return t;
}

static float ndBox(float3 p, float3 b) {
  const float3 q = abs(p) - b;
  return length(max(q, float3(0.0f))) + min(max(q.x, max(q.y, q.z)), 0.0f);
}
static float ndBoxEdges(float3 p, float3 b, float r) {
  p = abs(p) - b;
  const float3 q = abs(p + float3(r, r, r)) - float3(r, r, r);
  return min(min(length(max(float3(p.x, q.y, q.z), float3(0.0f))) + min(max(p.x, max(q.y, q.z)), 0.0f),
                 length(max(float3(q.x, p.y, q.z), float3(0.0f))) + min(max(q.x, max(p.y, q.z)), 0.0f)),
             length(max(float3(q.x, q.y, p.z), float3(0.0f))) + min(max(q.x, max(q.y, p.z)), 0.0f));
}
static float ndTriangle(float px, float py, float r) {
  const float k = 1.7320508f;
  px = abs(px) - r;
  py = py + r / k;
  if (px + k * py > 0.0f) { const float nx = (px - k * py) * 0.5f, ny = (-k * px - py) * 0.5f; px = nx; py = ny; }
  px -= min(max(px, -2.0f * r), 0.0f);
  const float l = sqrt(px * px + py * py);
  return py < 0.0f ? l : -l;
}
static float ndArrow(float px, float py, float s) {
  const float qx = abs(px + s * 0.35f) - s * 0.55f, qy = abs(py) - s * 0.2f;
  const float shaft = sqrt(max(qx, 0.0f) * max(qx, 0.0f) + max(qy, 0.0f) * max(qy, 0.0f)) + min(max(qx, qy), 0.0f);
  const float head = ndTriangle(py, px - s * 0.2f, s * 0.62f);
  return min(shaft, head);
}
static float ndStar(float px, float py, float r, float rf) {
  const float k1x = 0.809016994f, k1y = -0.587785252f, k2x = -k1x, k2y = k1y;
  px = abs(px);
  const float d1 = 2.0f * max(k1x * px + k1y * py, 0.0f);
  px -= d1 * k1x; py -= d1 * k1y;
  const float d2 = 2.0f * max(k2x * px + k2y * py, 0.0f);
  px -= d2 * k2x; py -= d2 * k2y;
  px = abs(px);
  py -= r;
  const float bax = rf * -k1y - 0.0f, bay = rf * k1x - 1.0f;
  const float h = min(max((px * bax + py * bay) / (bax * bax + bay * bay), 0.0f), r);
  const float ex = px - bax * h, ey = py - bay * h;
  const float l = sqrt(ex * ex + ey * ey);
  return py * bax - px * bay < 0.0f ? -l : l;
}

static float3 ndLocal(NdThing t, float3 p) {
  const float3 q = p - t.centre;
  return float3(dot(q, t.ax), dot(q, t.ay), dot(q, t.az));
}

static NdHit ndHit(float d, float glow) { NdHit h; h.d = d; h.glow = glow; return h; }

static NdHit ndThingDistance(NdThing t, float3 p, NdFrame F) {
  const float3 q = ndLocal(t, p);
  const float s = t.s;
  const int k = t.kind;
  if (k == 1) return ndHit(ndBox(q, t.dim) - s * 0.04f, ndBoxEdges(q, t.dim, s * 0.06f));
  if (k == 2) {
    const float d = max(ndBox(q, float3(s * 1.1f, s * 1.1f, s * 0.06f)), -ndBox(q, float3(s * 0.86f, s * 0.86f, s)));
    return ndHit(d, d);
  }
  if (k == 3) {
    const float d2 = max(ndTriangle(q.x, q.y, s * 1.3f), -ndTriangle(q.x, q.y, s * 1.0f));
    const float d = max(d2, abs(q.z) - s * 0.07f);
    return ndHit(d, d);
  }
  if (k == 4) { const float d = ndBox(q, float3(s, s, s)) - s * 0.03f; return ndHit(d, d + s * 0.15f); }
  if (k == 5) {
    const float dr = sqrt(q.x * q.x + q.y * q.y) - s * 1.25f, dz = abs(q.z) - s * 0.10f;
    const float d = min(max(dr, dz), 0.0f) + sqrt(max(dr, 0.0f) * max(dr, 0.0f) + max(dz, 0.0f) * max(dz, 0.0f));
    return ndHit(d, d + s * 0.2f);
  }
  if (k == 6) return ndHit(length(q) - s * 1.05f, 1e9f);
  if (k == 8) { const float d = length(q) - s * 0.45f; return ndHit(d, d); }
  if (k == 7) return ndHit(max(ndArrow(q.x, q.y, s * 1.3f), abs(q.z) - s * 0.18f), 1e9f);
  if (k == 9) {
    const float rx = sqrt(q.x * q.x + q.y * q.y) - s * 1.02f;
    const float d = sqrt(rx * rx + q.z * q.z) - s * 0.18f;
    return ndHit(d, d);
  }
  if (k == 10) { const float3 a = abs(q); return ndHit((a.x + a.y + a.z * 0.7f - s * 1.3f) * 0.6f, 1e9f); }
  if (k == 11) {
    const float bars = ndBoxEdges(q, float3(s, s, s), s * 0.05f);
    const float core = length(q) - s * 0.38f;
    return ndHit(min(bars, core), min(bars + s * 0.25f, core));
  }
  if (k == 12) {
    const float x = q.x - min(max(q.x, -s * 0.8f), s * 0.8f);
    return ndHit(sqrt(x * x + q.y * q.y + q.z * q.z) - s * 0.45f, 1e9f);
  }
  if (k == 13) {
    const float d = max(ndStar(q.x, q.y, s * 1.2f, 0.45f), abs(q.z) - s * 0.16f);
    return ndHit(d, d + s * 0.12f);
  }
  if (k == 14) {
    const float dr = sqrt(q.x * q.x + q.y * q.y) - s * 0.8f, dz = abs(q.z) - s * 0.55f;
    return ndHit(min(max(dr, dz), 0.0f) + sqrt(max(dr, 0.0f) * max(dr, 0.0f) + max(dz, 0.0f) * max(dz, 0.0f)), 1e9f);
  }
  if (k == 15) {
    const float3 b = float3(F.picHx * s, F.picHy * s, s * 0.05f);
    return ndHit(ndBox(q, b) - s * 0.01f, ndBoxEdges(q, b, s * 0.05f));
  }
  if (k == 16) {
    const float kk = max(F.logoHx, F.logoHy) * s;
    const float dr = ndLogoField(F, q.x / kk, q.y / kk) * kk, dz = abs(q.z) - s * 0.16f;
    const float d = min(max(dr, dz), 0.0f) + sqrt(max(dr, 0.0f) * max(dr, 0.0f) + max(dz, 0.0f) * max(dz, 0.0f));
    return ndHit(d, max(dr, dz) + s * 0.08f);
  }
  if (k == 17) {
    const float kk = s * ND_MODEL_HALF;
    return ndHit(ndModelField(F, t.model, q * (1.0f / kk)) * kk, 1e9f);
  }
  return ndHit(1e9f, 1e9f);
}

// Bands of colour with a thin dark line between each: n colours of set `group`.
static float3 ndStripes(float x, int group, int n, NdFrame F) {
  const float f = ndFract(x) * float(n);
  const int k = int(f);
  const float e = f - float(k);
  const float seam = ndSmooth(0.0f, 0.06f, e) * ndSmooth(1.0f, 0.94f, e);
  return ndColour(F, ND_STRIPES[group * 5 + min(k, n - 1)]) * (0.25f + 0.75f * seam);
}

static void ndSurface(NdThing t, float3 q, float3 n, NdFrame F, thread float3& albedo, thread float3& emit) {
  const float s = t.s;
  const float3 neon = ndColour(F, t.c0);
  const float3 paint = ndColour(F, t.c1);
  albedo = float3(0.0f, 0.0f, 0.0f);
  emit = float3(0.0f, 0.0f, 0.0f);
  const int k = t.kind;
  if (k == 1) {
    const float lit = ndSmooth(s * 0.10f, 0.0f, ndBoxEdges(q, t.dim, s * 0.06f));
    albedo = paint * 0.12f + float3(0.03f, 0.03f, 0.05f);
    const float3 a = float3(abs(q.x) / t.dim.x, abs(q.y) / t.dim.y, abs(q.z) / t.dim.z);
    const float m = max(a.x, max(a.y, a.z));
    float u, v, su, sv;
    if (m == a.x) { u = a.y; v = a.z; su = q.z / t.dim.z * (q.x > 0.0f ? -1.0f : 1.0f); sv = q.y / t.dim.y; }
    else if (m == a.y) { u = a.x; v = a.z; su = q.x / t.dim.x; sv = q.z / t.dim.z * (q.y > 0.0f ? -1.0f : 1.0f); }
    else { u = a.x; v = a.y; su = q.x / t.dim.x * (q.z > 0.0f ? 1.0f : -1.0f); sv = q.y / t.dim.y; }
    const float inner = abs(max(u, v) - 0.55f) * s;
    emit = neon * (2.2f * lit + ndSmooth(s * 0.05f, 0.0f, inner) * 0.5f);
    if (F.pictureOn >= 1 && max(u, v) < 0.55f) emit = emit + ndPicture(F, su / 1.1f + 0.5f, 0.5f - sv / 1.1f) * (1.3f * (1.0f - lit));
  } else if (k == 2 || k == 3) {
    albedo = paint * 0.3f;
    emit = neon * (1.6f + 0.6f * (1.0f - abs(n.z)));
  } else if (k == 4) {
    const float3 a = abs(q);
    const float m = max(a.x, max(a.y, a.z));
    float u, v;
    int face;
    if (m == a.x) { u = q.y; v = q.z; face = q.x > 0.0f ? 0 : 1; }
    else if (m == a.y) { u = q.x; v = q.z; face = q.y > 0.0f ? 2 : 3; }
    else { u = q.x; v = q.y; face = q.z > 0.0f ? 4 : 5; }
    const float gu = (u / (2.0f * s) + 0.5f) * 4.0f, gv = (v / (2.0f * s) + 0.5f) * 4.0f;
    const float fu = ndFract(gu), fv = ndFract(gv);
    const float bar = min(min(fu, 1.0f - fu), min(fv, 1.0f - fv));
    const float pane = ndSmooth(0.06f, 0.14f, bar);
    const uint ph = ndHash(uint(int(gu) + 16 * int(gv) + 256 * face) ^ uint(t.phase * 1000.0f));
    const float on = F.pictureOn >= 2 || ndDie(ph, 1) < 0.72f ? 1.0f : 0.15f;
    const int pc = ndDie(ph, 2) < 0.5f ? 0 : (ndDie(ph, 3) < 0.5f ? 5 : 1);
    float3 paneC = ndColour(F, pc);
    paneC = paneC + (float3(1.0f, 1.0f, 1.0f) - paneC) * 0.45f;
    if (F.pictureOn >= 2) paneC = ndPicture(F, u / (2.0f * s) + 0.5f, 0.5f - v / (2.0f * s)) * 1.15f;
    const float flicker = 0.85f + 0.15f * sin(F.flow * 2.0f + ndDie(ph, 4) * 6.28f);
    const float gold = ndSmooth(s * 0.04f, 0.0f, ndBoxEdges(q, float3(s, s, s), s * 0.07f));
    const float3 dark = float3(0.10f, 0.09f, 0.08f) * (1.0f - pane);
    albedo = dark + (float3(0.95f, 0.65f, 0.2f) - dark) * gold;
    emit = paneC * (pane * on * (1.0f - gold) * 1.5f * flicker);
  } else if (k == 5) {
    const float r = sqrt(q.x * q.x + q.y * q.y) / (s * 1.25f);
    const float ang = atan2(q.y, q.x) / 6.2832f;
    const float sp = r * 4.0f + ang * 1.0f - F.flow * 0.25f + t.phase;
    albedo = abs(n.z) < 0.5f ? paint * 0.5f : ndStripes(sp, 7, 5, F);
    emit = neon * (ndSmooth(0.06f, 0.0f, abs(r - 0.93f)) * 1.6f) + albedo * 0.35f;
  } else if (k == 6) {
    const float3 p = q * (1.0f / s);
    const float w = p.y * 3.0f + 1.4f * sin(p.x * 3.1f + t.phase + F.flow * 0.3f) + 0.9f * sin(p.z * 4.3f - p.y * 2.0f);
    albedo = ndStripes(w * 0.35f, 8, 4, F) * 1.1f;
    emit = albedo * 0.25f;
  } else if (k == 7) {
    albedo = abs(n.z) > 0.5f ? ndStripes(q.x / (s * 2.6f) + 0.5f + t.phase, 9, 4, F) : paint * 0.4f;
    emit = albedo * 0.15f;
  } else if (k == 9) {
    const float ang = atan2(q.y, q.x) / 6.2832f;
    const float band = ndSmooth(0.35f, 0.5f, abs(ndFract(ang * 6.0f + F.flow * 0.1f) - 0.5f) * 2.0f);
    albedo = paint * 0.3f;
    const float3 other = ndColour(F, t.c2);
    emit = (neon + (other - neon) * (band * 0.6f)) * 1.5f;
  } else if (k == 10) {
    const int face = (q.x > 0.0f ? 1 : 0) + (q.y > 0.0f ? 2 : 0) + (q.z > 0.0f ? 4 : 0);
    albedo = ndColour(F, t.c2 + face) * 0.85f;
    emit = albedo * 0.3f;
  } else if (k == 11) {
    if (length(q) - s * 0.38f < s * 0.05f) {
      albedo = float3(0.1f, 0.1f, 0.1f);
      emit = (neon + (float3(1.0f, 1.0f, 1.0f) - neon) * 0.4f) * 2.4f;
    } else {
      albedo = float3(0.95f, 0.62f, 0.18f);
      emit = neon * 0.25f;
    }
  } else if (k == 12) {
    albedo = ndStripes(q.x / (s * 1.25f) * 1.5f + t.phase * 0.2f, 10, 4, F) * 1.05f;
    emit = albedo * 0.15f;
  } else if (k == 13) {
    const float3 yel = ndColour(F, 5), org = ndColour(F, 3);
    albedo = yel + (org - yel) * clamp(length(float3(q.x, q.y, 0.0f)) / (s * 1.2f), 0.0f, 1.0f);
    emit = abs(n.z) > 0.5f ? albedo * 0.35f : neon * 1.6f;
  } else if (k == 14) {
    const bool side = abs(n.z) < 0.5f;
    albedo = side ? ndStripes(q.z / (s * 1.1f) + 0.5f, 11, 5, F) : paint * 0.5f;
    const float r = sqrt(q.x * q.x + q.y * q.y) / (s * 0.8f);
    emit = side ? albedo * 0.1f : neon * (ndSmooth(0.08f, 0.0f, abs(r - 0.75f)) * 1.6f);
  } else if (k == 8) {
    albedo = float3(0.1f, 0.1f, 0.1f);
    emit = (neon + (float3(1.0f, 1.0f, 1.0f) - neon) * 0.55f) * 2.6f;
  } else if (k == 15) {
    const float lit = ndSmooth(s * 0.06f, 0.0f, ndBoxEdges(q, float3(F.picHx * s, F.picHy * s, s * 0.05f), s * 0.05f));
    albedo = paint * 0.15f;
    if (abs(n.z) > 0.5f) {
      const float u = q.x / (2.0f * F.picHx * s) + 0.5f, v = 0.5f - q.y / (2.0f * F.picHy * s);
      emit = ndPicture(F, q.z > 0.0f ? u : 1.0f - u, v) * (1.3f * (1.0f - lit)) + neon * (2.0f * lit);
    } else {
      emit = neon * (2.0f * lit);
    }
  } else if (k == 16) {
    const float kk = max(F.logoHx, F.logoHy) * s;
    if (abs(n.z) > 0.5f) {
      const float3 c = ndLogoColour(F, (q.z > 0.0f ? q.x : -q.x) / kk, q.y / kk);
      albedo = c * 0.6f;
      emit = c * 0.9f;
    } else {
      albedo = paint * 0.3f;
      emit = neon * 1.5f;
    }
  } else if (k == 17) {
    const float c = ndFract(q.y / (s * ND_MODEL_HALF) * 2.5f - F.flow * 0.1f);
    const float contour = ndSmooth(0.08f, 0.0f, min(c, 1.0f - c));
    const float3 other = ndColour(F, t.c2);
    albedo = (paint + (other - paint) * 0.3f) * 0.75f;
    emit = neon * (contour * 1.8f) + albedo * 0.08f;
  }
}

// The nearest of the two cells' things and the ribbons. what: 0 or 1 a
// cell's thing, 2 a ribbon.
static float ndScene(float3 p, NdThing t0, NdThing t1, NdFrame F, thread NdHit& h0, thread NdHit& h1, thread int& what, thread NdRibbon& rh) {
  rh = ndRibbonDistance(p, F.ribbonCount, F.wind);
  float best = rh.d;
  what = 2;
  h0 = ndThingDistance(t0, p, F);
  if (h0.d < best) { best = h0.d; what = 0; }
  h1 = ndThingDistance(t1, p, F);
  if (h1.d < best) { best = h1.d; what = 1; }
  return best;
}

static float3 ndHaze(NdThing th, NdHit h, NdFrame F) {
  if (th.kind == 0 || h.glow >= 1e8f) return float3(0.0f, 0.0f, 0.0f);
  const float g = 1.0f / (1.0f + h.glow * h.glow * 60.0f / (th.s * th.s));
  const float3 gc = th.kind == 4 ? float3(1.0f, 0.85f, 0.6f) : ndColour(F, th.c0);
  return gc * (g * (th.kind == 8 || th.kind == 11 ? 0.09f : 0.035f) * F.glowK);
}

static float3 ndShadeRay(float3 ro, float3 rd, int maxSteps, NdFrame F) {
  float t = 0.05f;
  float3 haze = float3(0.0f, 0.0f, 0.0f);
  int3 cell0 = int3(1 << 30, 0, 0), cell1 = int3(1 << 30, 0, 0);
  NdThing t0 = ndEmpty(), t1 = ndEmpty();
  int what = -1;
  NdRibbon rh;
  rh.d = 1e9f; rh.which = -1; rh.across = 0.0f;
  NdHit h0, h1;
  bool hit = false;
  const float3 inv = float3(rd.x != 0.0f ? 1.0f / rd.x : 1e30f, rd.y != 0.0f ? 1.0f / rd.y : 1e30f, rd.z != 0.0f ? 1.0f / rd.z : 1e30f);
  for (int i = 0; i < maxSteps && t < 48.0f; ++i) {
    const float3 p = ro + rd * t;
    float wall = 1e9f;
    for (int l = 0; l < 2; ++l) {
      const float kc = ND_CELL[l];
      const int3 c = int3(int(floor(p.x / kc)), int(floor(p.y / kc)), int(floor(p.z / kc)));
      if (l == 0) {
        if (any(c != cell0)) { cell0 = c; t0 = ndThingIn(c.x, c.y, c.z, 0, F); }
      } else {
        if (any(c != cell1)) { cell1 = c; t1 = ndThingIn(c.x, c.y, c.z, 1, F); }
      }
      const float wx = ((rd.x > 0.0f ? float(c.x + 1) * kc : float(c.x) * kc) - p.x) * inv.x;
      const float wy = ((rd.y > 0.0f ? float(c.y + 1) * kc : float(c.y) * kc) - p.y) * inv.y;
      const float wz = ((rd.z > 0.0f ? float(c.z + 1) * kc : float(c.z) * kc) - p.z) * inv.z;
      wall = min(wall, min(wx, min(wy, wz)));
    }
    const float d = ndScene(p, t0, t1, F, h0, h1, what, rh);
    haze += ndHaze(t0, h0, F);
    haze += ndHaze(t1, h1, F);
    if (d < 0.002f * t + 0.002f) { hit = true; break; }
    t += max(min(d, wall + 0.01f), 0.004f);
  }
  const float3 bg = float3(0.020f, 0.008f, 0.016f);
  float3 col = bg;
  if (hit) {
    const float3 p = ro + rd * t;
    const float e = 0.0015f + 0.0005f * t;
    NdHit g0, g1;
    int wh;
    NdRibbon r2;
    float grad[6];
    for (int j = 0; j < 6; ++j) {
      float3 o = float3(0.0f, 0.0f, 0.0f);
      o[j >> 1] = (j & 1) != 0 ? -e : e;
      grad[j] = ndScene(p + o, t0, t1, F, g0, g1, wh, r2);
    }
    const float3 n = normalize(float3(grad[0] - grad[1], grad[2] - grad[3], grad[4] - grad[5]));
    float3 albedo = float3(0.0f, 0.0f, 0.0f), emit = float3(0.0f, 0.0f, 0.0f);
    if (what < 2) {
      NdThing th = t1;
      if (what == 0) th = t0;
      const float3 q = ndLocal(th, p);
      const float3 nl = float3(dot(n, th.ax), dot(n, th.ay), dot(n, th.az));
      ndSurface(th, q, nl, F, albedo, emit);
    } else {
      albedo = ndStripes(rh.across * 0.5f + 0.5f, rh.which % ND_RIBBONS, 4, F);
      emit = albedo * 0.12f;
      if (F.pictureOn >= 3) {
        const float hw = ndRibbonHalfWidth(rh.which);
        const float aspect = ndTab(F, 82u) / ndTab(F, 83u);
        const float3 pc = ndPicture(F, ndFract(p.z / (2.0f * hw * aspect)), rh.across * 0.5f + 0.5f);
        albedo = pc * 0.5f;
        emit = pc * 0.9f;
      }
    }
    const float3 toEye = -rd;
    const float head = max(0.0f, dot(n, toEye));
    const float3 key = normalize(float3(0.4f, 0.8f, -0.3f));
    const float diff = max(0.0f, dot(n, key));
    const float3 hv = normalize(key + toEye);
    const float spec = pow(max(0.0f, dot(n, hv)), 40.0f);
    const float rim = pow(1.0f - head, 3.0f);
    const float3 lit = albedo * (float3(0.20f, 0.15f, 0.18f) + float3(1.0f, 0.82f, 0.62f) * (0.55f * head + 0.45f * diff)) +
                       float3(1.0f, 1.0f, 1.0f) * (spec * 0.35f) + ndColour(F, 6) * (rim * 0.25f);
    col = lit + emit;
    col = bg + (col - bg) * exp(-t * 0.075f);
  }
  return (col + haze) * F.brightK;
}

static float ndByte(float v) {
  v = v < 0.8f ? v : 0.8f + 0.2f * (1.0f - exp(-(v - 0.8f) * 5.0f));
  return floor(pow(clamp(v, 0.0f, 1.0f), 1.0f / 1.1f) * 255.0f + 0.5f);
}

kernel void neonMain(LARGS) {
  if (id.x >= p.width || id.y >= p.height) return;
  NdFrame F;
  F.density = tabAt(p, 15); F.sizeK = tabAt(p, 16); F.wind = tabAt(p, 17); F.glowK = tabAt(p, 18);
  F.hueTurn = tabAt(p, 19); F.brightK = tabAt(p, 20); F.ribbonCount = tabAt(p, 21); F.turn = tabAt(p, 22);
  F.flow = tabAt(p, 23); F.seed = p.frame;
  F.P = &p; F.acc = lumiaAccum; F.fl = lumiaA;
  F.pictureOn = int(round(tabAt(p, 84))); F.models = int(round(tabAt(p, 93)));
  F.picHx = tabAt(p, 86); F.picHy = tabAt(p, 87); F.logoHx = tabAt(p, 88); F.logoHy = tabAt(p, 89);
  const float3 eye = float3(tabAt(p, 0), tabAt(p, 1), tabAt(p, 2));
  const float3 right = float3(tabAt(p, 3), tabAt(p, 4), tabAt(p, 5));
  const float3 up = float3(tabAt(p, 6), tabAt(p, 7), tabAt(p, 8));
  const float3 fwd = float3(tabAt(p, 9), tabAt(p, 10), tabAt(p, 11));
  const float u = (float(id.x) + 0.5f) / float(p.width), v = (float(id.y) + 0.5f) / float(p.height);
  float3 rd;
  if (tabAt(p, 14) > 0.5f) {
    const float lon = (u - 0.5f) * 6.2831853f, lat = (0.5f - v) * 3.14159265f;
    const float cl = cos(lat);
    rd = normalize(right * (cl * sin(lon)) + up * sin(lat) + fwd * (cl * cos(lon)));
  } else {
    const float x = (u * 2.0f - 1.0f) * tabAt(p, 12);
    const float y = (1.0f - v * 2.0f) * tabAt(p, 12) / tabAt(p, 13);
    rd = normalize(fwd + right * x + up * y);
  }
  const float3 col = ndShadeRay(eye, rd, int(tabAt(p, 24)), F);
  put(dst, id, float4(ndByte(col.x), ndByte(col.y), ndByte(col.z), 255.0f));
}

// FLOW MOSH: identical two-texture half-resolution feedback and block
// motion search to gpu_effects.hlsl. Alpha in kept history is input luma.
static float4 fmInput(SRC src,constant Params& p,int2 k){
  int2 q=clamp(k,int2(0),int2(int(p.width)-1,int(p.height)-1))*2;
  int2 edge=int2(int(p.srcW)-1,int(p.srcH)-1);
  float4 a=src.read(uint2(min(q,edge))), b=src.read(uint2(min(q+int2(1,0),edge)));
  float4 c=src.read(uint2(min(q+int2(0,1),edge))), d=src.read(uint2(min(q+int2(1,1),edge)));
  float total=a.a+b.a+c.a+d.a;
  return float4((a.rgb*a.a+b.rgb*b.a+c.rgb*c.a+d.rgb*d.a)/max(total,0.000001f),total*0.25f);
}
static float fmLuma(float3 rgb){ return dot(rgb,float3(0.2126f,0.7152f,0.0722f)); }
static float fmInputLuma(SRC src,constant Params& p,int2 k){float4 c=fmInput(src,p,k);return fmLuma(c.rgb)*c.a;}
static float4 fmOld(SRC aux,constant Params& p,int2 q){
  return aux.read(uint2(clamp(q,int2(0),int2(int(p.width)-1,int(p.height)-1))));
}
static float3 fmOldAt(SRC aux,constant Params& p,float2 q){
  q=clamp(q,float2(0),float2(p.width-1,p.height-1));
  int2 a=int2(floor(q)); float2 f=fract(q);
  return mix(mix(fmOld(aux,p,a).rgb,fmOld(aux,p,a+int2(1,0)).rgb,f.x),
             mix(fmOld(aux,p,a+int2(0,1)).rgb,fmOld(aux,p,a+int2(1,1)).rgb,f.x),f.y);
}
static float fmCost(SRC aux,constant Params& p,int2 center,int2 mv,int d,float4 now){
  int2 q=center+mv;
  float4 before=float4(fmOld(aux,p,q+int2(-d,-d)).a,fmOld(aux,p,q+int2(d,-d)).a,
                       fmOld(aux,p,q+int2(-d,d)).a,fmOld(aux,p,q+int2(d,d)).a);
  return dot(fabs(before-now),float4(1))+0.002f*float(abs(mv.x)+abs(mv.y));
}
kernel void flowMoshInitMain(ARGS){
  if(id.x>=p.width || id.y>=p.height) return;
  float4 c=fmInput(src,p,int2(id)); dst.write(float4(c.rgb,fmLuma(c.rgb)*c.a),id);
}
kernel void flowMoshStepMain(ARGS,uint2 tid [[thread_position_in_threadgroup]],uint2 gid [[threadgroup_position_in_grid]]){
  threadgroup int2 motionVector;
  if(tid.x==0 && tid.y==0){
    int block=max(8,p.i0);
    int2 center=int2(gid*8)/block*block+block/2;
    center=clamp(center,int2(0),int2(int(p.width)-1,int(p.height)-1));
    int d=max(1,block/4);
    float4 probe=float4(fmInputLuma(src,p,center+int2(-d,-d)),fmInputLuma(src,p,center+int2(d,-d)),
                        fmInputLuma(src,p,center+int2(-d,d)),fmInputLuma(src,p,center+int2(d,d)));
    int2 best=int2(0); float bestCost=fmCost(aux,p,center,best,d,probe);
    int stride=max(1,p.i1);
    for(int dy=-1;dy<=1;++dy) for(int dx=-1;dx<=1;++dx){
      int2 candidate=int2(dx,dy)*stride;
      float cost=fmCost(aux,p,center,candidate,d,probe);
      if(cost<bestCost){ best=candidate; bestCost=cost; }
    }
    int2 coarse=best; int fine=max(1,stride/2);
    for(int fy=-1;fy<=1;++fy) for(int fx=-1;fx<=1;++fx){
      int2 candidate=clamp(coarse+int2(fx,fy)*fine,int2(-12),int2(12));
      float cost=fmCost(aux,p,center,candidate,d,probe);
      if(cost<bestCost){ best=candidate; bestCost=cost; }
    }
    motionVector=best;
  }
  threadgroup_barrier(mem_flags::mem_threadgroup);
  if(id.x>=p.width || id.y>=p.height) return;
  float4 sample=fmInput(src,p,int2(id));
  float3 now=sample.rgb;
  float luma=fmLuma(now)*sample.a;
  float2 mv=float2(motionVector);
  float moving=min(1.0f,length(mv)*0.25f);
  float phase=float(p.frame%240u)*0.02617994f;
  float tear=p.pD*moving;
  float2 curl=float2(sin(float(id.y)*0.072f+phase),cos(float(id.x)*0.054f-phase))*tear*2.5f;
  float2 pos=float2(id)+mv+curl;
  float2 chroma=float2(mv.y,-mv.x)*tear*0.65f+float2(tear*1.5f,0);
  float3 held=fmOldAt(aux,p,pos);
  held.r=fmOldAt(aux,p,pos+chroma).r;
  held.b=fmOldAt(aux,p,pos-chroma).b;
  float reform=clamp(1.0f-(0.60f+0.399f*p.pA)+p.pC,0.0f,1.0f);
  float3 result=mix(held*(1.0f-0.08f*p.f0),now,reform);
  if(p.f1>0.0f){
    float threshold=p.f1*0.65f;
    result*=smoothstep(threshold,threshold+0.11f,max(luma,fmLuma(result)));
  }
  dst.write(float4(clamp(result,float3(0),float3(1)),luma),id);
}
static float3 fmDisplay(SRC aux,constant Params& p,float2 q){
  q=clamp(q,float2(0),float2(p.auxW-1,p.auxH-1));
  int2 a=int2(floor(q)),edge=int2(int(p.auxW)-1,int(p.auxH)-1); float2 f=fract(q);
  float3 a00=aux.read(uint2(a)).rgb,a10=aux.read(uint2(min(a+int2(1,0),edge))).rgb;
  float3 a01=aux.read(uint2(min(a+int2(0,1),edge))).rgb,a11=aux.read(uint2(min(a+int2(1,1),edge))).rgb;
  return mix(mix(a00,a10,f.x),mix(a01,a11,f.x),f.y);
}
kernel void flowMoshShowMain(ARGS){
  if(id.x>=p.width || id.y>=p.height) return;
  float4 dry=src.read(id);
  if(p.f14<0.5f || p.amt<=0.0f){ dst.write(dry,id); return; }
  float3 wet=fmDisplay(aux,p,(float2(id)+0.5f)*0.5f-0.5f);
  dst.write(float4(mix(dry.rgb,wet,p.amt),dry.a),id);
}

// SPDX-License-Identifier: GPL-3.0-or-later
// Source parity only: compile Metal on Mac before integration.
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

kernel void flowMoshExperimentStepMain(ARGS,uint2 tid [[thread_position_in_threadgroup]],uint2 gid [[threadgroup_position_in_grid]]){
  threadgroup int2 motionVector;
  threadgroup float experimentResidual;
  threadgroup uint experimentParity;
  threadgroup float rackCutScore;
  if(tid.x==0 && tid.y==0){
    int block=max(8,p.i0);
    int2 center=int2(gid*8)/block*block+block/2;
    center=clamp(center,int2(0),int2(int(p.width)-1,int(p.height)-1));
    int d=max(1,block/4);
    float4 probe=float4(fmInputLuma(src,p,center+int2(-d,-d)),fmInputLuma(src,p,center+int2(d,-d)),
                        fmInputLuma(src,p,center+int2(-d,d)),fmInputLuma(src,p,center+int2(d,d)));
    int2 best=int2(0); float bestCost=fmCost(aux,p,center,best,d,probe);
    int stride=max(1,p.i1);
    for(int dy=-1;dy<=1;++dy) for(int dx=-1;dx<=1;++dx){
      int2 candidate=int2(dx,dy)*stride;
      float cost=fmCost(aux,p,center,candidate,d,probe);
      if(cost<bestCost){ best=candidate; bestCost=cost; }
    }
    int2 coarse=best; int fine=max(1,stride/2);
    for(int fy=-1;fy<=1;++fy) for(int fx=-1;fx<=1;++fx){
      int2 candidate=clamp(coarse+int2(fx,fy)*fine,int2(-12),int2(12));
      float cost=fmCost(aux,p,center,candidate,d,probe);
      if(cost<bestCost){ best=candidate; bestCost=cost; }
    }
    motionVector=best;
    rackCutScore=0.0f;
    if(p.i2==3 && tabAt(p,7)>0.5f) {
      for(int yy=0;yy<4;++yy) for(int xx=0;xx<4;++xx) {
        int2 q=int2(min(int(p.width)-1,(2*xx+1)*int(p.width)/8),
                    min(int(p.height)-1,(2*yy+1)*int(p.height)/8));
        rackCutScore+=fabs(fmInputLuma(src,p,q)-fmOld(aux,p,q).a)/16.0f;
      }
    }
    experimentResidual=clamp((bestCost-0.002f*float(abs(best.x)+abs(best.y)))*0.25f,0.0f,1.0f);
    uint2 tile=gid*8u/uint(block);
    experimentParity=(tile.x*1664525u ^ tile.y*1013904223u)&1u;
  }
  threadgroup_barrier(mem_flags::mem_threadgroup);
  if(id.x>=p.width || id.y>=p.height) return;
  float4 sample=fmInput(src,p,int2(id));
  float3 now=sample.rgb;
  float luma=fmLuma(now)*sample.a;
  float2 mv=float2(motionVector);
  float phase=float(p.frame%240u)*0.02617994f;
  if(p.i2==3) {
    int block=max(8,p.i0);
    int2 center=clamp(int2(gid*8)/block*block+block/2,int2(0),int2(int(p.width)-1,int(p.height)-1));
    float2 uv=float2(center)/float2(p.width,p.height);
    for(int bay=0;bay<3;++bay) {
      float2 v=rackVector(mv,uv,phase,int(tabAt(p,uint(bay))));
      mv=mix(mv,v,clamp(tabAt(p,uint(bay+3)),0.0f,1.0f)*clamp(p.f2,0.0f,1.0f));
    }
  }
  float moving=min(1.0f,length(mv)*0.25f);
  float tear=p.pD*moving;
  float2 curl=float2(sin(float(id.y)*0.072f+phase),cos(float(id.x)*0.054f-phase))*tear*2.5f;
  float strength=clamp(p.f2,0.0f,1.0f);
  float2 fracture=float2(0);
  if(p.i2==1 && strength>0.0f && moving>0.0f) {
    float edge=0.015f+0.10f*clamp(p.f3,0.0f,1.0f);
    float residualGate=smoothstep(edge,edge+0.10f,experimentResidual);
    float2 crossVector=float2(-mv.y,mv.x)/max(length(mv),1.0f);
    float signTile=experimentParity==0u ? -1.0f : 1.0f;
    fracture=crossVector*(signTile*4.0f*strength*residualGate*moving);
  }
  float2 pos=float2(id)+mv+curl+fracture;
  float2 chroma=float2(mv.y,-mv.x)*tear*0.65f+float2(tear*1.5f,0);
  if(p.i2==2 && strength>0.0f && moving>0.0f) {
    float2 direction=mix(mv,float2(mv.y,-mv.x),clamp(p.f3,0.0f,1.0f));
    chroma+=clamp(direction*(0.5f*strength),float2(-6),float2(6));
  }
  float3 held=fmOldAt(aux,p,pos);
  held.r=fmOldAt(aux,p,pos+chroma).r;
  held.b=fmOldAt(aux,p,pos-chroma).b;
  float reform=clamp(1.0f-(0.60f+0.399f*p.pA)+p.pC,0.0f,1.0f);
  if(p.i2==3) {
    bool cut=tabAt(p,7)>0.5f && rackCutScore>=tabAt(p,6);
    if(cut) reform=tabAt(p,7)<1.5f?0.0f:1.0f;
    else reform=rackRefresh(p.i3,reform,float(id.x),float(id.y),luma,moving,float(p.frame%65536u));
  }
  float3 result=mix(held*(1.0f-0.08f*p.f0),now,reform);
  if(p.f1>0.0f){
    float threshold=p.f1*0.65f;
    result*=smoothstep(threshold,threshold+0.11f,max(luma,fmLuma(result)));
  }
  dst.write(float4(clamp(result,float3(0),float3(1)),luma),id);
}
