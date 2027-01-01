// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// ============================================================================
// gpu_effects_deep.hpp -- the picture effects for an HDR clip (Direct3D 11).
//
// gpu_effects.hlsl and the experiments' own shaders work in 8 bits a channel,
// 0 to SDR white, and match the processor's versions step for step. An HDR10
// clip with an effect on was therefore made ordinary SDR first: its highlights
// went, its wide colours went, and its 1024 steps became 256, on an HDR output
// too ("Fix the squeeze", Big Tex, 2026-12-31).
//
// These are the same kernels on half floats. The picture is in DEEP BYTES: the
// SDR kernels' own scale, so 255 is SDR white (203 nits) and every number in
// an effect means what it means there, with highlights going on above it (10000
// nits is 1351) and a colour outside BT.709 going a little below 0. Nothing is
// rounded between passes. Where an SDR kernel cuts at white, these go on; where
// a formula has no meaning above white (a curve, a screen), it is carried on in
// the one way that leaves an SDR picture's result as it was.
//
// Deckboy --hdr-effects-check (tools/check_hdr_effects_cpu.py: the processor) runs both on the same
// SDR pictures and fails on a difference past rounding, then sends a 10-bit
// ramp and colours no SDR picture holds through every effect. AN EFFECT CHANGED
// IN gpu_effects.hlsl IS CHANGED HERE TOO, or that check fails.
// ============================================================================

#pragma once

