// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.
#pragma once

// NEON DRIFT'S SWAPPABLE ASSETS (James, 2026-12-21: "this animation can be
// done with different swappable assets?" -- all five ways). What the march
// reads (neon_drift.hpp Assets) made from the operator's own files:
//
//   - a PICTURE, a still or a clip, as frames no wider or taller than
//     kPictureMax, 24 a second, at most 20 seconds (it loops);
//   - a LOGO, a picture with a see-through background (or a plain one, which
//     is keyed out by its corner colour), as an outline field and its colours
//     on a kLogoN square;
//   - MODELS (OBJ, STL, glTF and GLB), each as a distance field on a kModelN
//     cube: the march cannot draw triangles, but it can draw a field.
//
// The file reading and the fields are here and need no SDL; decoding a
// picture goes through ffmpeg, as the tracker's clips do.

#include "engine/neon_drift.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <limits>
#include <sstream>
#include <string>
#include <vector>

namespace deckboy::neondrift {

struct PictureClip {
  int w = 0, h = 0;
  double fps = 24.0;
  std::vector<std::vector<std::uint32_t>> frames;   // RGBA words, red lowest
  // The frame showing at a cue time: the clip loops.
  const std::vector<std::uint32_t>* frameAt(double t, std::size_t* index = nullptr) const {
    if (frames.empty()) return nullptr;
    const double n = static_cast<double>(frames.size());
    double f = std::floor(std::max(0.0, t) * fps);
    f -= std::floor(f / n) * n;
    const std::size_t i = std::min(frames.size() - 1, static_cast<std::size_t>(f));
    if (index) *index = i;
    return &frames[i];
  }
};

struct LogoAsset {
  std::vector<std::uint32_t> rgba;   // kLogoN square
  std::vector<float> field;          // kLogoN square, negative inside, in its half-size
  float aspect = 1.0f;
};

// ---------------------------------------------------------------------------
// Picture streams from ffmpeg: PPM (P6) and PAM (P7, RGB_ALPHA) frames, one
// after another. Each frame says its own size.
// ---------------------------------------------------------------------------
// Takes whole frames from the front of `bytes` (at `at`), as RGBA words.
// False when the stream is not a picture stream at all.
inline bool takeFrames(const std::vector<std::uint8_t>& bytes, std::size_t& at, int& w, int& h,
                       std::vector<std::vector<std::uint32_t>>& out, std::size_t maxFrames) {
  for (;;) {
    if (out.size() >= maxFrames) return true;
    std::size_t p = at;
    if (bytes.size() < p + 3) return true;
    if (bytes[p] != 'P' || (bytes[p + 1] != '6' && bytes[p + 1] != '7')) return false;
    const bool pam = bytes[p + 1] == '7';
    p += 2;
    int fw = 0, fh = 0, depth = 3, maxval = 0;
    if (pam) {
      // WIDTH w / HEIGHT h / DEPTH d / MAXVAL m / TUPLTYPE t / ENDHDR, a line each.
      bool done = false;
      while (!done) {
        const std::size_t e = std::find(bytes.begin() + static_cast<std::ptrdiff_t>(p), bytes.end(), '\n') - bytes.begin();
        if (e >= bytes.size()) return true;   // more to come
        const std::string line(bytes.begin() + static_cast<std::ptrdiff_t>(p), bytes.begin() + static_cast<std::ptrdiff_t>(e));
        p = e + 1;
        std::istringstream ls(line);
        std::string key;
        ls >> key;
        if (key == "WIDTH") ls >> fw;
        else if (key == "HEIGHT") ls >> fh;
        else if (key == "DEPTH") ls >> depth;
        else if (key == "MAXVAL") ls >> maxval;
        else if (key == "ENDHDR") done = true;
      }
    } else {
      int field[3] = {0, 0, 0};
      for (int f = 0; f < 3; ++f) {
        while (p < bytes.size() && std::isspace(bytes[p])) ++p;
        if (p >= bytes.size()) return true;
        if (!std::isdigit(bytes[p])) return false;
        while (p < bytes.size() && std::isdigit(bytes[p])) field[f] = field[f] * 10 + (bytes[p++] - '0');
        if (p >= bytes.size()) return true;
      }
      ++p;   // the one white space before the pixels
      fw = field[0];
      fh = field[1];
      maxval = field[2];
    }
    if (fw <= 0 || fh <= 0 || maxval != 255 || (depth != 3 && depth != 4)) return false;
    const std::size_t size = static_cast<std::size_t>(fw) * static_cast<std::size_t>(fh) * static_cast<std::size_t>(depth);
    if (bytes.size() < p + size) return true;
    std::vector<std::uint32_t> frame(static_cast<std::size_t>(fw) * static_cast<std::size_t>(fh));
    for (std::size_t i = 0, j = p; i < frame.size(); ++i, j += static_cast<std::size_t>(depth)) {
      const std::uint32_t a = depth == 4 ? bytes[j + 3] : 255u;
      frame[i] = bytes[j] | (static_cast<std::uint32_t>(bytes[j + 1]) << 8) | (static_cast<std::uint32_t>(bytes[j + 2]) << 16) | (a << 24);
    }
    if (out.empty()) { w = fw; h = fh; }
    if (fw == w && fh == h) out.push_back(std::move(frame));
    at = p + size;
  }
}

// ---------------------------------------------------------------------------
// The logo: its outline as a distance field, and its colours.
// ---------------------------------------------------------------------------
// One dimension of the exact distance transform (Felzenszwalb and
// Huttenlocher): squared distances along a line.
inline void edt1(const float* f, float* d, int n, std::vector<int>& v, std::vector<float>& z) {
  const float inf = 1e20f;
  v.assign(static_cast<std::size_t>(n), 0);
  z.assign(static_cast<std::size_t>(n) + 1, 0.0f);
  int k = 0;
  v[0] = 0;
  z[0] = -inf;
  z[1] = inf;
  for (int q = 1; q < n; ++q) {
    float s;
    for (;;) {
      const int r = v[static_cast<std::size_t>(k)];
      s = ((f[q] + static_cast<float>(q) * q) - (f[r] + static_cast<float>(r) * r)) / (2.0f * (q - r));
      if (s <= z[static_cast<std::size_t>(k)] && k > 0) { --k; continue; }
      break;
    }
    ++k;
    v[static_cast<std::size_t>(k)] = q;
    z[static_cast<std::size_t>(k)] = s;
    z[static_cast<std::size_t>(k) + 1] = inf;
  }
  k = 0;
  for (int q = 0; q < n; ++q) {
    while (z[static_cast<std::size_t>(k) + 1] < q) ++k;
    const int r = v[static_cast<std::size_t>(k)];
    d[q] = static_cast<float>(q - r) * (q - r) + f[r];
  }
}
// The distance, in cells, from each cell to the nearest cell where `on`.
inline std::vector<float> distanceTo(const std::vector<std::uint8_t>& on, int n) {
  const float inf = 1e20f;
  std::vector<float> g(static_cast<std::size_t>(n) * n), line(static_cast<std::size_t>(n)), out(static_cast<std::size_t>(n));
  std::vector<int> v;
  std::vector<float> z;
  for (std::size_t i = 0; i < g.size(); ++i) g[i] = on[i] ? 0.0f : inf;
  for (int x = 0; x < n; ++x) {
    for (int y = 0; y < n; ++y) line[static_cast<std::size_t>(y)] = g[static_cast<std::size_t>(y) * n + x];
    edt1(line.data(), out.data(), n, v, z);
    for (int y = 0; y < n; ++y) g[static_cast<std::size_t>(y) * n + x] = out[static_cast<std::size_t>(y)];
  }
  for (int y = 0; y < n; ++y) {
    edt1(g.data() + static_cast<std::size_t>(y) * n, out.data(), n, v, z);
    for (int x = 0; x < n; ++x) g[static_cast<std::size_t>(y) * n + x] = std::sqrt(out[static_cast<std::size_t>(x)]);
  }
  return g;
}

// A logo from its picture (RGBA words, w x h). A picture with no see-through
// part has its background keyed out: the colour of its corners.
inline bool makeLogo(const std::vector<std::uint32_t>& px, int w, int h, LogoAsset& out, std::string& error) {
  if (w <= 0 || h <= 0 || px.size() < static_cast<std::size_t>(w) * h) {
    error = "the logo could not be read";
    return false;
  }
  bool clear = false;
  for (std::uint32_t c : px) clear = clear || (c >> 24) < 128u;
  std::vector<float> alpha(px.size());
  if (clear) {
    for (std::size_t i = 0; i < px.size(); ++i) alpha[i] = static_cast<float>(px[i] >> 24) / 255.0f;
  } else {
    const std::uint32_t corner = px[0];
    const V3 bg = unpackRgb(corner);
    for (std::size_t i = 0; i < px.size(); ++i) {
      const V3 c = unpackRgb(px[i]);
      const float d = std::fabs(c.x - bg.x) + std::fabs(c.y - bg.y) + std::fabs(c.z - bg.z);
      alpha[i] = clamp01((d - 0.12f) / 0.12f);
    }
  }
  // Into the square, the longer side across it, centred; four samples a cell.
  const int n = kLogoN;
  const float side = static_cast<float>(std::max(w, h));
  const float ox = (side - w) * 0.5f, oy = (side - h) * 0.5f;
  std::vector<std::uint8_t> inside(static_cast<std::size_t>(n) * n, 0), outside(static_cast<std::size_t>(n) * n, 0);
  std::vector<V3> colour(static_cast<std::size_t>(n) * n, V3{0, 0, 0});
  std::vector<std::uint8_t> known(static_cast<std::size_t>(n) * n, 0);
  int any = 0;
  for (int y = 0; y < n; ++y) {
    for (int x = 0; x < n; ++x) {
      float cover = 0.0f;
      V3 sum{0, 0, 0};
      float sumA = 0.0f;
      for (int sy = 0; sy < 2; ++sy) {
        for (int sx = 0; sx < 2; ++sx) {
          const float ix = (x + 0.25f + 0.5f * sx) / n * side - ox, iy = (y + 0.25f + 0.5f * sy) / n * side - oy;
          const int px0 = static_cast<int>(std::floor(ix)), py0 = static_cast<int>(std::floor(iy));
          if (px0 < 0 || py0 < 0 || px0 >= w || py0 >= h) continue;
          const std::size_t i = static_cast<std::size_t>(py0) * w + px0;
          cover += alpha[i] * 0.25f;
          sum = sum + unpackRgb(px[i]) * alpha[i];
          sumA += alpha[i];
        }
      }
      const std::size_t c = static_cast<std::size_t>(y) * n + x;
      inside[c] = cover >= 0.5f;
      outside[c] = !inside[c];
      any += inside[c];
      if (sumA > 0.01f) {
        colour[c] = sum * (1.0f / sumA);
        known[c] = 1;
      }
    }
  }
  if (any == 0) {
    error = "the logo has nothing in it: every pixel is see-through or the background";
    return false;
  }
  // The outline, both ways: outside, the distance to the nearest inside cell;
  // inside, minus the distance to the nearest outside one.
  const std::vector<float> toIn = distanceTo(inside, n), toOut = distanceTo(outside, n);
  out.field.assign(static_cast<std::size_t>(n) * n, 0.0f);
  for (std::size_t i = 0; i < out.field.size(); ++i) {
    const float cells = inside[i] ? -(toOut[i] - 0.5f) : (toIn[i] - 0.5f);
    out.field[i] = cells * 2.0f / n;
  }
  // Colours spread out past the edge, so the edge never mixes with the
  // see-through part's black.
  for (int pass = 0; pass < 6; ++pass) {
    std::vector<std::uint8_t> next = known;
    std::vector<V3> grown = colour;
    for (int y = 0; y < n; ++y) {
      for (int x = 0; x < n; ++x) {
        const std::size_t c = static_cast<std::size_t>(y) * n + x;
        if (known[c]) continue;
        V3 sum{0, 0, 0};
        int count = 0;
        for (int dy = -1; dy <= 1; ++dy) {
          for (int dx = -1; dx <= 1; ++dx) {
            const int xx = x + dx, yy = y + dy;
            if (xx < 0 || yy < 0 || xx >= n || yy >= n) continue;
            const std::size_t k = static_cast<std::size_t>(yy) * n + xx;
            if (known[k]) { sum = sum + colour[k]; ++count; }
          }
        }
        if (count) { grown[c] = sum * (1.0f / count); next[c] = 1; }
      }
    }
    colour.swap(grown);
    known.swap(next);
  }
  out.rgba.assign(static_cast<std::size_t>(n) * n, 0xFF000000u);
  for (std::size_t i = 0; i < out.rgba.size(); ++i) {
    const V3 c = colour[i];
    out.rgba[i] = static_cast<std::uint32_t>(std::lround(clamp01(c.x) * 255.0f)) |
                  (static_cast<std::uint32_t>(std::lround(clamp01(c.y) * 255.0f)) << 8) |
                  (static_cast<std::uint32_t>(std::lround(clamp01(c.z) * 255.0f)) << 16) | 0xFF000000u;
  }
  out.aspect = static_cast<float>(w) / static_cast<float>(h);
  return true;
}

// ---------------------------------------------------------------------------
// Models: triangles from OBJ, STL, glTF or GLB, then a distance field.
// ---------------------------------------------------------------------------
inline std::string lowerExt(const std::string& path) {
  const auto dot = path.find_last_of('.');
  std::string e = dot == std::string::npos ? std::string() : path.substr(dot + 1);
  for (char& ch : e) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
  return e;
}
inline bool readFileBytes(const std::string& path, std::string& out) {
  std::ifstream in(path, std::ios::binary);
  if (!in) return false;
  std::ostringstream ss;
  ss << in.rdbuf();
  out = ss.str();
  return true;
}

inline bool parseObj(const std::string& text, std::vector<float>& tris, std::string& error) {
  std::vector<float> v;
  std::istringstream in(text);
  std::string line;
  while (std::getline(in, line)) {
    if (line.size() < 2) continue;
    if (line[0] == 'v' && (line[1] == ' ' || line[1] == '\t')) {
      std::istringstream ls(line.substr(2));
      float x = 0, y = 0, z = 0;
      ls >> x >> y >> z;
      v.push_back(x); v.push_back(y); v.push_back(z);
    } else if (line[0] == 'f' && (line[1] == ' ' || line[1] == '\t')) {
      std::istringstream ls(line.substr(2));
      std::string tok;
      std::vector<int> idx;
      while (ls >> tok) {
        const int i = std::atoi(tok.c_str());   // "7", "7/2", "7/2/3", "7//3": the position comes first
        const int count = static_cast<int>(v.size() / 3);
        const int at = i > 0 ? i - 1 : count + i;
        if (i == 0 || at < 0 || at >= count) continue;
        idx.push_back(at);
      }
      for (std::size_t k = 2; k < idx.size(); ++k) {
        for (int c : {idx[0], idx[k - 1], idx[k]})
          for (int a = 0; a < 3; ++a) tris.push_back(v[static_cast<std::size_t>(c) * 3 + a]);
      }
    }
  }
  if (tris.empty()) error = "no faces in the OBJ file";
  return !tris.empty();
}

inline bool parseStl(const std::string& data, std::vector<float>& tris, std::string& error) {
  // Binary: an 80-byte header, a count, then 50 bytes a triangle.
  if (data.size() >= 84) {
    std::uint32_t count = 0;
    std::memcpy(&count, data.data() + 80, 4);
    if (count > 0 && data.size() >= 84 + static_cast<std::size_t>(count) * 50) {
      for (std::uint32_t t = 0; t < count; ++t) {
        float f[12];
        std::memcpy(f, data.data() + 84 + static_cast<std::size_t>(t) * 50, 48);
        for (int k = 3; k < 12; ++k) tris.push_back(f[k]);
      }
      return true;
    }
  }
  // Text: "vertex x y z", three a facet.
  std::istringstream in(data);
  std::string word;
  while (in >> word) {
    if (word == "vertex") {
      float x = 0, y = 0, z = 0;
      in >> x >> y >> z;
      tris.push_back(x); tris.push_back(y); tris.push_back(z);
    }
  }
  tris.resize(tris.size() / 9 * 9);
  if (tris.empty()) error = "no triangles in the STL file";
  return !tris.empty();
}

// A small JSON reader for glTF (its own, tolerant, as the ISF one is).
struct GJson {
  enum Type { Null, Bool, Num, Str, Arr, Obj } type = Null;
  double n = 0;
  std::string s;
  std::vector<GJson> a;
  std::vector<std::pair<std::string, GJson>> o;
  const GJson* get(const char* key) const {
    for (const auto& kv : o) if (kv.first == key) return &kv.second;
    return nullptr;
  }
  double num(const char* key, double fallback) const {
    const GJson* v = get(key);
    return v && v->type == Num ? v->n : fallback;
  }
};
inline bool gjsonValue(const std::string& t, std::size_t& i, GJson& v, int depth = 0) {
  auto ws = [&] { while (i < t.size() && std::isspace(static_cast<unsigned char>(t[i]))) ++i; };
  auto str = [&](std::string& out) {
    ++i;
    while (i < t.size() && t[i] != '"') {
      if (t[i] == '\\' && i + 1 < t.size()) { ++i; out += t[i] == 'n' ? '\n' : t[i]; if (t[i] == 'u') i += 4; }
      else out += t[i];
      ++i;
    }
    if (i >= t.size()) return false;
    ++i;
    return true;
  };
  if (depth > 64) return false;
  ws();
  if (i >= t.size()) return false;
  const char c = t[i];
  if (c == '{') {
    v.type = GJson::Obj;
    ++i;
    for (;;) {
      ws();
      if (i < t.size() && t[i] == '}') { ++i; return true; }
      if (i >= t.size() || t[i] != '"') return false;
      std::string key;
      if (!str(key)) return false;
      ws();
      if (i >= t.size() || t[i] != ':') return false;
      ++i;
      GJson child;
      if (!gjsonValue(t, i, child, depth + 1)) return false;
      v.o.emplace_back(std::move(key), std::move(child));
      ws();
      if (i < t.size() && t[i] == ',') ++i;
    }
  }
  if (c == '[') {
    v.type = GJson::Arr;
    ++i;
    for (;;) {
      ws();
      if (i < t.size() && t[i] == ']') { ++i; return true; }
      GJson child;
      if (!gjsonValue(t, i, child, depth + 1)) return false;
      v.a.push_back(std::move(child));
      ws();
      if (i < t.size() && t[i] == ',') ++i;
    }
  }
  if (c == '"') { v.type = GJson::Str; return str(v.s); }
  if (t.compare(i, 4, "true") == 0) { v.type = GJson::Bool; v.n = 1; i += 4; return true; }
  if (t.compare(i, 5, "false") == 0) { v.type = GJson::Bool; i += 5; return true; }
  if (t.compare(i, 4, "null") == 0) { i += 4; return true; }
  char* end = nullptr;
  v.n = std::strtod(t.c_str() + i, &end);
  if (end == t.c_str() + i) return false;
  v.type = GJson::Num;
  i = static_cast<std::size_t>(end - t.c_str());
  return true;
}
inline std::string base64Decode(const std::string& in) {
  std::string out;
  int val = 0, bits = -8;
  for (unsigned char c : in) {
    int d;
    if (c >= 'A' && c <= 'Z') d = c - 'A';
    else if (c >= 'a' && c <= 'z') d = c - 'a' + 26;
    else if (c >= '0' && c <= '9') d = c - '0' + 52;
    else if (c == '+' || c == '-') d = 62;
    else if (c == '/' || c == '_') d = 63;
    else continue;
    val = (val << 6) + d;
    bits += 6;
    if (bits >= 0) { out.push_back(static_cast<char>((val >> bits) & 0xFF)); bits -= 8; }
  }
  return out;
}

// glTF or GLB: every mesh's triangles, placed by the node tree.
inline bool parseGltf(const std::string& path, const std::string& data, std::vector<float>& tris, std::string& error) {
  std::string json, glbBin;
  if (data.size() >= 20 && data.compare(0, 4, "glTF") == 0) {
    std::size_t at = 12;
    while (at + 8 <= data.size()) {
      std::uint32_t len = 0, type = 0;
      std::memcpy(&len, data.data() + at, 4);
      std::memcpy(&type, data.data() + at + 4, 4);
      if (at + 8 + len > data.size()) break;
      if (type == 0x4E4F534Au) json = data.substr(at + 8, len);
      else if (type == 0x004E4942u) glbBin = data.substr(at + 8, len);
      at += 8 + ((len + 3u) & ~3u);
    }
  } else {
    json = data;
  }
  GJson root;
  std::size_t i = 0;
  if (json.empty() || !gjsonValue(json, i, root) || root.type != GJson::Obj) {
    error = "the glTF file could not be read";
    return false;
  }
  // The buffers.
  std::vector<std::string> buffers;
  if (const GJson* bs = root.get("buffers")) {
    for (const GJson& b : bs->a) {
      const GJson* uri = b.get("uri");
      if (!uri) { buffers.push_back(glbBin); continue; }
      const std::string& u = uri->s;
      const auto comma = u.find(',');
      if (u.compare(0, 5, "data:") == 0 && comma != std::string::npos) {
        buffers.push_back(base64Decode(u.substr(comma + 1)));
      } else {
        const auto slash = path.find_last_of("/\\");
        std::string bytes;
        if (!readFileBytes((slash == std::string::npos ? std::string() : path.substr(0, slash + 1)) + u, bytes)) {
          error = "the glTF file's data (" + u + ") is not beside it";
          return false;
        }
        buffers.push_back(std::move(bytes));
      }
    }
  }
  const GJson* views = root.get("bufferViews");
  const GJson* accessors = root.get("accessors");
  const GJson* meshes = root.get("meshes");
  if (!views || !accessors || !meshes) {
    error = "the glTF file has no meshes";
    return false;
  }
  // One accessor's values, as floats (positions) or whole numbers (indices).
  auto read = [&](int a, std::vector<double>& out, int& comps) -> bool {
    if (a < 0 || a >= static_cast<int>(accessors->a.size())) return false;
    const GJson& acc = accessors->a[static_cast<std::size_t>(a)];
    const int view = static_cast<int>(acc.num("bufferView", -1));
    if (view < 0 || view >= static_cast<int>(views->a.size())) return false;
    const GJson& bv = views->a[static_cast<std::size_t>(view)];
    const int buf = static_cast<int>(bv.num("buffer", 0));
    if (buf < 0 || buf >= static_cast<int>(buffers.size())) return false;
    const std::string& B = buffers[static_cast<std::size_t>(buf)];
    const std::size_t count = static_cast<std::size_t>(acc.num("count", 0));
    const int ctype = static_cast<int>(acc.num("componentType", 5126));
    const GJson* type = acc.get("type");
    comps = !type ? 1 : type->s == "VEC3" ? 3 : type->s == "VEC2" ? 2 : type->s == "VEC4" ? 4 : 1;
    const int size = ctype == 5126 || ctype == 5125 ? 4 : ctype == 5123 || ctype == 5122 ? 2 : 1;
    const std::size_t stride = bv.num("byteStride", 0) > 0 ? static_cast<std::size_t>(bv.num("byteStride", 0))
                                                             : static_cast<std::size_t>(size * comps);
    const std::size_t base = static_cast<std::size_t>(bv.num("byteOffset", 0) + acc.num("byteOffset", 0));
    if (count == 0 || base + (count - 1) * stride + static_cast<std::size_t>(size * comps) > B.size()) return false;
    out.resize(count * static_cast<std::size_t>(comps));
    for (std::size_t k = 0; k < count; ++k) {
      for (int c = 0; c < comps; ++c) {
        const char* p = B.data() + base + k * stride + static_cast<std::size_t>(c * size);
        double val = 0;
        if (ctype == 5126) { float f; std::memcpy(&f, p, 4); val = f; }
        else if (ctype == 5125) { std::uint32_t u; std::memcpy(&u, p, 4); val = u; }
        else if (ctype == 5123) { std::uint16_t u; std::memcpy(&u, p, 2); val = u; }
        else if (ctype == 5122) { std::int16_t u; std::memcpy(&u, p, 2); val = u; }
        else if (ctype == 5121) val = static_cast<unsigned char>(*p);
        else val = static_cast<signed char>(*p);
        out[k * static_cast<std::size_t>(comps) + static_cast<std::size_t>(c)] = val;
      }
    }
    return true;
  };
  using M4 = std::array<double, 16>;   // column-major, as glTF writes it
  auto mul = [](const M4& a, const M4& b) {
    M4 r{};
    for (int c = 0; c < 4; ++c)
      for (int rr = 0; rr < 4; ++rr) {
        double s = 0;
        for (int k = 0; k < 4; ++k) s += a[k * 4 + rr] * b[c * 4 + k];
        r[c * 4 + rr] = s;
      }
    return r;
  };
  auto local = [](const GJson& node) {
    M4 m{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    if (const GJson* mm = node.get("matrix"); mm && mm->a.size() == 16) {
      for (int k = 0; k < 16; ++k) m[static_cast<std::size_t>(k)] = mm->a[static_cast<std::size_t>(k)].n;
      return m;
    }
    double t[3] = {0, 0, 0}, s[3] = {1, 1, 1}, q[4] = {0, 0, 0, 1};
    if (const GJson* v = node.get("translation"); v && v->a.size() == 3) for (int k = 0; k < 3; ++k) t[k] = v->a[static_cast<std::size_t>(k)].n;
    if (const GJson* v = node.get("scale"); v && v->a.size() == 3) for (int k = 0; k < 3; ++k) s[k] = v->a[static_cast<std::size_t>(k)].n;
    if (const GJson* v = node.get("rotation"); v && v->a.size() == 4) for (int k = 0; k < 4; ++k) q[k] = v->a[static_cast<std::size_t>(k)].n;
    const double x = q[0], y = q[1], z = q[2], w = q[3];
    const double R[9] = {1 - 2 * (y * y + z * z), 2 * (x * y + z * w), 2 * (x * z - y * w),
                         2 * (x * y - z * w), 1 - 2 * (x * x + z * z), 2 * (y * z + x * w),
                         2 * (x * z + y * w), 2 * (y * z - x * w), 1 - 2 * (x * x + y * y)};
    for (int c = 0; c < 3; ++c)
      for (int r = 0; r < 3; ++r) m[static_cast<std::size_t>(c * 4 + r)] = R[c * 3 + r] * s[c];
    m[12] = t[0]; m[13] = t[1]; m[14] = t[2];
    return m;
  };
  auto addMesh = [&](int mesh, const M4& m) {
    if (mesh < 0 || mesh >= static_cast<int>(meshes->a.size())) return;
    const GJson* prims = meshes->a[static_cast<std::size_t>(mesh)].get("primitives");
    if (!prims) return;
    for (const GJson& prim : prims->a) {
      const int mode = static_cast<int>(prim.num("mode", 4));
      if (mode != 4) continue;   // triangles only
      const GJson* attrs = prim.get("attributes");
      const GJson* pos = attrs ? attrs->get("POSITION") : nullptr;
      if (!pos) continue;
      std::vector<double> P, I;
      int pc = 0, ic = 0;
      if (!read(static_cast<int>(pos->n), P, pc) || pc != 3) continue;
      const std::size_t verts = P.size() / 3;
      std::vector<std::size_t> idx;
      if (const GJson* ind = prim.get("indices"); ind && read(static_cast<int>(ind->n), I, ic)) {
        for (double d : I) idx.push_back(static_cast<std::size_t>(d));
      } else {
        for (std::size_t k = 0; k < verts; ++k) idx.push_back(k);
      }
      for (std::size_t k = 0; k + 2 < idx.size(); k += 3) {
        if (idx[k] >= verts || idx[k + 1] >= verts || idx[k + 2] >= verts) continue;
        for (int c = 0; c < 3; ++c) {
          const std::size_t v = idx[k + static_cast<std::size_t>(c)];
          const double x = P[v * 3], y = P[v * 3 + 1], z = P[v * 3 + 2];
          tris.push_back(static_cast<float>(m[0] * x + m[4] * y + m[8] * z + m[12]));
          tris.push_back(static_cast<float>(m[1] * x + m[5] * y + m[9] * z + m[13]));
          tris.push_back(static_cast<float>(m[2] * x + m[6] * y + m[10] * z + m[14]));
        }
      }
    }
  };
  const GJson* nodes = root.get("nodes");
  bool placed = false;
  if (nodes) {
    // From each scene root, down the tree.
    std::vector<int> roots;
    const GJson* scenes = root.get("scenes");
    const int scene = static_cast<int>(root.num("scene", 0));
    if (scenes && scene >= 0 && scene < static_cast<int>(scenes->a.size())) {
      if (const GJson* ns = scenes->a[static_cast<std::size_t>(scene)].get("nodes"))
        for (const GJson& n : ns->a) roots.push_back(static_cast<int>(n.n));
    }
    if (roots.empty()) for (std::size_t k = 0; k < nodes->a.size(); ++k) roots.push_back(static_cast<int>(k));
    std::vector<std::pair<int, M4>> stack;
    const M4 id{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    for (int r : roots) stack.emplace_back(r, id);
    int guard = 0;
    while (!stack.empty() && ++guard < 100000) {
      auto [n, parent] = stack.back();
      stack.pop_back();
      if (n < 0 || n >= static_cast<int>(nodes->a.size())) continue;
      const GJson& node = nodes->a[static_cast<std::size_t>(n)];
      const M4 m = mul(parent, local(node));
      if (const GJson* mesh = node.get("mesh")) { addMesh(static_cast<int>(mesh->n), m); placed = true; }
      if (const GJson* kids = node.get("children")) for (const GJson& k : kids->a) stack.emplace_back(static_cast<int>(k.n), m);
    }
  }
  if (!placed) {
    const M4 id{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    for (std::size_t k = 0; k < meshes->a.size(); ++k) addMesh(static_cast<int>(k), id);
  }
  tris.resize(tris.size() / 9 * 9);
  if (tris.empty()) error = "the glTF file has no triangles";
  return !tris.empty();
}

inline bool loadMesh(const std::string& path, std::vector<float>& tris, std::string& error) {
  std::string data;
  if (!readFileBytes(path, data)) {
    error = "cannot open the file";
    return false;
  }
  const std::string ext = lowerExt(path);
  if (ext == "obj") return parseObj(data, tris, error);
  if (ext == "stl") return parseStl(data, tris, error);
  if (ext == "gltf" || ext == "glb") return parseGltf(path, data, tris, error);
  error = "not a model Neon Drift can read (OBJ, STL, glTF or GLB)";
  return false;
}

// The nearest point of a triangle to p (Ericson, Real-Time Collision Detection).
inline V3 closestOnTriangle(V3 p, V3 a, V3 b, V3 c) {
  const V3 ab = b - a, ac = c - a, ap = p - a;
  const float d1 = dot(ab, ap), d2 = dot(ac, ap);
  if (d1 <= 0 && d2 <= 0) return a;
  const V3 bp = p - b;
  const float d3 = dot(ab, bp), d4 = dot(ac, bp);
  if (d3 >= 0 && d4 <= d3) return b;
  const float vc = d1 * d4 - d3 * d2;
  if (vc <= 0 && d1 >= 0 && d3 <= 0) return a + ab * (d1 / (d1 - d3));
  const V3 cp = p - c;
  const float d5 = dot(ab, cp), d6 = dot(ac, cp);
  if (d6 >= 0 && d5 <= d6) return c;
  const float vb = d5 * d2 - d1 * d6;
  if (vb <= 0 && d2 >= 0 && d6 <= 0) return a + ac * (d2 / (d2 - d6));
  const float va = d3 * d6 - d5 * d4;
  if (va <= 0 && (d4 - d3) >= 0 && (d5 - d6) >= 0) return b + (c - b) * ((d4 - d3) / ((d4 - d3) + (d5 - d6)));
  const float den = 1.0f / (va + vb + vc);
  return a + ab * (vb * den) + ac * (vc * den);
}

// Triangles (nine floats each) into a distance field, kModelN cubed over
// [-1, 1], negative inside, the model scaled and centred to fill 0.95 of it.
inline bool bakeModel(std::vector<float> tris, std::vector<float>& field, std::string& error) {
  if (tris.size() < 9) {
    error = "the model has no triangles";
    return false;
  }
  V3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
  for (std::size_t i = 0; i + 2 < tris.size(); i += 3) {
    if (!std::isfinite(tris[i]) || !std::isfinite(tris[i + 1]) || !std::isfinite(tris[i + 2])) {
      error = "the model has broken numbers in it";
      return false;
    }
    lo = {std::min(lo.x, tris[i]), std::min(lo.y, tris[i + 1]), std::min(lo.z, tris[i + 2])};
    hi = {std::max(hi.x, tris[i]), std::max(hi.y, tris[i + 1]), std::max(hi.z, tris[i + 2])};
  }
  const V3 mid = (lo + hi) * 0.5f;
  const float half = std::max(hi.x - lo.x, std::max(hi.y - lo.y, hi.z - lo.z)) * 0.5f;
  if (!(half > 0)) {
    error = "the model is flat";
    return false;
  }
  const float k = 0.95f / half;
  for (std::size_t i = 0; i + 2 < tris.size(); i += 3) {
    tris[i] = (tris[i] - mid.x) * k;
    tris[i + 1] = (tris[i + 1] - mid.y) * k;
    tris[i + 2] = (tris[i + 2] - mid.z) * k;
  }
  const int n = kModelN;
  const float cell = 2.0f / n;
  const std::size_t total = static_cast<std::size_t>(n) * n * n;
  const std::size_t triCount = tris.size() / 9;
  auto centre = [&](int x, int y, int z) { return V3{(x + 0.5f) * cell - 1.0f, (y + 0.5f) * cell - 1.0f, (z + 0.5f) * cell - 1.0f}; };
  auto tri = [&](std::size_t t, int c) { const float* f = &tris[t * 9 + static_cast<std::size_t>(c) * 3]; return V3{f[0], f[1], f[2]}; };
  // 1. Near each triangle, the exact distance and which triangle.
  std::vector<float> dist(total, 1e30f);
  std::vector<std::int32_t> nearTri(total, -1);
  auto cellOf = [&](float v) { return std::clamp(static_cast<int>(std::floor((v + 1.0f) / cell)), 0, n - 1); };
  for (std::size_t t = 0; t < triCount; ++t) {
    const V3 a = tri(t, 0), b = tri(t, 1), c = tri(t, 2);
    const int x0 = cellOf(std::min(a.x, std::min(b.x, c.x)) - cell), x1 = cellOf(std::max(a.x, std::max(b.x, c.x)) + cell);
    const int y0 = cellOf(std::min(a.y, std::min(b.y, c.y)) - cell), y1 = cellOf(std::max(a.y, std::max(b.y, c.y)) + cell);
    const int z0 = cellOf(std::min(a.z, std::min(b.z, c.z)) - cell), z1 = cellOf(std::max(a.z, std::max(b.z, c.z)) + cell);
    for (int z = z0; z <= z1; ++z)
      for (int y = y0; y <= y1; ++y)
        for (int x = x0; x <= x1; ++x) {
          const V3 p = centre(x, y, z);
          const float d = len(p - closestOnTriangle(p, a, b, c));
          const std::size_t i = (static_cast<std::size_t>(z) * n + y) * n + x;
          if (d < dist[i]) { dist[i] = d; nearTri[i] = static_cast<std::int32_t>(t); }
        }
  }
  // 2. Out from there: each cell tries its neighbours' nearest triangles,
  // sweeping forwards and back until nothing gets nearer.
  for (int pass = 0; pass < 8; ++pass) {
    bool changed = false;
    const bool fwd = pass % 2 == 0;
    for (int zi = 0; zi < n; ++zi) {
      const int z = fwd ? zi : n - 1 - zi;
      for (int yi = 0; yi < n; ++yi) {
        const int y = fwd ? yi : n - 1 - yi;
        for (int xi = 0; xi < n; ++xi) {
          const int x = fwd ? xi : n - 1 - xi;
          const std::size_t i = (static_cast<std::size_t>(z) * n + y) * n + x;
          const V3 p = centre(x, y, z);
          for (int dz = -1; dz <= 1; ++dz)
            for (int dy = -1; dy <= 1; ++dy)
              for (int dx = -1; dx <= 1; ++dx) {
                const int xx = x + dx, yy = y + dy, zz = z + dz;
                if (xx < 0 || yy < 0 || zz < 0 || xx >= n || yy >= n || zz >= n) continue;
                const std::int32_t t = nearTri[(static_cast<std::size_t>(zz) * n + yy) * n + xx];
                if (t < 0 || t == nearTri[i]) continue;
                const float d = len(p - closestOnTriangle(p, tri(static_cast<std::size_t>(t), 0), tri(static_cast<std::size_t>(t), 1),
                                                           tri(static_cast<std::size_t>(t), 2)));
                if (d < dist[i] - 1e-7f) { dist[i] = d; nearTri[i] = t; changed = true; }
              }
        }
      }
    }
    if (!changed && pass >= 1) break;
  }
  // 3. Inside or out: along each axis, count the crossings of a line through
  // the cell's centre; two of the three axes saying odd is inside.
  std::vector<std::uint8_t> votes(total, 0);
  for (int axis = 0; axis < 3; ++axis) {
    // Which triangles cross each line, by the two other coordinates.
    const int u = (axis + 1) % 3, v = (axis + 2) % 3;
    std::vector<std::vector<std::uint32_t>> lines(static_cast<std::size_t>(n) * n);
    auto comp = [](V3 p, int a) { return a == 0 ? p.x : a == 1 ? p.y : p.z; };
    for (std::size_t t = 0; t < triCount; ++t) {
      const V3 a = tri(t, 0), b = tri(t, 1), c = tri(t, 2);
      const int u0 = cellOf(std::min(comp(a, u), std::min(comp(b, u), comp(c, u)))), u1 = cellOf(std::max(comp(a, u), std::max(comp(b, u), comp(c, u))));
      const int v0 = cellOf(std::min(comp(a, v), std::min(comp(b, v), comp(c, v)))), v1 = cellOf(std::max(comp(a, v), std::max(comp(b, v), comp(c, v))));
      for (int vv = v0; vv <= v1; ++vv)
        for (int uu = u0; uu <= u1; ++uu) lines[static_cast<std::size_t>(vv) * n + uu].push_back(static_cast<std::uint32_t>(t));
    }
    std::vector<float> hits;
    for (int vv = 0; vv < n; ++vv) {
      for (int uu = 0; uu < n; ++uu) {
        // A slightly odd point on the line, so it misses edges and corners.
        const float pu = (uu + 0.5f) * cell - 1.0f + 1.3e-4f, pv = (vv + 0.5f) * cell - 1.0f + 0.7e-4f;
        hits.clear();
        for (std::uint32_t t : lines[static_cast<std::size_t>(vv) * n + uu]) {
          const V3 a = tri(t, 0), b = tri(t, 1), c = tri(t, 2);
          // Where the line at (pu, pv) meets the triangle, by its 2D barycentrics.
          const float au = comp(a, u) - pu, av = comp(a, v) - pv, bu = comp(b, u) - pu, bv = comp(b, v) - pv,
                      cu = comp(c, u) - pu, cv = comp(c, v) - pv;
          const float w0 = bu * cv - bv * cu, w1 = cu * av - cv * au, w2 = au * bv - av * bu;
          if (!((w0 >= 0 && w1 >= 0 && w2 >= 0) || (w0 <= 0 && w1 <= 0 && w2 <= 0))) continue;
          const float s = w0 + w1 + w2;
          if (std::fabs(s) < 1e-12f) continue;
          hits.push_back((w0 * comp(a, axis) + w1 * comp(b, axis) + w2 * comp(c, axis)) / s);
        }
        std::sort(hits.begin(), hits.end());
        std::size_t h = 0;
        for (int w = 0; w < n; ++w) {
          const float pw = (w + 0.5f) * cell - 1.0f;
          while (h < hits.size() && hits[h] < pw) ++h;
          if (h % 2 == 1) {
            int xyz[3];
            xyz[axis] = w; xyz[u] = uu; xyz[v] = vv;
            ++votes[(static_cast<std::size_t>(xyz[2]) * n + xyz[1]) * n + xyz[0]];
          }
        }
      }
    }
  }
  field.resize(total);
  std::size_t inside = 0;
  for (std::size_t i = 0; i < total; ++i) {
    const bool in = votes[i] >= 2;
    inside += in;
    field[i] = in ? -dist[i] : dist[i];
  }
  // An open shell (no inside at all): draw it as a thin skin.
  if (inside == 0) for (float& f : field) f -= cell * 0.5f;
  return true;
}

}  // namespace deckboy::neondrift
