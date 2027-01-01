// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// NEON DRIFT (engine/neon_drift.hpp): nothing clips. Over one whole period of
// the world, at several settings, every thing stays inside its cell, clear of
// the camera's path and of every ribbon, and no small thing touches a big one;
// the ribbons never touch each other or the camera; and the world comes round
// in step at the end of its period. No files, SDL or display needed.
// Standalone: c++ -std=c++20 -I native tools/neon_drift_check.cpp -o neon-drift-check
#include "engine/neon_drift.hpp"

#include <cmath>
#include <cstdio>
#include <iostream>
#include <string>

namespace {
namespace nd = deckboy::neondrift;
int failures = 0, checks = 0;
void expect(bool condition, const std::string& label) {
  ++checks;
  if (!condition) {
    ++failures;
    if (failures <= 40) std::cerr << "[fail] " << label << '\n';
  }
}

// Stand-ins for the operator's own: a 16:9 picture, a round logo in a wide
// frame, and two models (a ball and a box) that fill as much of their space
// as a loaded model may (0.95 of it).
struct OwnAssets {
  std::vector<std::uint32_t> picture, logoRgba;
  std::vector<float> logoField, models;
  nd::Assets assets;
  OwnAssets() {
    picture.assign(160 * 90, 0xFF3366CCu);
    logoRgba.assign(nd::kLogoN * nd::kLogoN, 0xFFFFFFFFu);
    logoField.resize(nd::kLogoN * nd::kLogoN);
    for (int y = 0; y < nd::kLogoN; ++y)
      for (int x = 0; x < nd::kLogoN; ++x) {
        const float fx = (x + 0.5f) / nd::kLogoN * 2.0f - 1.0f, fy = 1.0f - (y + 0.5f) / nd::kLogoN * 2.0f;
        // A wide logo: an ellipse as wide as the square and half as tall.
        logoField[y * nd::kLogoN + x] = std::sqrt(fx * fx + 4.0f * fy * fy) * 0.5f - 0.5f;
      }
    const int n = nd::kModelN;
    models.resize(2u * n * n * n);
    for (int m = 0; m < 2; ++m)
      for (int z = 0; z < n; ++z)
        for (int y = 0; y < n; ++y)
          for (int x = 0; x < n; ++x) {
            const nd::V3 q{(x + 0.5f) / n * 2 - 1, (y + 0.5f) / n * 2 - 1, (z + 0.5f) / n * 2 - 1};
            models[((static_cast<std::size_t>(m) * n + z) * n + y) * n + x] =
                m == 0 ? nd::len(q) - 0.95f : nd::sdBox(q, {0.95f, 0.95f, 0.95f});
          }
    assets.picture = picture.data();
    assets.picW = 160;
    assets.picH = 90;
    assets.logoRgba = logoRgba.data();
    assets.logoField = logoField.data();
    assets.logoAspect = 2.0f;
    assets.models = models.data();
    assets.modelCount = 2;
  }
};
OwnAssets& own() {
  static OwnAssets o;
  return o;
}

nd::Frame3 frameFor(double wind, double size, double density, double turn, std::uint32_t seed, int objects = -1) {
  nd::State st;
  st.turn = turn;
  nd::Controls c;
  c.wind = wind;
  c.size = size;
  c.density = density;
  c.ribbons = 1.0;
  c.seed = seed;
  if (objects >= 0) {
    c.objects = objects;
    for (double& m : c.mix) m = 1.0;
    return nd::sceneFor(st, c, 1920, 1080, &own().assets).F;
  }
  return nd::sceneFor(st, c, 1920, 1080).F;
}

std::string where(int layer, int ix, int iy, int iz, const nd::Thing& t) {
  char text[160];
  std::snprintf(text, sizeof text, "layer %d cell %d,%d,%d kind %d at %.3f,%.3f,%.3f size %.3f", layer, ix, iy, iz, t.kind,
                t.centre.x, t.centre.y, t.centre.z, t.s);
  return text;
}

// Every thing of one setting, over one period.
void checkThings(const nd::Frame3& F, const char* label) {
  long long things = 0;
  for (int layer = 0; layer < nd::kLayers; ++layer) {
    const float kc = nd::kCellOf[layer];
    const int span = static_cast<int>(std::ceil(26.0f / kc));
    for (int iz = 0; iz < nd::kPeriodCells[layer]; ++iz) {
      for (int iy = -span; iy < span; ++iy) {
        for (int ix = -span; ix < span; ++ix) {
          const nd::Thing t = nd::thingIn(ix, iy, iz, layer, F);
          if (t.kind == nd::Empty) continue;
          ++things;
          const float r = t.s * nd::reachOf(t.kind, F);
          const std::string at = std::string(label) + ": " + where(layer, ix, iy, iz, t);
          // Inside its own cell: the ray only looks in the cell it is in.
          const float lo[3] = {ix * kc, iy * kc, iz * kc};
          const float c[3] = {t.centre.x, t.centre.y, t.centre.z};
          for (int a = 0; a < 3; ++a) {
            expect(c[a] - r >= lo[a] - 1e-3f && c[a] + r <= lo[a] + kc + 1e-3f, at + " reaches out of its cell");
          }
          // Never on the camera's path: along the thing's whole length, the
          // path stays at least 0.3 from its surface.
          for (float dz = -r - 0.5f; dz <= r + 0.5f; dz += 0.05f) {
            float px, py;
            nd::pathAt(t.centre.z + dz, F.wind, px, py);
            const nd::Hit h = nd::thingDistance(t, nd::V3{px, py, t.centre.z + dz}, F);
            if (h.d < 0.3f) {
              expect(false, at + " comes within 0.3 of the camera's path");
              break;
            }
          }
          // Clear of every ribbon there could be.
          expect(nd::ribbonDistance(t.centre, static_cast<float>(nd::kMaxRibbons), F.wind).d >= r,
                 at + " touches a ribbon");
          // A small thing clear of the big thing round it.
          if (layer == 1) {
            const nd::Thing big = nd::thingRaw(static_cast<int>(std::floor(t.centre.x / nd::kCellOf[0])),
                                               static_cast<int>(std::floor(t.centre.y / nd::kCellOf[0])),
                                               static_cast<int>(std::floor(t.centre.z / nd::kCellOf[0])), 0, F);
            if (big.kind != nd::Empty) {
              expect(nd::len(t.centre - big.centre) >= r + big.s * nd::reachOf(big.kind, F), at + " touches a big thing");
            }
          }
        }
      }
    }
  }
  expect(things > 50000, std::string(label) + ": space is nearly empty (" + std::to_string(things) + " things)");
  std::cout << label << ": " << things << " things checked\n";
}

// The camera, all the way round: nothing within 0.3 of the eye.
void checkEye(const nd::Frame3& F, const char* label) {
  for (float z = 0.0f; z < nd::kPeriod; z += 0.05f) {
    float px, py;
    nd::pathAt(z, F.wind, px, py);
    const nd::V3 eye{px, py, z};
    float nearest = nd::ribbonDistance(eye, static_cast<float>(nd::kMaxRibbons), F.wind).d;
    for (int layer = 0; layer < nd::kLayers; ++layer) {
      const float kc = nd::kCellOf[layer];
      const int cx = static_cast<int>(std::floor(eye.x / kc)), cy = static_cast<int>(std::floor(eye.y / kc)),
                cz = static_cast<int>(std::floor(eye.z / kc));
      for (int dz = -1; dz <= 1; ++dz)
        for (int dy = -1; dy <= 1; ++dy)
          for (int dx = -1; dx <= 1; ++dx) {
            const nd::Thing t = nd::thingIn(cx + dx, cy + dy, cz + dz, layer, F);
            if (t.kind != nd::Empty) nearest = std::min(nearest, nd::thingDistance(t, eye, F).d);
          }
    }
    if (nearest < 0.3f) {
      expect(false, std::string(label) + ": something is " + std::to_string(nearest) + " from the eye at z " + std::to_string(z));
      return;
    }
  }
  expect(true, label);
}

// The ribbons' rings: each band, tilted as far as it goes, keeps clear of the next.
void checkRibbonsApart() {
  for (float z = 0.0f; z < nd::kPeriod; z += 0.5f) {
    for (int i = 0; i + 1 < nd::kMaxRibbons; ++i) {
      const float outI = nd::ribbonHalfWidth(i) * std::sin(0.5f) + nd::kRibbonHalfT;
      const float inJ = nd::ribbonHalfWidth(i + 1) * std::sin(0.5f) + nd::kRibbonHalfT;
      const float gap = nd::ribbonRadius(i + 1, z) - nd::ribbonRadius(i, z) - outI - inJ;
      if (gap < 0.1f) {
        expect(false, "ribbons " + std::to_string(i) + " and " + std::to_string(i + 1) + " touch at z " + std::to_string(z));
        return;
      }
    }
  }
  expect(true, "ribbons apart");
}

// The world comes round: the path, and every cell's thing one period on.
void checkPeriod(const nd::Frame3& F) {
  for (float z = 0.0f; z < 200.0f; z += 7.3f) {
    float x0, y0, x1, y1;
    nd::pathAt(z, F.wind, x0, y0);
    nd::pathAt(z + nd::kPeriod, F.wind, x1, y1);
    expect(std::fabs(x0 - x1) < 2e-3f && std::fabs(y0 - y1) < 2e-3f, "the path comes round at z " + std::to_string(z));
  }
  for (int layer = 0; layer < nd::kLayers; ++layer) {
    for (int iz = -3; iz < 3; ++iz)
      for (int iy = -4; iy < 4; ++iy)
        for (int ix = -4; ix < 4; ++ix) {
          const nd::Thing a = nd::thingIn(ix, iy, iz, layer, F);
          const nd::Thing b = nd::thingIn(ix, iy, iz + nd::kPeriodCells[layer], layer, F);
          expect(a.kind == b.kind && (a.kind == nd::Empty || (std::fabs(a.centre.x - b.centre.x) < 1e-3f &&
                                                              std::fabs(a.centre.z + nd::kPeriod - b.centre.z) < 1e-2f)),
                 "cell " + std::to_string(ix) + "," + std::to_string(iy) + "," + std::to_string(iz) + " comes round");
        }
  }
}
}  // namespace