namespace deckboy::gpu::deep {

inline constexpr char kCoreHlsl[] =
R"deep(// gpu_effects.hlsl's kernels for an HDR picture. See the note at the top of
// this header. src and aux hold the picture in "deep bytes" / 255.
Texture2D<float4> src : register(t0);
Texture2D<float4> aux : register(t1);
Texture2D<float4> table : register(t2);
RWTexture2D<float4> dst : register(u0);
cbuffer Params : register(b0) {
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


#define PEAK 1400.0   // 10000 nits, where SDR white (203) is 255
float tabAt(uint i) { return tab[i >> 2][i & 3]; }
#ifdef LOADS_ONLY   // outside a picture is nothing, which only Direct3D promises
float4 loadSrc(int x, int y) { uint w, h; src.GetDimensions(w, h); return uint(x) < w && uint(y) < h ? src.Load(int3(x, y, 0)) : float4(0, 0, 0, 0); }
float4 loadAux(int x, int y) { uint w, h; aux.GetDimensions(w, h); return uint(x) < w && uint(y) < h ? aux.Load(int3(x, y, 0)) : float4(0, 0, 0, 0); }
#else
float4 loadSrc(int x, int y) { return src.Load(int3(x, y, 0)); }
float4 loadAux(int x, int y) { return aux.Load(int3(x, y, 0)); }
#endif
float4 texel(int x, int y) { return loadSrc(x, y) * 255.0; }
float4 auxTexel(int x, int y) { return loadAux(x, y) * 255.0; }
void put(uint2 at, float4 bytes) { dst[at] = float4(clamp(bytes.rgb, -PEAK, PEAK), clamp(bytes.a, 0.0, 255.0)) / 255.0; }
// What the SDR kernels' clamp to 0..255 is here: nothing is cut at SDR white,
// and nothing goes below black except a colour outside BT.709 that already was.
float3 bound(float3 v, float3 was) { return clamp(v, min(was, 0.0), PEAK); }
float lumaOf(float3 c) { return max(0.0, (54.0 * c.r + 183.0 * c.g + 19.0 * c.b) / 256.0); }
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


// Kinds (gpu_effects.cpp, GpuKind); from 21 the tables' effects, worked out
// here at every value instead of at 256 (deepRamp).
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
#define K_INVERT 21
#define K_POSTERISE 22
#define K_SOLARISE 23
#define K_LEVELS 24
#define K_CURVES 25
#define K_STROBE 26
#define K_SCANLINES 27

// Proposed deep transition kernel: Portal, Shatter, Clouds, Ghastly.
// Matte is a separate path. Input uses deep encoded bytes, aux is float data.
float auxAt(int i) {
  const int t = i >> 2;
  const float4 v = loadAux(t % int(auxW), t / int(auxW));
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
void transDeepMain(uint3 id : SV_DispatchThreadID) {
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
        o = float4(clamp(s + (rim - s) * core + rim * light * 0.6, min(s, 0.0), max(s, 255.0)), 255.0);
      } else {
        const float alpha = light + space * (1.0 - light);
        if (alpha > 0.002) {
          const float under = space * (1.0 - light);
          const float inv = 1.0 / alpha;
          o = float4((rim * light + float3(12.0, 10.0, 58.0) * under) * inv,
                     clamp(alpha * 255.0, 0.0, 255.0));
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
        o = float4(clamp(s + (255.0 - s) * glint, min(s, 0.0), max(s, 255.0)), clamp((1.0 - gone) * 255.0, 0.0, 255.0));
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
      o = float4(clamp(s + (255.0 - s) * fringe, min(s, 0.0), max(s, 255.0)), clamp(keep * 255.0, 0.0, 255.0));
    }
  } else if (kind == 4) {
    // GHASTLY. aux: the wisp line per column. f0 the lift, f1 the drain,
)deep"
R"deep(    // f2 the thinning, f3 the wisp's soft edge.
    const float wisp = auxAt(x);
    const float keep = clamp((wisp - float(y)) / f3, 0.0, 1.0);
    const int sy = lroundf(float(y) + f0);
    if (keep > 0.0 && sy < H) {
      const float3 s = float3(texel(x, clamp(sy, 0, H - 1)).rgb);
      const float luma = 0.299 * s.r + 0.587 * s.g + 0.114 * s.b;
      const float3 cold = float3(luma * 0.82, luma * 0.90, min(max(255.0, luma), luma * 1.12 + 10.0));
      float3 c = s + (cold - s) * f1;
      const float bite = 4.0 * keep * (1.0 - keep) * 0.5;
      c += (float3(235.0, 240.0, 255.0) - c) * bite;
      o = float4(clamp(c, min(s, 0.0), max(s, 255.0)), clamp(keep * f2 * 255.0, 0.0, 255.0));
    }
  }
  put(id.xy, o);
}

// HDR matte: linear straight-alpha source, byte-encoded matte data.
// No RGB tone mapping, rounding or clipping. Composite this layer in linear
// light at the caller. The original mask geometry and key are retained.
[numthreads(8,8,1)]
void matteDeepMain(uint3 id : SV_DispatchThreadID) {
  if (id.x >= width || id.y >= height) return;
  const int x=int(id.x), y=int(id.y), W=int(width), H=int(height);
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
      if (inside) m=uint4(round(loadAux(mx,my)*255.0));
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
    float4 q=float4(0.0,0.0,0.0,(i3&16)!=0?1.0:0.0);
    if(ux>=0.0 && ux<1.0 && uy>=0.0 && uy<1.0) {
      if((i3&32)!=0) ux=1.0-ux;
      if((i3&64)!=0) uy=1.0-uy;
      const float sx=f0+ux*f2,sy=f1+uy*f3;
      const int sw=int(srcW),sh=int(srcH);
      if((i3&128)!=0) q=src.Load(int3(clamp(int(sx),0,sw-1),clamp(int(sy),0,sh-1),0));
      else {
        const float fx=clamp(sx-0.5,0.0,float(sw-1)),fy=clamp(sy-0.5,0.0,float(sh-1));
        const int x0=int(fx),y0=int(fy),x1=min(x0+1,sw-1),y1=min(y0+1,sh-1);
        const float4 a=lerp(src.Load(int3(x0,y0,0)),src.Load(int3(x1,y0,0)),fx-float(x0));
        const float4 b=lerp(src.Load(int3(x0,y1,0)),src.Load(int3(x1,y1,0)),fx-float(x0));
        q=lerp(a,b,fy-float(y0));
      }
    }

    if (i2==2) q.a=0.0;
    else if (i2!=0) {
      const int distance=int(k)-i0;
      if(i1==0) q.a=distance>=0?q.a:0.0;
      else {
        const int span=2*i1;
        const int kept=clamp(distance+i1,0,span);
        q.a*=float(kept)/float(span);
      }
    }
    dst[id.xy]=q;
}

// ---- in and out: linear light (BT.709 primaries, 1.0 = the 203-nit white, as
// an HDR output's compositor holds it) to deep bytes and back. i0 = 1: for an
// SDR output, core/hdr_to_sdr.hpp's roll-off first, once, and never again.
float3 encoded(float3 c) {
  const float3 a = abs(c);
  const float3 lo = a * 12.92, hi = 1.055 * pow(max(a, 1e-9), 1.0 / 2.4) - 0.055;
  return sign(c) * (a <= 0.0031308 ? lo : hi);
}
float3 decoded(float3 c) {
  const float3 a = abs(c);
  const float3 lo = a / 12.92, hi = pow((max(a, 0.04045) + 0.055) / 1.055, 2.4);
  return sign(c) * (a <= 0.04045 ? lo : hi);
}
[numthreads(8, 8, 1)]
void inMain(uint3 id : SV_DispatchThreadID) {
  if (id.x >= width || id.y >= height) return;
  float4 p = src.Load(int3(id.xy, 0));
  if (i0 != 0) {
    p.rgb = max(p.rgb, 0.0);
    const float top = max(p.r, max(p.g, p.b));
    if (top > 0.9) p.rgb *= (0.9 + 0.1 * (1.0 - exp(-(top - 0.9) / 0.1))) / top;
  }
  put(id.xy, float4(encoded(p.rgb), p.a) * 255.0);
}
// The cue's own colour controls and key (core/pixel_effects.hpp), before its
// effects, as there. f0 brightness, f1 contrast, f2 saturation, f3/f4 the hue
// turn, i0 whether it turns; i1 the key: its colour f5-f7, f8 inside it, f9 its
// edge. The key looks at the colour an SDR picture would have.
[numthreads(8, 8, 1)]
void gradeMain(uint3 id : SV_DispatchThreadID) {
  if (id.x >= width || id.y >= height) return;
  const float4 p = texel(int(id.x), int(id.y));
  float4 o = p;
  if (i1 != 0) o.a = p.a * saturate((distance(clamp(p.rgb, 0.0, 255.0), float3(f5, f6, f7)) - f8) / f9);
  float3 c = (p.rgb / 255.0 * f0 - 0.5) * f1 + 0.5;
  const float luma = dot(c, float3(0.2126, 0.7152, 0.0722));
  c = luma + (c - luma) * f2;
  if (i0 != 0) {
    const float y = dot(c, float3(0.299, 0.587, 0.114));
    const float ci = dot(c, float3(0.596, -0.274, -0.322)), cq = dot(c, float3(0.211, -0.523, 0.312));
    const float ti = ci * f3 - cq * f4, tq = ci * f4 + cq * f3;
    c = float3(y + 0.956 * ti + 0.621 * tq, y - 0.272 * ti - 0.647 * tq, y - 1.106 * ti + 1.703 * tq);
  }
  o.rgb = bound(c * 255.0, p.rgb);
  put(id.xy, o);
}
[numthreads(8, 8, 1)]
void outMain(uint3 id : SV_DispatchThreadID) {
  if (id.x >= width || id.y >= height) return;
  const float4 p = src.Load(int3(id.xy, 0));
  dst[id.xy] = float4(decoded(p.rgb), saturate(p.a));
}

[numthreads(8, 8, 1)]
void pointMain(uint3 id : SV_DispatchThreadID) {
  if (id.x >= width || id.y >= height) return;
  const int x = int(id.x), y = int(id.y);
  const float4 p = texel(x, y);
  float4 o = p;
  if (kind == K_SCANLINES) {
    if (((y / (i0 / 2)) & 1) != 0) o.rgb = p.rgb * f0;   // every other band of i0 / 2 rows
  } else if (kind == K_INVERT) {
    // f0 the pivot; each channel by its own share.
    const float3 share = amt * (1.0 - pB * float3(0.0, 0.5, 1.0));
    o.rgb = max(p.rgb * (1.0 - share) + (2.0 * f0 - p.rgb) * share, 0.0);
  } else if (kind == K_POSTERISE) {
    // f0-f2 each channel's step, f3 the curve. Bands go on above SDR white.
    const float3 step = float3(f0, f1, f2);
    const float3 v = pow(max(p.rgb, 0.0) / 255.0, f3) * 255.0;
    o.rgb = min(pow(floor(v / step + 0.5) * step / 255.0, 1.0 / f3) * 255.0, PEAK);
  } else if (kind == K_SOLARISE) {
    float3 folded;
    if (f1 <= 0.5) {
      folded = p.rgb > f0 ? 255.0 - p.rgb : p.rgb;
    } else {
      const float3 t = clamp((p.rgb - (f0 - f1)) / (2.0 * f1), 0.0, 1.0);
      const float3 eased = t * t * (3.0 - 2.0 * t);
      folded = p.rgb * (1.0 - eased) + (255.0 - p.rgb) * eased;
    }
    o.rgb = bound(p.rgb * (1.0 - amt) + folded * amt, p.rgb);
  } else if (kind == K_LEVELS) {
    // f0 black in, f1 the span, f2 gamma, f3 black out. Above white in, and
    // outside BT.709, straight on.
    const float3 at = max(p.rgb - f0, min(p.rgb, 0.0)) / f1;
    const float3 inside = pow(saturate(at), f2);
    const float3 shaped = at > 1.0 || at < 0.0 ? at : inside;
    o.rgb = bound(p.rgb * (1.0 - amt) + (f3 + shaped * (255.0 - f3)) * amt, p.rgb);
  } else if (kind == K_CURVES) {
    // f0 the S, i0 the channel (-1 all). Above white, and below black, straight on.
    const float3 at = p.rgb / 255.0;
    float3 v = at + f0 * (at * at * (3.0 - 2.0 * at) - at);
    v += pC * 0.25 * 6.75 * at * (1.0 - at) * (1.0 - at);
    v -= pD * 0.25 * 6.75 * at * at * (1.0 - at);
    v = at > 1.0 || at < 0.0 ? at : saturate(v);
    const float3 on = float3(i0 < 0 || i0 == 0, i0 < 0 || i0 == 1, i0 < 0 || i0 == 2);
    o.rgb = bound(lerp(p.rgb, p.rgb * (1.0 - amt) + v * 255.0 * amt, on), p.rgb);
  } else if (kind == K_STROBE) {
    if (i0 != 0) o.rgb = bound(p.rgb + (float3(f0, f1, f2) - p.rgb) * amt, p.rgb);
  } else if (kind == K_THRESHOLD) {
    const float luma = p.r * 0.299 + p.g * 0.587 + p.b * 0.114;
    const float3 v = p.rgb;
)deep"
R"deep(    const float3 lit = v * (1.0 - amt) + 255.0 * amt;
    const float3 dark = v * (1.0 - amt);
    if (f1 <= 0.5) {
      if (luma >= f0) o.rgb = lit; else o.rgb = dark;
    } else {
      const float t = clamp((luma - (f0 - f1)) / (2.0 * f1), 0.0, 1.0);
      const float eased = t * t * (3.0 - 2.0 * t);
      o.rgb = dark * (1.0 - eased) + lit * eased;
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
    o.rgb = bound((c0 + (c - c0) * amt) * 255.0, p.rgb);
  } else if (kind == K_COLOUR_REPLACE) {
    const float r = p.r, g = p.g, b = p.b;
    const float mx = max(r, max(g, b));
    const float mn = min(r, min(g, b));
    const float c = mx - mn;
    if (c >= 5.5) {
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
        o.r = r + (nr - r) * weight;
        o.g = g + (ng - g) * weight;
        o.b = b + (nb - b) * weight;
      }
    }
  } else if (kind == K_VIGNETTE) {
    const float dx = x - f0, dy = y - f1;
    const float r = sqrt(dx * dx + dy * dy) / f2 / f3;
    const float shaped = f4 == 2.0 ? r * r : pow(clamp(r, 0.0, 4.0), f4);
    const float gain = 1.0 - amt * clamp(shaped, 0.0, 1.0);
    o.rgb = p.rgb * gain;
  } else if (kind == K_GRAIN) {
    const uint cell = i1 == 1 ? uint(y) * width + uint(x) : uint(y / i1) * width + uint(x / i1);
    uint h = cell ^ uint(i0);
    h = xorshift(h);
    const float n = (float(h & 0xFFFF) / 32768.0 - 1.0) * f0;
    if (pB <= 0.0005) {
      o.rgb = bound(p.rgb + n, p.rgb);
    } else {
      [unroll] for (uint c = 0; c < 3; ++c) {
        const uint hc = xorshift(h ^ (c * 0x9E3779B9u));
        const float nc = (float(hc & 0xFFFF) / 32768.0 - 1.0) * f0;
        o[c] = clamp(p[c] + n * (1.0 - pB) + nc * pB, min(p[c], 0.0), PEAK);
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
    o = p + (texel(sx, sy) - p) * amt;
  } else if (kind == K_LUMA_KEY) {
    // f0 the dark cut, f1 the bright cut, f2 how soft.
    const float l = lumaOf(p.rgb) / 255.0;
    float k = 1.0;
    if (f0 > 0.0) k *= smoothstep01(f0, f0 + f2, l);
    if (pC > 0.0) k *= 1.0 - smoothstep01(f1 - f2, f1, l);
    o.a = p.a * (1.0 - amt * (1.0 - k));
  } else if (kind == K_EDGES) {
    const int w = int(width), hh = int(height);
    const int l = max(0, x - 1), r = min(w - 1, x + 1);
    const int u = max(0, y - 1), d = min(hh - 1, y + 1);
    #define LUMA(X, Y) lumaOf(texel(X, Y).rgb)
    const float gx = (LUMA(r, u) + 2 * LUMA(r, y) + LUMA(r, d)) - (LUMA(l, u) + 2 * LUMA(l, y) + LUMA(l, d));
    const float gy = (LUMA(l, d) + 2 * LUMA(x, d) + LUMA(r, d)) - (LUMA(l, u) + 2 * LUMA(x, u) + LUMA(r, u));
    #undef LUMA
    const float e = min(1.0, sqrt(gx * gx + gy * gy) * f0 / 255.0);
    const float brightest = max(max(p.r, p.g), max(p.b, 1.0));
    const float3 line0 = float3(f1, f2, f3);
    [unroll] for (uint k = 0; k < 3; ++k) {
      const float own = p[k] * 255.0 / brightest;
      const float ln = line0[k] + (own - line0[k]) * pC;
      const float behind = p[k] * pB;
      const float outv = behind + (ln - behind) * e;
      o[k] = p[k] + (outv - p[k]) * amt;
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
    const float4 s = texel(sx, sy);
    o.rgb = s.rgb;
    if (i0 == 2 && pB > 0.0005) {
      const float bx = x - f0, by = y - f1;
      const float br = clamp(sqrt(bx * bx + by * by) / max(1.0, f2), 0.0, 1.0);
      const float shift = boostGain(int(br * 1023.0));
      const float gain = 1.0 + shift * 0.6;
      o.r = s.r * gain * (1.0 - shift * 0.55);
      o.g = s.g * gain;
      o.b = s.b * gain * (1.0 + shift * 0.55);
    }
  } else if (kind == K_BREATH) {
    // BREATH (cue_effects.hpp, line for line): f0/f1 the swell's centre, f2
    // swell, f3 flow, f5 kx, f6 ky, f7 d1, f8 d2. Read bilinearly in 1/256
    // steps, as the CPU effect reads, alpha included.
)deep"
R"deep(    const float rA = sin(f6 * y - f8), rB = cos(f6 * 0.8 * y + f7);
    const float cA = sin(f5 * x + f7), cB = cos(f5 * 0.7 * x - f8);
    const float sxf = clamp(f0 + (x - f0) * (1.0 - f2) + f3 * rA * cB, 0.0, width - 1.001);
    const float syf = clamp(f1 + (y - f1) * (1.0 - f2) + f3 * cA * rB, 0.0, height - 1.001);
    const int x0 = int(sxf), y0 = int(syf);
    const float fx = sxf - x0, fy = syf - y0;
    o = lerp(lerp(texel(x0, y0), texel(x0 + 1, y0), fx), lerp(texel(x0, y0 + 1), texel(x0 + 1, y0 + 1), fx), fy);
  } else if (kind == K_MOSAIC) {
    // i0 tile; aux holds each tile's average. f0 half, f1 corner, i1 rounded.
    const int ty = y / i0, tx = x / i0;
    const float4 a = auxTexel(tx, ty);
    float c = 1.0;
    if (i1 != 0) {
      const float u = x - tx * i0, v = y - ty * i0;
      const float qx = abs(u + 0.5 - i0 * 0.5) - (f0 - f1);
      const float qy = abs(v + 0.5 - i0 * 0.5) - (f0 - f1);
      const float outside = sqrt(max(qx, 0.0) * max(qx, 0.0) + max(qy, 0.0) * max(qy, 0.0));
      const float sd = outside + min(max(qx, qy), 0.0) - f1;
      c = clamp(0.5 - sd, 0.0, 1.0);
    }
    o.rgb = p.rgb + (a.rgb * c - p.rgb) * amt;
    o.a = p.a + (a.a - p.a) * amt;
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
      o.rgb = pv + (rgb - pv) * amt;
    } else if (i0 == 1) {
      // The screen, which on SDR is the same sum: it adds nothing to what is
      // already at white, and takes nothing from what is above it.
      const float3 light = min(rgb * f0, max(255.0, rgb));
      o.rgb = bound(pv + max(light, 0.0) * max(0.0, 1.0 - pv / 255.0), pv);
    } else {
      const float3 diff = pv - rgb;
      const float3 over = abs(diff) - f1;
      const float3 lift = float3(over > 0.0) * sign(diff) * over * f0;
      o.rgb = bound(pv + lift, pv);
    }
  }
  put(id.xy, o);
}

// ---- a box-averaged copy 1/i0 the size (detail::downsampleRgba) -------------
// i1 = 1: then each pixel kept by its brightness through tab[0..255] (glow's knee).
[numthreads(8, 8, 1)]
void downMain(uint3 id : SV_DispatchThreadID) {
  if (id.x >= width || id.y >= height) return;
  const int x0 = int(id.x) * i0, y0 = int(id.y) * i0;
  const int x1 = min(int(srcW), x0 + i0), y1 = min(int(srcH), y0 + i0);
  float4 sum = float4(0.0, 0.0, 0.0, 0.0);
  for (int y = y0; y < y1; ++y) {
    for (int x = x0; x < x1; ++x) sum += texel(x, y);
  }
  float4 o = sum / float((y1 - y0) * (x1 - x0));
  if (i1 == 1) {
    const float luma = min(255.0, lumaOf(o.rgb));
    const uint at = min(254u, uint(luma));
    o.rgb *= lerp(tabAt(at), tabAt(at + 1u), luma - float(at));
  }
  put(id.xy, o);
}

// ---- one box pass along one axis (detail::boxBlurRgb): i0 radius, i1 axis --
[numthreads(8, 8, 1)]
void boxMain(uint3 id : SV_DispatchThreadID) {
  if (id.x >= width || id.y >= height) return;
  const int x = int(id.x), y = int(id.y);
  float3 sum = float3(0.0, 0.0, 0.0);
  for (int k = -i0; k <= i0; ++k) {
    const int sx = i1 == 0 ? clamp(x + k, 0, int(width) - 1) : x;
    const int sy = i1 == 0 ? y : clamp(y + k, 0, int(height) - 1);
    sum += texel(sx, sy).rgb;
  }
  float4 o = float4(texel(x, y));
  o.rgb = sum / float(2 * i0 + 1);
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
  o.rgb = acc / i0;
  put(id.xy, o);
}

// ---- mosaic: each tile's average (i0 tile) --------------------------------
[numthreads(8, 8, 1)]
void tileMain(uint3 id : SV_DispatchThreadID) {
  if (id.x >= width || id.y >= height) return;
  const int x0 = int(id.x) * i0, y0 = int(id.y) * i0;
  const int x1 = min(int(srcW), x0 + i0), y1 = min(int(srcH), y0 + i0);
  float4 sum = float4(0.0, 0.0, 0.0, 0.0);
  for (int y = y0; y < y1; ++y) {
    for (int x = x0; x < x1; ++x) sum += texel(x, y);
  }
  put(id.xy, sum / float((y1 - y0) * (x1 - x0)));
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
    sCol[x] = uint(clamp(lumaOf(texel(x, y).rgb), 0.0, 255.0));   // the depth: SDR white is the nearest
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
        // Both sides are read whatever the first test says: never outside the line.
        visible = (x - t < 0 || float(sCol[max(0, x - t)]) < zt) && (x + t >= W || float(sCol[min(W - 1, x + t)]) < zt);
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
)deep"
R"deep(      sCol[x] = uint(c.r) | (uint(c.g) << 8) | (uint(c.b) << 16);
    }
  }
  GroupMemoryBarrierWithGroupSync();
  for (int x = lane; x < W; x += STEREO_THREADS) {
    const uint c = sCol[x];
    const float3 o = float3(float(c & 255u), float((c >> 8) & 255u), float((c >> 16) & 255u));
    const float4 px = texel(x, y);
    put(uint2(x, y), float4(amt >= 0.9995 ? o : lerp(px.rgb, o, amt), px.a));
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
  const float4 q = texel(x, y);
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
  const float4 o = texel(x, y);
  put(id.xy, float4(lerp(o.rgb, bound(rgb * 255.0, o.rgb), amt), o.a));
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
  const float4 q = texel(clamp(x - sh, 0, int(width) - 1), y);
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
  const float4 o = texel(x, y);
  put(id.xy, float4(lerp(o.rgb, bound(rgb * 255.0, o.rgb), amt), o.a));
}

// ---- MELT (gpu_effects.hlsl). Its kept picture is in half floats here.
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
  return loadAux(at.x, at.y).rgb * 255.0;
}
float3 meltKeptAt(float a, float b) {
  a = clamp(a, 0.0, float(i2) - 1.001);
  b = clamp(b, 0.0, float(i3) - 1.001);
  const int ia = int(a), ib = int(b);
  const float fa = a - float(ia), fb = b - float(ib);
  return (meltKeptLoad(ia, ib) * (1.0 - fb) + meltKeptLoad(ia, ib + 1) * fb) * (1.0 - fa) +
         (meltKeptLoad(ia + 1, ib) * (1.0 - fb) + meltKeptLoad(ia + 1, ib + 1) * fb) * fa;
}
[numthreads(8, 8, 1)]
)deep"
R"deep(void meltInitMain(uint3 id : SV_DispatchThreadID) {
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
  put(id.xy, float4(next, 255.0));   // half floats keep a slow fade moving without the dither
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
    const float4 lo = texel(x, y);
    put(id.xy, float4(lerp(lo.rgb, bound(col, lo.rgb), amt), lo.a));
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
  const float4 o = texel(x, y);
  // The shine takes the picture's colour up to white, and no further: a
  // highlight does not multiply it.
  const float3 lit = kv * shade + spec * (0.55 + min(kv, 255.0) / 255.0 * 0.45);
  put(id.xy, float4(lerp(o.rgb, bound(lit, o.rgb), amt), o.a));
}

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
  put(id.xy, float4(v, 255.0));
}
// The picture through the water: f0 the bend, f1 the pool's share, i0 the
// colour (0 its own, 1 chrome, 2 gold), i1 whether the pool is used.
[numthreads(8, 8, 1)]
void mripShowMain(uint3 id : SV_DispatchThreadID) {
  if (id.x >= width || id.y >= height) return;
  const int x = int(id.x), y = int(id.y);
  const float W = float(width), H = float(height);
)deep"
R"deep(  const float gyf = clamp((y + 0.5) * i3 / H - 0.5, 0.0, i3 - 1.001);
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
    // Chrome and gold end at white: what is brighter is the same metal, brighter.
    const float all = max(0.0, (0.3 * c.r + 0.55 * c.g + 0.15 * c.b) / 255.0);
    const float lum = min(1.0, all), over = max(1.0, all);
    if (i0 == 1) {
      const float v = lum * lum * (3.0 - 2.0 * lum) * 255.0;
      c = float3(v * 0.82, v * 0.88, v);
    } else {
      const float a = clamp(lum / 0.6, 0.0, 1.0), b = clamp((lum - 0.6) / 0.4, 0.0, 1.0);
      c = float3((0.12 + (0.95 - 0.12) * a + (1.0 - 0.95) * b) * 255.0,
                 (0.04 + (0.62 - 0.04) * a + (0.93 - 0.62) * b) * 255.0,
                 (0.0 + 0.08 * a + (0.6 - 0.08) * b) * 255.0);
    }
    c *= over;
  }
  put(id.xy, float4(bound(c * g.b + g.a, c), pic.a));
}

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
float flowMoshLuma(float3 rgb) { return max(0.0,dot(rgb,float3(0.2126,0.7152,0.0722))); }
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
  dst[id.xy]=float4(clamp(result,-PEAK/255.0,PEAK/255.0),luma);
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