int main() {
  // Native preserves the exact old cap; Detail changes only the march raster,
  // never scene aspect, step budget or the clipping/period checks below.
  auto checkGpuRaster = [](int w, int h, int detail, bool native,
                          int ew, int eh, int sw, int sh) {
    const auto got = nd::gpuRasterFor(w, h, detail, native);
    expect(got.w == ew && got.h == eh && got.sceneW == sw && got.sceneH == sh,
           "GPU raster and independent scene aspect");
  };
  checkGpuRaster(1920, 1080, 0, false, 480, 270, 1920, 1080);
  checkGpuRaster(1920, 1080, 1, false, 800, 450, 1920, 1080);
  checkGpuRaster(1920, 1080, 2, false, 1280, 720, 1920, 1080);
  checkGpuRaster(1920, 1080, 1, true, 1920, 1080, 1920, 1080);
  checkGpuRaster(3840, 2160, 1, true, 1920, 1080, 1920, 1080);
  checkGpuRaster(3840, 2160, 1, false, 800, 450, 1920, 1080);
  checkGpuRaster(1080, 1920, 1, false, 540, 960, 540, 960);
  checkGpuRaster(1921, 1081, 1, false, 800, 450, 1921, 1081);
  checkGpuRaster(1921, 1081, 1, true, 1921, 1081, 1921, 1081);
  checkGpuRaster(320, 180, 2, false, 320, 180, 320, 180);
  checkGpuRaster(3840, 2, 0, false, 3840, 2, 3840, 2);
  expect(nd::stepsFor(0) == 72 && nd::stepsFor(1) == 96 && nd::stepsFor(2) == 128,
         "existing Detail step budgets unchanged");
  checkRibbonsApart();
  const struct { double wind, size, density, turn; std::uint32_t seed; int objects; const char* label; } settings[] = {
      {0.4, 0.6, 1.0, 0.0, 1, -1, "defaults, full"},
      {0.0, 1.0, 1.0, 3.0, 7, -1, "straight path, biggest things"},
      {1.0, 1.0, 1.0, 11.0, 99, -1, "most winding, biggest things"},
      {1.0, 0.0, 0.6, 20.0, 12345, -1, "most winding, smallest things"},
      {1.0, 1.0, 1.0, 5.0, 31, 0, "your own among everything, biggest"},
      {0.6, 1.0, 1.0, 9.0, 77, 4, "only your own, biggest"},
  };
  for (const auto& s : settings) {
    const nd::Frame3 F = frameFor(s.wind, s.size, s.density, s.turn, s.seed, s.objects);
    checkThings(F, s.label);
    checkEye(F, s.label);
    checkPeriod(F);
  }
  std::cout << "neon drift: " << checks - failures << "/" << checks << " checks passed\n";
  return failures == 0 ? 0 : 1;
}