// Original private opt-in extension; append after existing Flow Mosh helpers.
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
groupshared float fmExperimentResidual;
groupshared uint fmExperimentParity;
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
  dst[id.xy]=float4(clamp(result,-PEAK/255.0,PEAK/255.0),luma);
}

)deep";

// Kuwahara and Droste (rsmps_experimental.hlsl; MIT, see core/rsmps_LICENSE.txt).
inline constexpr char kRsmpsHlsl[] =
R"deep(Texture2D<float4> src : register(t0);
SamplerState srcSampler : register(s0);
Texture2D<float4> aux : register(t1);
SamplerState auxSampler : register(s1);
RWTexture2D<float4> dst : register(u0);
cbuffer Params : register(b0) {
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
#ifdef LOADS_ONLY   // no samplers (SDL's GPU renderer): every one of these is a texel's own middle
float4 sampleSrc(int2 p){uint w,h;src.GetDimensions(w,h);return src.Load(int3(clamp(p,int2(0,0),int2(w,h)-1),0));}
float4 sampleAux(int2 p){uint w,h;aux.GetDimensions(w,h);return aux.Load(int3(clamp(p,int2(0,0),int2(w,h)-1),0));}
#else
float4 sampleSrc(int2 p){uint w,h;src.GetDimensions(w,h);return src.SampleLevel(srcSampler,(float2(p)+.5)/float2(w,h),0.);}
float4 sampleAux(int2 p){uint w,h;aux.GetDimensions(w,h);return aux.SampleLevel(auxSampler,(float2(p)+.5)/float2(w,h),0.);}
#endif
#define PEAK 1400.0
float4 bytesAt(int2 p){float4 c=sampleSrc(p);return float4(clamp(c.rgb*255.0,-PEAK,PEAK),saturate(c.a));}
// The SDR kernel's summed-area table, in floats: the sums of a 36x36 tile of
// deep bytes fit a float32's 24 bits to well under a level, and the squares are
// taken about the tile's own middle, so their sums stay small too.
groupshared float4 sat[1296];
float4 getSat(int x,int y,int pitch){if(x<0||y<0)return float4(0,0,0,0);return sat[y*pitch+x];}
float4 rectSum(int2 lo,int2 hi,int pitch){
 return (getSat(hi.x,hi.y,pitch)-getSat(lo.x-1,hi.y,pitch))-
 (getSat(hi.x,lo.y-1,pitch)-getSat(lo.x-1,lo.y-1,pitch));
}
void rectBounds(int2 c,int r,int q,out int2 lo,out int2 hi){
 int2 shift=int2((q&1)!=0?r:-r,(q&2)!=0?r:-r);
 lo=min(c,c+shift);hi=max(c,c+shift);
}
[numthreads(8,8,1)]
void rsmpsKuwaharaMain(uint3 gid:SV_GroupID,uint lane:SV_GroupIndex){
 const int r=clamp(i0,0,16),tile=r<=12?8:4,pitch=tile+2*r,total=pitch*pitch;
 const int2 origin=int2(gid.xy)*tile;
 const int2 off=int2(int(lane)%tile,int(lane)/tile),xy=origin+off,c=off+r;
 const bool active=lane<uint(tile*tile)&&xy.x<int(width)&&xy.y<int(height);
 // All lanes participate in both barriers, including clipped edge groups.
 for(uint j=lane;j<uint(total);j+=64){
  int2 ij=int2(int(j)%pitch,int(j)/pitch);
  float4 p=bytesAt(clamp(origin+ij-r,int2(0,0),int2(width-1,height-1)));
  sat[j]=float4(p.rgb*p.a,p.a);
 }
 GroupMemoryBarrierWithGroupSync();
 if(lane<uint(pitch)){
  float4 run=0;int y=int(lane);
  for(int x=0;x<pitch;x++){run+=sat[y*pitch+x];sat[y*pitch+x]=run;}
 }
 GroupMemoryBarrierWithGroupSync();
 if(lane<uint(pitch)){
  float4 run=0;int x=int(lane);
  for(int y=0;y<pitch;y++){run+=sat[y*pitch+x];sat[y*pitch+x]=run;}
 }
 GroupMemoryBarrierWithGroupSync();
 float4 sums[4];
 [unroll] for(int q=0;q<4;q++){
  sums[q]=0;
  if(active){int2 lo,hi;rectBounds(c,r,q,lo,hi);sums[q]=rectSum(lo,hi,pitch);}
 }
 GroupMemoryBarrierWithGroupSync();
 const float3 lumaWeight=float3(54.,183.,19.)/256.;
 const float middle=dot(bytesAt(clamp(origin+tile/2,int2(0,0),int2(width-1,height-1))).rgb,lumaWeight);
 for(uint j=lane;j<uint(total);j+=64){
  int2 ij=int2(int(j)%pitch,int(j)/pitch);
  float4 p=bytesAt(clamp(origin+ij-r,int2(0,0),int2(width-1,height-1)));
  float l=dot(p.rgb,lumaWeight)-middle;
  sat[j]=float4(p.a*l,p.a*l*l,0,0);
 }
 GroupMemoryBarrierWithGroupSync();
 if(lane<uint(pitch)){
  float4 run=0;int y=int(lane);
  for(int x=0;x<pitch;x++){run+=sat[y*pitch+x];sat[y*pitch+x]=run;}
 }
 GroupMemoryBarrierWithGroupSync();
 if(lane<uint(pitch)){
  float4 run=0;int x=int(lane);
  for(int y=0;y<pitch;y++){run+=sat[y*pitch+x];sat[y*pitch+x]=run;}
 }
 GroupMemoryBarrierWithGroupSync();
 if(!active)return;
 float4 center=bytesAt(xy);
 if(r==0||amt<=0||center.a<=0){dst[xy]=float4(center.rgb/255.,center.a);return;}
 float vars[4];float best=1e30;
 [unroll] for(int q=0;q<4;q++){
  int2 lo,hi;rectBounds(c,r,q,lo,hi);float4 m=rectSum(lo,hi,pitch);
  float a=sums[q].a,mean=m.x/max(a,1e-3);
  float l2=m.y/max(a,1e-3);
  vars[q]=a>1e-3?max(0.,l2-mean*mean):1e30;best=min(best,vars[q]);
 }
 float totalWt=0;float3 rgb=0;
 [unroll] for(int q=0;q<4;q++)if(sums[q].a>1e-3&&vars[q]<=best+1.){
  float wt=max(0.,1.-(vars[q]-best));totalWt+=wt;
  rgb+=wt*sums[q].rgb/sums[q].a;
 }
 float3 col=totalWt>0?center.rgb+amt*(rgb/totalWt-center.rgb):center.rgb;
 dst[xy]=float4(col/255.,center.a);
}
// Reduce alpha on GPU only. The first pass is 16x16 input texels per output;
// repeat until 1x1, so Droste need not read back to detect opaque input.
// Width/height output; srcW/srcH current input dimensions.
[numthreads(8,8,1)]
void rsmpsAlphaReduceMain(uint3 id:SV_DispatchThreadID){
 if(id.x>=width||id.y>=height)return;
 uint2 base=id.xy*16;float a=1.;
 [loop] for(uint y=0;y<16;y++)[loop] for(uint x=0;x<16;x++){
  uint2 p=base+uint2(x,y);
  if(p.x<srcW&&p.y<srcH)a=min(a,sampleSrc(int2(p)).a);
 }
 dst[id.xy]=a.xxxx;
}
float4 pm(float4 x){return float4(x.rgb*x.a,x.a);}
float4 straight8(float4 x){   // kept its name: straight alpha again, not rounded here
 float a=saturate(x.a);if(a<.5/255.)return 0;
 return float4(clamp(x.rgb/a,-PEAK/255.,PEAK/255.),a);
}
float4 samplePM(float2 xy){
 float2 p=clamp(xy-.5,0.,float2(srcW-1,srcH-1));int2 a=int2(p),b=min(a+1,int2(srcW-1,srcH-1));
 float2 d=p-float2(a);
 return lerp(lerp(pm(sampleSrc(a)),pm(sampleSrc(int2(b.x,a.y))),d.x),
             lerp(pm(sampleSrc(int2(a.x,b.y))),pm(sampleSrc(b)),d.x),d.y);
}
// A pass handles consecutive layers using one picture (current or one age).
// i1=count, i2=start index in tab; i3=0 init,1 previous accumulator in aux.
// i0=0 transparent base,1 known opaque,2 opacity from aux 1x1 reduction.
// tab[k]=(scale, cos/s, sin/s, weight), f0/f1 fixed point.
// Chronological groups render outer-to-inner and preserve alpha-aware bilinear source sampling.
[numthreads(8,8,1)]
void rsmpsDrosteMain(uint3 id:SV_DispatchThreadID){
 if(id.x>=width||id.y>=height)return;
 float4 acc=0;
 if(i3!=0)acc=sampleAux(int2(id.xy));
 else if(i0==1||(i0==2&&sampleAux(int2(0,0)).a>=1.0))acc=sampleSrc(int2(id.xy));
 float2 delta=float2(id.xy)+.5-float2(f0,f1);
 [loop] for(int k=0;k<i1&&k<12;k++){
  float4 p=tab[i2+k];
  float2 uv=float2(f0,f1)+float2(p.y*delta.x+p.z*delta.y,-p.z*delta.x+p.y*delta.y);
  float cov=saturate(.5+p.x*min(uv.x,float(srcW)-uv.x))*saturate(.5+p.x*min(uv.y,float(srcH)-uv.y))*p.w;
  if(cov<=0.)continue;
  float4 lay=samplePM(uv)*cov;
  acc=straight8(lay+pm(acc)*(1.-lay.a));
 }
 dst[id.xy]=acc;
}
[numthreads(8,8,1)]
void rsmpsDrosteMixMain(uint3 id:SV_DispatchThreadID){
 if(id.x>=width||id.y>=height)return;
 float4 x=sampleSrc(int2(id.xy)),y=sampleAux(int2(id.xy));
 dst[id.xy]=amt<=0.?x:amt>=1.?y:straight8(lerp(pm(x),pm(y),amt));
}

)deep";

// The physical tape (tape_physical_gpu.hlsl).
inline constexpr char kTapePhysicalHlsl[] =
R"deep(Texture2D<float4> src : register(t0);
SamplerState srcSampler : register(s0);
Texture2D<float4> aux : register(t1);
SamplerState auxSampler : register(s1);
RWTexture2D<float4> dst : register(u0);
cbuffer Params : register(b0) {
 uint kind; uint width; uint height; uint frame;
 uint srcW; uint srcH; uint auxW; uint auxH;
 int i0; int i1; int i2; int i3;
 float amt; float pA; float pB; float pC;
 float pD; float f0; float f1; float f2;
 float f3; float f4; float f5; float f6;
 float f7; float f8; float f9; float f10;
 float f11; float f12; float f13; float f14;
 uint4 lut[48]; float4 tab[64];
};
#define PEAK 1400.0
#ifdef LOADS_ONLY
float4 bytesSrc(int2 p){p=clamp(p,int2(0,0),int2(srcW-1,srcH-1));return src.Load(int3(p,0))*255.;}
float4 bytesAux(int2 p){p=clamp(p,int2(0,0),int2(auxW-1,auxH-1));return aux.Load(int3(p,0))*255.;}
#else
float4 bytesSrc(int2 p){p=clamp(p,int2(0,0),int2(srcW-1,srcH-1));return src.SampleLevel(srcSampler,(float2(p)+.5)/float2(srcW,srcH),0)*255.;}
float4 bytesAux(int2 p){p=clamp(p,int2(0,0),int2(auxW-1,auxH-1));return aux.SampleLevel(auxSampler,(float2(p)+.5)/float2(auxW,auxH),0)*255.;}
#endif
uint hashTape(uint n){n^=n>>16;n*=0x7feb352du;n^=n>>15;n*=0x846ca68bu;n^=n>>16;return n;}
float tapeNoise(uint n){return float(hashTape(n)>>8)*(1./16777216.);}
float ramp(float x){x=saturate(x);return x*x*(3.-2.*x);}
float3 encodeSignal(float3 c){float y=dot(c,float3(.299,.587,.114));return float3(y,(c.b-y)*.564,(c.r-y)*.713);}
float3 decodeSignal(float3 s){return float3(s.x+1.403*s.z,s.x-.344*s.y-.714*s.z,s.x+1.773*s.y);}
float3 signalAt(float x,int y){
 x=clamp(x,0.,float(srcW-1));int a=int(x),b=min(a+1,int(srcW)-1);
 float3 p0=float3(bytesSrc(int2(a,y)).rgb)/255.,p1=float3(bytesSrc(int2(b,y)).rgb)/255.;
 return encodeSignal(lerp(p0,p1,x-a));
}
[numthreads(8,8,1)]
void tapePhysicalDownMain(uint3 id:SV_DispatchThreadID){
 if(id.x>=width||id.y>=height)return;
 float3 sum=0;
 [unroll] for(uint j=0;j<2;j++) [unroll] for(uint k=0;k<2;k++){
  uint x=(4u*id.x+2u*k+1u)*srcW/(4u*width);
  uint y=(4u*id.y+2u*j+1u)*srcH/(4u*height);
  sum+=bytesSrc(int2(x,y)).rgb;
 }
 dst[id.xy]=float4(sum/4./255.,1.);
}
[numthreads(8,8,1)]
void tapePhysicalModelMain(uint3 id:SV_DispatchThreadID){
 if(id.x>=width||id.y>=uint(i1))return;
 uint y=id.y+uint(i0);if(y>=height)return;
 float4 a=tab[id.y*3u],b=tab[id.y*3u+1u],c=tab[id.y*3u+2u];
 const uint scanline=uint(c.x);
 float scale=float(width)/640.,sx=float(id.x)-a.x*scale;
 float3 raw=signalAt(sx,int(y));
 const float w5[5]={1./16.,4./16.,6./16.,4./16.,1./16.};
 float lowY=0.;
 [unroll] for(int k=-2;k<=2;k++)lowY+=signalAt(sx+float(k)*f1*scale,int(y)).x*w5[k+2];
 float yy=lowY+(raw.x-lowY)*f0;
 const float w7[7]={1./16.,2./16.,3./16.,4./16.,3./16.,2./16.,1./16.};
 float2 uv=0.;float cx=sx-f4*scale;
 [unroll] for(int k=-3;k<=3;k++)uv+=signalAt(cx+float(k)*f2*scale,int(y)).yz*w7[k+3];
 float cg=f3*(1.-.53*a.w);
 float2 rotated=float2(uv.x*a.y-uv.y*a.z,uv.x*a.z+uv.y*a.y)*cg;
 float3 prev=signalAt(sx,int(y)-i2);
 uv=lerp(rotated,prev.yz,.28*a.w);
 float normx=(float(id.x)+.5)/float(width);uint cell=min(639u,uint(normx*640.));
 uint ns=frame*0x9e3779b9u+scanline*0x85ebca6bu;
 float coarse=tapeNoise(ns+(cell/12u)*7877u)-.5,fine=tapeNoise(ns+cell*104729u)-.5;
 yy+=b.x*(1.2*coarse+.8*fine);
 float cn=b.x*(tapeNoise(ns+cell*733u+99u)-.5)*.42;
 uv+=float2(cn,-.5*cn);
 if(b.w>0.&&normx>=b.y&&normx<b.z){
  float edge=ramp((normx-b.y)*320.)*ramp((b.z-normx)*320.);
  yy=lerp(yy,prev.x,b.w*edge);uv=lerp(uv,prev.yz,b.w*edge);
  float burst=max(0.,1.-(normx-b.y)*320.);yy=lerp(yy,.92,burst*b.w*.7);
 }
 dst[uint2(id.x,y)]=float4(clamp(decodeSignal(float3(yy,uv)),min(decodeSignal(raw),0.),PEAK/255.),1.);
}
// Exact bounded pixel-centre fixed-point coordinates; no division by zero
// because host admits only positive source/dest dimensions.
int3 axisMap(uint x,uint s,uint d){
 int den=int(2u*d);int n=clamp(int((2u*x+1u)*s)-int(d),0,int(s-1u)*den);
 int a=n/den;int f=((n-a*den)*256+den/2)/den;return int3(a,min(a+1,int(s)-1),f);
}
[numthreads(8,8,1)]
void tapePhysicalMixMain(uint3 id:SV_DispatchThreadID){
 if(id.x>=width||id.y>=height)return;
 float4 o=bytesSrc(int2(id.xy));
 if(o.a<.5||i0==0){dst[id.xy]=o/255.;return;}
 int3 ax=axisMap(id.x,auxW,width),ay=axisMap(id.y,auxH,height);
 float2 f=float2(ax.z,ay.z)/256.;
 float3 v=lerp(lerp(bytesAux(int2(ax.x,ay.x)).rgb,bytesAux(int2(ax.y,ay.x)).rgb,f.x),
               lerp(bytesAux(int2(ax.x,ay.y)).rgb,bytesAux(int2(ax.y,ay.y)).rgb,f.x),f.y);
 dst[id.xy]=float4(lerp(o.rgb,v,float(i0)/256.),o.a)/255.;
}

)deep";

// The pickup tube (pickup_gpu.hlsl): its charge was in half floats already.
inline constexpr char kPickupHlsl[] =
R"deep(Texture2D<float4> source : register(t0);
SamplerState sourceSampler : register(s0);
Texture2D<float4> auxiliary : register(t1);
SamplerState auxiliarySampler : register(s1);
RWTexture2D<float4> result : register(u0);
cbuffer Params : register(b0) {uint width,height,gridW,gridH;uint seed,padding0,padding1,padding2;float amount,lag,exposure,bloom;float temperature,dt,padding3,padding4;};
#ifdef LOADS_ONLY
float4 sourceAt(uint2 xy){return source.Load(int3(xy,0));}
float4 correctionAt(float2 uv){uint w,h;auxiliary.GetDimensions(w,h);float2 at=uv*float2(w,h)-.5;int2 a=int2(floor(at));float2 f=at-float2(a);int2 top=int2(w,h)-1;
 float4 p=auxiliary.Load(int3(clamp(a,int2(0,0),top),0)),q=auxiliary.Load(int3(clamp(a+int2(1,0),int2(0,0),top),0));
 float4 r=auxiliary.Load(int3(clamp(a+int2(0,1),int2(0,0),top),0)),s=auxiliary.Load(int3(clamp(a+int2(1,1),int2(0,0),top),0));return lerp(lerp(p,q,f.x),lerp(r,s,f.x),f.y);}
#else
float4 sourceAt(uint2 xy){return source.SampleLevel(sourceSampler,(float2(xy)+.5)/float2(width,height),0);}
float4 correctionAt(float2 uv){return auxiliary.SampleLevel(auxiliarySampler,uv,0);}
#endif
float3 chargeAt(uint2 xy){float4 p=sourceAt(xy);float3 e=max(p.rgb,0.)*p.a;return saturate(e*e*(.55+1.45*exposure));}
float3 targetAt(uint2 q){uint2 dims=uint2(width,height),grid=uint2(gridW,gridH);uint2 lo=((q*4+1)*dims)/(grid*4),hi=((q*4+3)*dims)/(grid*4);float3 a=chargeAt(lo),b=chargeAt(uint2(hi.x,lo.y)),c=chargeAt(uint2(lo.x,hi.y)),d=chargeAt(hi);return .18*(a+b+c+d)+.28*max(max(a,b),max(c,d));}
float3 historyAt(int2 xy){int2 c=clamp(xy,int2(0,0),int2(gridW,gridH)-1);return correctionAt((float2(c)+.5)/float2(gridW,gridH)).rgb;}
#ifndef PICKUP_COMPOSITE
[numthreads(8,8,1)] void pickupUpdateMain(uint3 id:SV_DispatchThreadID){if(id.x>=gridW||id.y>=gridH)return;float3 target=targetAt(id.xy);if(seed!=0){result[id.xy]=float4(target,1);return;}float3 old=historyAt(int2(id.xy));float base=.025+1.10*lag*lag;float3 mult=clamp(1.+1.35*(temperature-.5)*float3(1,-.1,-1),.32,1.68);float3 fall=max(.012,base*(.24+1.22*old)*mult),rise=max(.009,base*.17*mult);float3 tau=float3(target.r>=old.r?rise.r:fall.r,target.g>=old.g?rise.g:fall.g,target.b>=old.b?rise.b:fall.b);float3 q=saturate(target+(old-target)*exp(-dt/tau));result[id.xy]=float4(q,1);}
[numthreads(8,8,1)] void pickupCorrectionMain(uint3 id:SV_DispatchThreadID){if(id.x>=gridW||id.y>=gridH)return;int2 p=int2(id.xy);float3 q=historyAt(p),target=targetAt(id.xy);float3 a=historyAt(p+int2(-1,0)),b=historyAt(p+int2(1,0)),c=historyAt(p+int2(0,-1)),d=historyAt(p+int2(0,1));float3 edge=.65*max(max(a,b),max(c,d))+.35*(a+b+c+d)*.25;float3 spill=saturate((max(q,edge)-.58)/.42);float3 lagSignal=sqrt(saturate(q))-sqrt(saturate(target));float3 beam=bloom*.18*spill*spill*(1.-sqrt(saturate(target)));result[id.xy]=float4(lagSignal+beam,0);}
#else
[numthreads(8,8,1)] void pickupCompositeMain(uint3 id:SV_DispatchThreadID){if(id.x>=width||id.y>=height)return;float4 p=sourceAt(id.xy);float3 correction=correctionAt((float2(id.xy)+.5)/float2(width,height)).rgb;result[id.xy]=float4(clamp(p.rgb+amount*p.a*correction,min(p.rgb,0.),5.5),p.a);}
#endif

)deep";

}  // namespace deckboy::gpu::deep
