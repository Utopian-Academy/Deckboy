// ============================================================================
// media_engine_generators.ipp — the generated pictures and drawn transitions.
//
// Swirl, the moire field, Lumia, Illusion, the Sutekh Time Tunneller's
// position, ISF sources, the Portal (as a picture and as a transition) and the
// Shatter transition, with the GPU transition plan. The music tracker's
// frame and the GPU source plans (cueMadeOnGpu, Swirl's Echo, Strata and
// Paint) stand here too.
//
// Part of media_engine.cpp — included by it at the place this code used to
// stand, so it is the same translation unit. Do NOT compile it separately.
// ============================================================================

// ---------------------------------------------------------------------------
// buildSwirl - a slow spiral of melting pixel greens.
//
// The trailer's background, which James asked to have as a pattern: a field
// twisted into a spiral, domain-warped five times, cut into four bands of
// green with a yellow crest and a dark outline where the bands meet. Ported
// from the trailer's GLSL (james-04's, original code) to the CPU: the field is
// evaluated ONCE per cell on a fixed 480-cell-wide grid and the outline taken
// by comparing neighbouring cells -- what the shader did with two extra field
// evaluations per pixel -- then each cell is drawn as a square block, so the
// pixels are as chunky at 4K as at 1080p.
// ---------------------------------------------------------------------------
namespace {
double swirlField(double px, double py, double cw, double ch, double t, double twist,
                  double zoom, double flow, double centreX, double centreY) {
  const double s = std::min(cw, ch);
  // The field's own y runs up the screen, so the centre's does too.
  double ux = (px - centreX * cw) / s * 2.4 / zoom;
  double uy = (py - (1.0 - centreY) * ch) / s * 2.4 / zoom;
  const double r = std::sqrt(ux * ux + uy * uy);
  double a = std::atan2(uy, ux) + t * 0.40 - r * twist;
  ux = std::cos(a) * r;
  uy = std::sin(a) * r;
  for (int i = 0; i < 5; ++i) {
    const double fi = static_cast<double>(i);
    const double nx = ux + 0.40 * flow * std::sin(uy * 1.30 + t * 0.85 + fi);
    const double ny = uy + 0.40 * flow * std::cos(ux * 1.10 - t * 0.65 + fi * 1.7);
    ux = nx;
    uy = ny;
  }
  return std::sin(ux * 1.15 + uy * 0.9 + t * 0.3) * 0.62 +
         std::sin(std::sqrt(ux * ux + uy * uy) * 1.7 - t * 0.5) * 0.38;
}
}  // namespace

namespace {
// The band colours, then the crest at [bands] and the outline at [bands + 1],
// turned by the hue control. Shared by every Swirl mode.
std::array<std::array<std::uint8_t, 3>, 10> swirlPalette(const SwirlSettings& settings, int bands) {
  // Four stops dark to light, then the crest and the outline. Classic is the
  // original green, and the bands are spread evenly along the four stops, so
  // four bands of Classic are exactly the original four greens.
  static constexpr std::uint8_t kStops[kSwirlPaletteCount][6][3] = {
    {{12, 41, 12}, {23, 74, 23}, {51, 117, 42}, {84, 143, 38}, {252, 254, 31}, {7, 26, 7}},
    {{24, 4, 0}, {120, 22, 0}, {220, 92, 12}, {255, 196, 48}, {255, 250, 210}, {10, 0, 0}},
    {{2, 10, 30}, {10, 50, 110}, {40, 130, 200}, {150, 220, 255}, {240, 255, 255}, {0, 4, 15}},
    {{20, 0, 40}, {120, 0, 160}, {240, 30, 170}, {40, 240, 255}, {255, 255, 255}, {5, 0, 15}},
    {{16, 16, 16}, {72, 72, 72}, {150, 150, 150}, {230, 230, 230}, {255, 255, 255}, {0, 0, 0}},
  };
  const auto& stops = kStops[std::clamp(settings.palette, 0, kSwirlPaletteCount - 1)];
  // The band colours, then the crest at [bands] and the outline at [bands + 1].
  std::array<std::array<std::uint8_t, 3>, 10> palette {};
  for (int k = 0; k < bands; ++k) {
    const double at = static_cast<double>(k) / (bands - 1) * 3.0;
    const int lo = std::min(2, static_cast<int>(at));
    const double f = at - lo;
    for (int c = 0; c < 3; ++c) {
      palette[static_cast<std::size_t>(k)][static_cast<std::size_t>(c)] = static_cast<std::uint8_t>(
        std::lround(stops[lo][c] + (stops[lo + 1][c] - stops[lo][c]) * f));
    }
  }
  for (int c = 0; c < 3; ++c) {
    palette[static_cast<std::size_t>(bands)][static_cast<std::size_t>(c)] = stops[4][c];
    palette[static_cast<std::size_t>(bands + 1)][static_cast<std::size_t>(c)] = stops[5][c];
  }
  const double hue = std::clamp(settings.hue, 0.0, 1.0);
  // Turn six palette entries once, retaining their brightness and saturation.
  // Doing colour work per output pixel would multiply the cost at 4K.
  if (hue > 0.0 && hue < 1.0) {
    for (auto& colour : palette) {
      const double r = colour[0] / 255.0, g = colour[1] / 255.0, b = colour[2] / 255.0;
      const double hi = std::max({r, g, b}), lo = std::min({r, g, b}), delta = hi - lo;
      if (delta <= 0.0) continue;
      double h = hi == r ? (g - b) / delta : hi == g ? (b - r) / delta + 2 : (r - g) / delta + 4;
      h = std::fmod(h + hue * 6 + 6, 6);
      const double f = h - std::floor(h), p = lo;
      const double q = hi - delta * f, u = lo + delta * f;
      const double sectors[6][3] {{hi,u,p},{q,hi,p},{p,hi,u},{p,q,hi},{u,p,hi},{hi,p,q}};
      for (int c = 0; c < 3; ++c)
        colour[c] = static_cast<std::uint8_t>(std::lround(sectors[static_cast<int>(h)][c] * 255));
    }
  }
  return palette;
}

// STRATA (James 12-18, after his "favorite creation" reel, rebuilt the night
// 436 first shipped): cut-out layers in 3D, flown through. Each layer is a
// plane with a ragged four-lobed hole, its own strong colour and a black ink
// edge. The layers tilt and turn in 3D, so the holes swing into ellipses in
// perspective; the tunnel winds, so the eye sits off-centre and wanders; soft
// diagonal light bands sweep across. Twist turns each layer's cut a little
// more than the one in front (a spiral), flow is how much the layers tilt and
// the tunnel winds, zoom the size of the holes, speed the flight.
double swirlHash01(long long n, int salt) {
  std::uint32_t h = static_cast<std::uint32_t>(n * 2654435761LL + salt * 40503LL);
  h ^= h >> 15; h *= 2246822519u; h ^= h >> 13;
  return static_cast<double>(h & 0xFFFFu) / 65535.0;
}

std::array<float, 3> swirlStrongColour(std::array<std::uint8_t, 3> base, long long n) {
  // One strong colour a layer: the palette's colour, its hue nudged, its
  // saturation and brightness lifted (a grey palette stays grey).
  double r = base[0] / 255.0, g = base[1] / 255.0, b = base[2] / 255.0;
  const double hi = std::max({r, g, b}), lo = std::min({r, g, b}), delta = hi - lo;
  double h = 0.0;
  if (delta > 0.0) h = hi == r ? (g - b) / delta : hi == g ? (b - r) / delta + 2 : (r - g) / delta + 4;
  double s = hi > 0.0 ? delta / hi : 0.0;
  if (s > 0.05) s = std::max(s, 0.70 + 0.30 * swirlHash01(n, 3));
  const double v = 0.55 + 0.45 * std::max(hi, swirlHash01(n, 4));
  // Wide spread, a quarter of the layers any hue: the whole rainbow runs
  // through the tunnel, the palette only leaning it one way.
  h = swirlHash01(n, 9) < 0.25 ? swirlHash01(n, 10) * 6.0 : h + (swirlHash01(n, 2) - 0.5) * 3.0;
  h = std::fmod(h + 12.0, 6.0);
  const double f = h - std::floor(h), p = v * (1 - s), q = v * (1 - s * f), u = v * (1 - s * (1 - f));
  const double sectors[6][3] {{v, u, p}, {q, v, p}, {p, v, u}, {p, q, v}, {u, p, v}, {v, p, q}};
  const auto& c = sectors[static_cast<int>(h) % 6];
  return {static_cast<float>(c[0]), static_cast<float>(c[1]), static_cast<float>(c[2])};
}

void fillSwirlCell(DecodedFrame& frame, int cw, int ch, int cx, int cy, const std::array<float, 3>& c) {
  const int W = frame.width, H = frame.height;
  const std::uint8_t r = static_cast<std::uint8_t>(std::clamp(c[0], 0.0f, 1.0f) * 255.0f + 0.5f);
  const std::uint8_t g = static_cast<std::uint8_t>(std::clamp(c[1], 0.0f, 1.0f) * 255.0f + 0.5f);
  const std::uint8_t b = static_cast<std::uint8_t>(std::clamp(c[2], 0.0f, 1.0f) * 255.0f + 0.5f);
  for (int py = cy * H / ch; py < (cy + 1) * H / ch; ++py) {
    std::uint8_t* row = frame.pixels.data() + (static_cast<std::size_t>(py) * W) * 4u;
    for (int px = cx * W / cw; px < (cx + 1) * W / cw; ++px) {
      std::uint8_t* p = row + static_cast<std::size_t>(px) * 4u;
      p[0] = r; p[1] = g; p[2] = b; p[3] = 255;
    }
  }
}

// One moment of Strata: its layers, each tabled once, and the view's shift.
// The CPU picture and the card's plan (gpu_effects.hlsl swirlStrataMain)
// both start from it.
inline constexpr int kStrataLayers = 55, kStrataTable = 256;
struct StrataLayer {
  double c[3], n[3], e1[3], e2[3], z, rMin, rMax, rOut, inkw;
  float col[3], light;
  float radius[kStrataTable];
};
struct StrataFrame {
  std::vector<StrataLayer> layers;
  double shiftU = 0.0, shiftV = 0.0;
};
StrataFrame strataFrameFor(double t, const SwirlSettings& settings, int cw, int ch) {
  const int bands = std::clamp(settings.bands, 2, 8);
  const auto palette = swirlPalette(settings, bands);
  const double aspect = static_cast<double>(cw) / ch;
  const double flow = std::clamp(settings.flow, 0.0, 3.0), bend = 0.35 + 0.65 * std::min(flow, 2.0);
  const double zoom = std::clamp(settings.zoom, 0.25, 4.0), twist = std::clamp(settings.twist, 0.0, 4.0);
  const double eyeU = (std::clamp(settings.centreX, 0.0, 1.0) - 0.5) * 2.0 * aspect;
  const double eyeV = (0.5 - std::clamp(settings.centreY, 0.0, 1.0)) * 2.0;
  const double ink = 2.3 / ch * 2.0;   // the ink line, in screen units near the camera
  constexpr int kLayers = kStrataLayers, kTable = kStrataTable;
  constexpr double kSpacing = 0.13;
  // The tunnel's winding centre line.
  auto path = [&](double w, double& px, double& py) {
    px = bend * (0.55 * std::sin(w * 0.23) + 0.25 * std::sin(w * 0.61 + 1.3));
    py = bend * (0.40 * std::cos(w * 0.19 + 0.4) + 0.22 * std::sin(w * 0.53 + 2.1));
  };
  using Layer = StrataLayer;
  StrataFrame frame;
  std::vector<Layer>& layers = frame.layers;
  layers.reserve(kLayers);
  const double travel = t * 0.55;
  double camX = 0.0, camY = 0.0;
  path(travel, camX, camY);
  const long long first = static_cast<long long>(std::floor(travel / kSpacing)) + 1;
  for (long long id = first; id < first + kLayers; ++id) {
    const double w = static_cast<double>(id) * kSpacing, z = w - travel;
    if (z <= 0.02) continue;
    Layer L {};
    double px = 0.0, py = 0.0;
    path(w, px, py);
    L.z = z;
    L.c[0] = px - camX + eyeU * z;
    L.c[1] = py - camY + eyeV * z;
    L.c[2] = z;
    // Each layer tilts in 3D; the nearest ones less, so none turns edge-on
    // beside the camera.
    const double calm = std::clamp((z - 0.15) / 1.2, 0.0, 1.0);
    const double tiltX = calm * bend * 0.45 * std::sin(w * 0.37 + t * 0.21 + 0.9 * std::sin(w * 0.11));
    const double tiltY = calm * bend * 0.45 * std::sin(w * 0.29 - t * 0.17 + 1.7);
    double n[3] = {std::sin(tiltY) * std::cos(tiltX), std::sin(tiltX), std::cos(tiltY) * std::cos(tiltX)};
    const double nl = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    for (double& k : n) k /= nl;
    double e1[3] = {n[2], 0.0, -n[0]};   // up x n
    const double el = std::sqrt(e1[0] * e1[0] + e1[2] * e1[2]);
    e1[0] /= el; e1[2] /= el;
    const double e2[3] = {n[1] * e1[2] - n[2] * e1[1], n[2] * e1[0] - n[0] * e1[2], n[0] * e1[1] - n[1] * e1[0]};
    for (int i = 0; i < 3; ++i) { L.n[i] = n[i]; L.e1[i] = e1[i]; L.e2[i] = e2[i]; }
    // The cut: a four-lobed star, turned a little more each layer (twist),
    // with this layer's own ragged wobble, tabled once per frame.
    const double spin = twist * 0.35 * w + t * 0.08;
    L.rMin = 1e9; L.rMax = 0.0;
    // Cut with scissors: a ragged polygon of 8 to 14 corners, straight
    // edges between them, on the four-lobed star.
    const int corners = 8 + static_cast<int>(swirlHash01(id, 5) * 7.0);
    double vx[16], vy[16];
    for (int k = 0; k < corners; ++k) {
      const double phi = (k + 0.35 * (swirlHash01(id * 31 + k, 6) - 0.5)) * 6.283185307179586 / corners + spin;
      const double r = 0.62 * zoom * (1 + 0.22 * std::cos(4 * (phi - spin) + 0.6 * std::sin(w * 0.5)) +
                                      bend * 0.16 * (swirlHash01(id * 31 + k, 7) - 0.5));
      vx[k] = r * std::cos(phi); vy[k] = r * std::sin(phi);
    }
    for (int k = 0; k < kTable; ++k) {
      const double phi = k * 6.283185307179586 / kTable;
      const double dx = std::cos(phi), dy = std::sin(phi);
      double r = 0.62 * zoom;
      for (int e = 0; e < corners; ++e) {   // where this direction crosses the polygon
        const double ax = vx[e], ay = vy[e], bx = vx[(e + 1) % corners] - ax, by = vy[(e + 1) % corners] - ay;
        const double den = dx * by - dy * bx;
        if (std::fabs(den) < 1e-12) continue;
        const double along = (ax * by - ay * bx) / den, f = (ax * dy - ay * dx) / den;
        if (along > 0.0 && f >= 0.0 && f <= 1.0) { r = along; break; }
      }
      L.radius[k] = static_cast<float>(r);
      L.rMin = std::min(L.rMin, r); L.rMax = std::max(L.rMax, r);
    }
    // Each layer is a sheet, not an endless plane: past rOut it ends, so a
    // tilted sheet's far side never sweeps in from beside the camera.
    L.rOut = L.rMax + 8.0 * z + 3.0 * bend;
    L.inkw = ink * std::max(0.0, 1.0 - z / 5.5);
    const int pick = static_cast<int>(swirlHash01(id, 1) * (bands + 1)) % (bands + 1);   // the crest too, now and then
    const auto col = swirlStrongColour(palette[static_cast<std::size_t>(pick)], id);
    for (int i = 0; i < 3; ++i) L.col[i] = col[i];
    // Light from above left on the tilt, falling off with depth.
    const double lam = 0.92 + 0.25 * (n[0] * -0.35 + n[1] * 0.55 + n[2] * -0.76);
    L.light = static_cast<float>(lam * std::clamp(1.35 - z * 0.12, 0.35, 1.0));
    layers.push_back(L);
  }
  const double yaw = bend * 0.42 * std::sin(t * 0.071 + 0.8), pitch = bend * 0.26 * std::sin(t * 0.053 + 2.2);
  frame.shiftU = 1.6 * std::tan(yaw);
  frame.shiftV = 1.6 * std::tan(pitch);
  return frame;
}

void buildSwirlStrata(DecodedFrame& frame, double t, const SwirlSettings& settings) {
  const int W = frame.width, H = frame.height;
  const int cw = std::min(W, std::clamp(settings.cells, 64, 960));
  const int ch = std::clamp((H * cw + W / 2) / W, 1, H);
  const double aspect = static_cast<double>(cw) / ch;
  constexpr int kTable = kStrataTable;
  using Layer = StrataLayer;
  const StrataFrame strata = strataFrameFor(t, settings, cw, ch);
  const std::vector<Layer>& layers = strata.layers;
  const double shiftU = strata.shiftU, shiftV = strata.shiftV;
  const std::array<float, 3> inkColour {0.02f, 0.02f, 0.03f};
  deckboy::effects::detail::parallelRows(ch, cw * 400, [&](int r0, int r1) {
    for (int cy = r0; cy < r1; ++cy) {
      const double v = 1.0 - (cy + 0.5) / ch * 2.0;
      for (int cx = 0; cx < cw; ++cx) {
        const double u = (cx + 0.5) / ch * 2.0 - aspect;
        // The view is SHIFTED, not turned: the eye wanders off-centre and the
        // walls run off to one side, as in James's reel, but no ray runs
        // along a sheet. Turning the camera did that, and the edge of the
        // picture filled with flat slabs.
        const double ru = u + shiftU, rv = v + shiftV, rz = 1.0;
        const double rayLen = std::sqrt(ru * ru + rv * rv + rz * rz);
        std::array<float, 3> c {0.03f, 0.01f, 0.04f};   // the dark at the end of the tunnel
        const Layer* fallback = nullptr;
        bool found = false;
        for (const Layer& L : layers) {
          const double denom = ru * L.n[0] + rv * L.n[1] + rz * L.n[2];
          if (std::fabs(denom) < 1e-4) continue;
          const double s = (L.c[0] * L.n[0] + L.c[1] * L.n[1] + L.c[2] * L.n[2]) / denom;
          if (s <= 0.0) continue;
          const double qx = s * ru - L.c[0], qy = s * rv - L.c[1], qz = s * rz - L.c[2];
          const double lx = qx * L.e1[0] + qy * L.e1[1] + qz * L.e1[2];
          const double ly = qx * L.e2[0] + qy * L.e2[1] + qz * L.e2[2];
          const double rho = std::sqrt(lx * lx + ly * ly);
          if (rho <= L.rMin) continue;   // in the hole: look further in
          if (rho > L.rOut) {   // past the sheet's edge
            if (!fallback) fallback = &L;
            continue;
          }
          double R = L.rMax;
          // The exact edge wherever the ink OR the soft shadow beside the
          // hole needs it; using rMax beyond only the ink drew a seam, a faint
          // ring, where the shadow switched between the two.
          if (rho < L.rMax + std::max(L.inkw, 0.05) * s) {
            double at = std::atan2(ly, lx) / 6.283185307179586 * kTable;
            at -= std::floor(at / kTable) * kTable;
            const int i0 = static_cast<int>(at) % kTable;
            const double f = at - std::floor(at);
            R = L.radius[i0] + (L.radius[(i0 + 1) % kTable] - L.radius[i0]) * f;
            if (rho <= R) continue;
          }
          // A plane seen nearly edge-on is skipped, so it never stacks into
          // slivers; it still colours a corner nothing else covers.
          if (std::fabs(denom) / rayLen < 0.25) {
            if (!fallback) fallback = &L;
            continue;
          }
          if (rho - R < L.inkw * s) {
            c = inkColour;
          } else {
            const double shade = 0.78 + 0.22 * std::min(1.0, (rho - R) / (0.05 * s + 1e-6));
            const double shaft = std::max(0.0, std::sin((u * 1.3 + v) * 2.2 + t * 0.35));
            const float k = static_cast<float>(L.light * shade * (0.93 + 0.12 * shaft * shaft));
            c = {L.col[0] * k, L.col[1] * k, L.col[2] * k};
          }
          found = true;
          break;
        }
        if (!found && fallback) c = {fallback->col[0] * fallback->light, fallback->col[1] * fallback->light, fallback->col[2] * fallback->light};
        fillSwirlCell(frame, cw, ch, cx, cy, c);
      }
    }
  });
}

// PAINT (James 12-18: "one was meant to be this", with a liquid-paint shader
// he liked): thick marbled colour twisting into the eye. Our own maths: the
// plane is spun harder near the eye (twist), then warped a few times by slow
// sine currents (flow), and the result is laid in the palette's colours with
// soft edges between them and a wet sheen. Zoom sizes the marbling, speed the
// currents.
void buildSwirlPaint(DecodedFrame& frame, double t, const SwirlSettings& settings) {
  const int W = frame.width, H = frame.height;
  const int cw = std::min(W, std::clamp(settings.cells, 64, 960));
  const int ch = std::clamp((H * cw + W / 2) / W, 1, H);
  const int bands = std::clamp(settings.bands, 2, 8);
  const auto palette = swirlPalette(settings, bands);
  const double s = std::min(cw, ch);
  const double zoom = std::clamp(settings.zoom, 0.25, 4.0), twist = std::clamp(settings.twist, 0.0, 4.0);
  const double flow = std::clamp(settings.flow, 0.0, 3.0);
  const double ox = std::clamp(settings.centreX, 0.0, 1.0) * cw, oy = std::clamp(settings.centreY, 0.0, 1.0) * ch;
  deckboy::effects::detail::parallelRows(ch, cw * 30, [&](int r0, int r1) {
    for (int cy = r0; cy < r1; ++cy) {
      for (int cx = 0; cx < cw; ++cx) {
        double x = (cx + 0.5 - ox) / s * 2.0 / zoom, y = (cy + 0.5 - oy) / s * 2.0 / zoom;
        const double r = std::sqrt(x * x + y * y);
        const double a = std::atan2(y, x) + twist * 1.4 / (r + 0.35) + t * 0.12;
        x = r * std::cos(a) * 3.2;
        y = r * std::sin(a) * 3.2;
        for (int i = 0; i < 4; ++i) {
          x += 0.55 * flow * std::sin(y * 1.27 + t * 0.43 + i * 1.71);
          y += 0.55 * flow * std::cos(x * 1.09 - t * 0.37 + i * 2.29);
        }
        double level = (std::sin(x * 0.83 + y * 0.61) * 0.5 + 0.5) * bands + 0.35 * std::sin(r * 3.0 - t * 0.2);
        level = std::fmod(level + bands * 4.0, static_cast<double>(bands));
        const int k0 = static_cast<int>(level) % bands, k1 = (k0 + 1) % bands;
        double f = level - std::floor(level);
        f = f < 0.8 ? 0.0 : (f - 0.8) / 0.2;   // mostly flat paint, a soft run into the next colour
        f = f * f * (3 - 2 * f);
        const auto& p0 = palette[static_cast<std::size_t>(k0)];
        const auto& p1 = palette[static_cast<std::size_t>(k1)];
        const double sheen = std::pow(std::max(0.0, std::sin(x * 0.9 - y * 0.7 + t * 0.3)), 14.0) * 0.35;
        std::array<float, 3> c;
        for (int i = 0; i < 3; ++i) {
          const double base = (p0[i] + (p1[i] - p0[i]) * f) / 255.0;
          c[i] = static_cast<float>(base + (1.0 - base) * sheen);
        }
        fillSwirlCell(frame, cw, ch, cx, cy, c);
      }
    }
  });
}

// ECHO (James 12-21, after his spiral clip): a feedback trail into the eye.
// A ragged ring of colour is laid down many times a second, and every copy
// already laid shrinks toward the eye and turns a little, as a camera pointed
// at its own monitor does. The copies sweep into smooth spiral sheets, each
// copy's inside edge a fine lit line across the sheet; a sheet casts a shadow
// on the ones behind it and the deeper ones darken, so the eye reads as a
// tunnel. It keeps no frames: each pixel traces back to the copies that land
// on it, newest first, so a seek or a second output draws the same picture.
// Flow brings in a second and third eye now and then, which fold the bands
// round themselves in marbled curls; twist sets how far each copy turns, zoom
// the size of the ring, speed the fall.
//
// THE CARD DRAWS IT TOO (gpu_effects.hlsl swirlEchoMain, .metal the same,
// MediaEngine::planGpuSource). Everything a frame works out once is in
// EchoMoment, from echoMomentFor, which both use; a copy's cut at an angle is
// echoStampAt and its colour echoCopyColour, which the kernels repeat step for
// step. The CPU tables the cut at kEchoTable angles and the kernel works out
// the same two table entries and blends them the same way, so the two agree.
inline constexpr int kEchoCopies = 96, kEchoTable = 512;
inline constexpr double kEchoRate = 33.0;      // copies laid per unit of the swirl's clock
inline constexpr double kEchoShrink = 0.030;   // log radius each copy falls toward the eye
// Every copy's cut lies inside these, in its own log radius (the sums of the
// largest swings in echoStampAt), so a cell skips the copies that cannot reach it.
inline constexpr double kEchoBandLo = 0.40, kEchoBandHi = 1.27;
inline constexpr double kEchoTwoPi = 6.283185307179586;

struct EchoMoment {
  long long newest = 0;   // the newest copy's number
  double frac = 0.0;      // how far it has fallen since it was laid, in copies
  double turn = 0.0;      // radians each copy turns: how tightly the arms wind
  double zoom = 1.0, eyeU = 0.0, eyeV = 0.0;
  double marble = 0.0;    // the flowing warp's size
  double spin = 0.0;      // the whole picture's turn, 0-2 pi
  double phaseA = 0.0, phaseB = 0.0;   // the warp's two phases, 0-2 pi
  double hueDrift = 0.0;  // sixths of the wheel, 0-6
  double eye[2][4] = {};  // the other eyes: x, y, strength 0-1, which way round
  int bands = 4;
  float palette[8][3] = {};   // the bands' colours, 0-255
};

inline EchoMoment echoMomentFor(double t, const SwirlSettings& settings, int cw, int ch) {
  EchoMoment m;
  const double aspect = static_cast<double>(cw) / ch;
  const double twist = std::clamp(settings.twist, 0.0, 4.0), flow = std::clamp(settings.flow, 0.0, 3.0);
  const double f = t * kEchoRate;
  m.newest = static_cast<long long>(std::floor(f));
  m.frac = f - std::floor(f);
  m.turn = kEchoShrink * (0.30 + 0.90 * twist);
  m.zoom = std::clamp(settings.zoom, 0.25, 4.0);
  m.eyeU = (std::clamp(settings.centreX, 0.0, 1.0) - 0.5) * 2.0 * aspect;
  m.eyeV = (0.5 - std::clamp(settings.centreY, 0.0, 1.0)) * 2.0;
  auto wrap = [](double v, double period) { return v - std::floor(v / period) * period; };
  m.spin = wrap(t * 2.4, kEchoTwoPi);   // the whole picture turns, as the clip's does
  m.phaseA = wrap(t * 0.37, kEchoTwoPi);
  m.phaseB = wrap(t * 0.29, kEchoTwoPi);
  m.hueDrift = wrap((t - 40.0) * 0.07, 6.0);   // a turn in about 95 s, from the palette as set
  // FLOW: now and then a second and a third eye fade in beside the first,
  // each on a slow orbit; their strength rises and falls, so nothing jumps.
  auto eyeAt = [&](double* e, double phase, double speed, double orbit, double ang, double dir) {
    const double bump = std::pow(std::max(0.0, std::sin(t * speed + phase)), 2.0);
    e[0] = orbit * std::cos(ang);
    e[1] = orbit * std::sin(ang);
    e[2] = bump * std::min(flow, 1.0);
    e[3] = dir;
  };
  eyeAt(m.eye[0], 2.99, 0.090, 0.80 + 0.15 * std::sin(t * 0.21), t * 0.11, 1.0);
  eyeAt(m.eye[1], 3.74, 0.071, 0.70 + 0.15 * std::sin(t * 0.17 + 1.0), t * -0.09 + 2.5, -1.0);
  m.marble = 0.12 * flow + 0.08 * (m.eye[0][2] + m.eye[1][2]);
  m.bands = std::clamp(settings.bands, 2, 8);
  const auto palette = swirlPalette(settings, m.bands);
  for (int k = 0; k < m.bands; ++k)
    for (int c = 0; c < 3; ++c) m.palette[k][c] = palette[static_cast<std::size_t>(k)][static_cast<std::size_t>(c)];
  return m;
}

// One copy's cut at angle a: the log radius it starts at (lo) and ends at
// (hi), how lit it is there (body, the band's rounded light), and how far
// inside its cloth the angle is (open, about in radians: below 0 is a gap the
// black shows through), so an edge can be drawn soft. The kernels repeat
// this line for line, in float.
inline void echoStampAt(double tau, double a, double& lo, double& hi, double& body, double& open) {
  const double mid = 0.70078 + 0.18 * std::sin(tau * 0.71 + 0.4) + 0.08 * std::sin(tau * 1.9);   // log 2.0
  const double thick = 0.16 + 0.08 * std::sin(tau * 0.53 + 2.0);
  const double gate = -0.66 + 0.18 * std::sin(tau * 0.37 + 1.3);
  const double g = 0.55 * std::cos(5 * a + tau * 0.90) + 0.35 * std::cos(3 * a - tau * 1.30 + 1.1) +
                   0.25 * std::cos(2 * a - tau * 0.43 - 0.7);
  // The ring is laid in beats, not all the time, so wide bands fall into the
  // eye with black between them; slanted by the angle, they wind.
  const double beat = std::sin(tau * 9.0 + 0.5 * std::cos(2 * a + tau * 0.8) + 0.3 * std::sin(3 * a - tau * 0.5));
  open = std::min((g - gate) / 4.3, (beat + 0.80) / 1.3);
  // Torn edges: a fine zigzag along the cut, the same from one copy to the
  // next but sliding slowly, so the rims stack into parallel lines.
  const double x1 = a * (38.0 / kEchoTwoPi) + tau * 0.06, x2 = a * (41.0 / kEchoTwoPi) - tau * 0.17;
  const double tooth1 = std::fabs(x1 - std::floor(x1) - 0.5) * 2.0 - 0.5;
  const double tooth2 = std::fabs(x2 - std::floor(x2) - 0.5) * 2.0 - 0.5;
  // A narrow ring: only the newest copy shows whole, so the outside is a
  // torn rim and not a flat field; the arms are the copies inside it.
  lo = mid + 0.007 * tooth1 + 0.030 * std::sin(a * 9.0 + tau * 0.5);
  hi = mid + thick * (0.35 + 0.65 * std::clamp((g - gate) * 2.5, 0.0, 1.0)) + 0.012 * tooth2 + 0.040 * std::sin(a * 7.0 - tau * 0.4);
  // Each band is lit in its middle, darker toward its edges, with a gloss
  // along its crest, so the arms read as rounded, shining tubes.
  body = std::sqrt(std::clamp((beat + 0.80) / 1.80, 0.0, 1.0));
}

// One copy's colour, 0-1. It walks through the palette copy by copy, so an
// arm runs from one colour to the next along its length, swings warm now and
// then (orange through purple, as in the clip), is lifted to a strong colour
// and turned slowly round the wheel.
inline std::array<double, 3> echoCopyColour(const EchoMoment& m, double tau) {
  double at = std::fmod(tau * 2.4, static_cast<double>(m.bands));
  if (at < 0) at += m.bands;
  const int k0 = static_cast<int>(at) % m.bands, k1 = (k0 + 1) % m.bands;
  double fr = at - std::floor(at);
  fr = fr * fr * (3 - 2 * fr);
  double base[3];
  for (int c = 0; c < 3; ++c)
    base[c] = std::floor(m.palette[k0][c] + (m.palette[k1][c] - m.palette[k0][c]) * fr + 0.5) / 255.0;
  const double seam = std::pow(std::max(0.0, std::sin(tau * 0.9 + 2.0 * std::sin(tau * 0.31))), 6.0);
  const double r = base[0], g = base[1], b = base[2];
  const double hiC = std::max({r, g, b}), loC = std::min({r, g, b}), delta = hiC - loC;
  double h = 0.0;
  if (delta > 0.0) h = hiC == r ? (g - b) / delta : hiC == g ? (b - r) / delta + 2 : (r - g) / delta + 4;
  double s = hiC > 0.0 ? delta / hiC : 0.0;
  if (s > 0.05) {
    s = std::max(s, 0.90) * (0.93 + 0.07 * std::sin(tau * 1.7 + 0.5));   // strong, as the clip's neon
    h += m.hueDrift + 1.2 * seam;
  }
  const double v = 0.74 + 0.26 * std::max(hiC, 0.5 + 0.5 * std::sin(tau * 0.9));
  h = std::fmod(std::fmod(h, 6.0) + 6.0, 6.0);
  const double fh = h - std::floor(h), p = v * (1 - s), q = v * (1 - s * fh), u = v * (1 - s * (1 - fh));
  const int sector = static_cast<int>(h) % 6;
  if (sector == 0) return {v, u, p};
  if (sector == 1) return {q, v, p};
  if (sector == 2) return {p, v, u};
  if (sector == 3) return {p, q, v};
  if (sector == 4) return {u, p, v};
  return {v, p, q};
}

// One copy where a pixel's ray meets it: its cut there, blended between the
// table's two angles, its colour and how far it has faded.
struct EchoCut {
  float lo = 0.0f, hi = 0.0f, body = 0.0f, open = 0.0f;
  float col[3] = {};
  float fade = 1.0f;
};

// How lit a copy still is at an age (in copies): a little less with every
// copy, so the tunnel deepens, and to black over the last of them.
inline float echoFadeAt(float age) {
  return std::clamp((static_cast<float>(kEchoCopies) - age) / 36.0f, 0.0f, 1.0f) * (0.62f + 0.38f * std::exp(-age / 30.0f));
}

// The trail between two copies next to each other, as a pixel sees it: how
// far inside the cloth the pixel is (in log radius, from the cut's inside
// edge, its outside edge and its gaps) runs straight from one copy to the
// next, so the copies sweep into one smooth sheet with no steps. peak is the
// deepest the pixel gets on the way and at where along it (0 the newer copy,
// 1 the older) the sheet first covers it, or its deepest point if it never does.
inline void echoSweep(const float a[3], const float b[3], float& peak, float& at) {
  auto deepest = [&](float s) {
    return std::min({a[0] + (b[0] - a[0]) * s, a[1] + (b[1] - a[1]) * s, a[2] + (b[2] - a[2]) * s});
  };
  peak = std::min({a[0], a[1], a[2]});
  at = 0.0f;
  const float end = std::min({b[0], b[1], b[2]});
  if (end > peak) {
    peak = end;
    at = 1.0f;
  }
  for (int i = 0; i < 3; ++i)
    for (int j = i + 1; j < 3; ++j) {
      const float slope = (b[i] - a[i]) - (b[j] - a[j]);
      if (std::fabs(slope) < 1e-9f) continue;
      const float s = (a[j] - a[i]) / slope;
      if (s > 0.0f && s < 1.0f) {
        const float d = deepest(s);
        if (d > peak) {
          peak = d;
          at = s;
        }
      }
    }
  if (peak > 0.0f) {
    float front = 0.0f;
    for (int i = 0; i < 3; ++i)
      if (a[i] <= 0.0f && b[i] > a[i]) front = std::max(front, -a[i] / (b[i] - a[i]));
    at = front;
  }
}

// One pixel at (u, v) (half the height is 1): the trail of copies that lands
// on it, newest in front. cutAt(k, tableAngle, blend) gives copy k's cut, and
// cutAt(-1, ...) the ring being laid this moment, the trail's front edge.
// Between copies the trail sweeps smoothly (echoSweep), so its edges are soft
// curves a pixel wide; each copy's inside edge is a fine lit line across it,
// a sheet that hangs over another casts a shadow onto it, and copies darken
// as they fall away into the eye. In float, as the kernels work it out
// (gpu_effects.hlsl swirlEchoMain repeats this line for line).
template <typename CutAt>
void echoPixel(const EchoMoment& m, float u, float v, int H, CutAt cutAt, float rgb[3]) {
  const float zoom = static_cast<float>(m.zoom), marble = static_cast<float>(m.marble);
  float zx = (u - static_cast<float>(m.eyeU)) / zoom, zy = (v - static_cast<float>(m.eyeV)) / zoom;
  if (marble > 0.0f) {
    const float wx = zx + marble * std::sin(zy * 2.3f + static_cast<float>(m.phaseA));
    zy += marble * std::cos(zx * 1.9f - static_cast<float>(m.phaseB));
    zx = wx;
  }
  // The other eyes: a twist round each, harder toward its middle, then the
  // log radius sinks toward it, half of log(r / (r + 0.4)), which is 0 far
  // off and when it fades out.
  float sink = 0.0f, steep = 0.0f;
  for (const auto& e : m.eye) {
    const float ex = static_cast<float>(e[0]), ey = static_cast<float>(e[1]);
    const float come = static_cast<float>(e[2]), dir = static_cast<float>(e[3]);
    if (come <= 1e-4f) continue;
    const float dx = zx - ex, dy = zy - ey;
    const float r = std::sqrt(dx * dx + dy * dy);
    const float ang = dir * come * 2.4f * std::exp(-r * r / 0.25f) / (0.22f + r);
    const float ca = std::cos(ang), sa = std::sin(ang);
    zx = ex + dx * ca - dy * sa;
    zy = ey + dx * sa + dy * ca;
    sink += 0.5f * come * std::log(std::max(1e-12f, r / (r + 0.40f)));
    steep += 0.5f * come * (1.0f / std::max(1e-6f, r) - 1.0f / (r + 0.40f));
  }
  const float rz = std::sqrt(zx * zx + zy * zy);
  if (!(rz > 1e-9f) || sink < -27.0f) return;
  const float U0 = std::log(rz) + sink;
  const float A0 = std::atan2(zy, zx) + static_cast<float>(m.spin);
  // A pixel's size in log radius (and in angle: the map keeps shapes), the
  // width of every soft edge.
  const float pix = std::max(1e-6f, (1.0f / rz + steep) * 2.0f / (static_cast<float>(H) * zoom));
  // The lines are drawn while they are a few pixels apart, and fade into the
  // band's own colour as they crowd toward the eye.
  const float shrink = static_cast<float>(kEchoShrink), frac = static_cast<float>(m.frac);
  const float turn = static_cast<float>(m.turn), perTurn = static_cast<float>(kEchoTable / kEchoTwoPi);
  const float rimShow = std::clamp((shrink / pix - 2.0f) / 3.0f, 0.0f, 1.0f);
  auto sample = [&](int k, EchoCut& c, float d[3]) {
    const float age = k < 0 ? 0.0f : frac + static_cast<float>(k);
    const float uu = U0 + age * shrink;
    float at = (A0 + age * turn) * perTurn;
    at -= std::floor(at / static_cast<float>(kEchoTable)) * static_cast<float>(kEchoTable);
    c = cutAt(k, at, at - std::floor(at));
    d[0] = uu - c.lo;
    d[1] = c.hi - uu;
    d[2] = c.open;
    return uu;
  };
  // The first stretch of trail that can reach the pixel: before it, every
  // copy is still too big; near the eye, past the last copy, there is none.
  const float first = std::ceil((static_cast<float>(kEchoBandLo) - U0 - pix) / shrink - frac);
  if (first >= static_cast<float>(kEchoCopies)) return;
  int k = std::max(0, static_cast<int>(first));
  EchoCut ca, cb;
  float da[3], db[3];
  float uuA = sample(k - 1, ca, da);
  float cover = 0.0f, miss = 1e9f, lastNear = -1e9f, nearBefore = -1e9f;
  bool inRun = false;
  float runBest = 0.0f, runCol[3] = {0.0f, 0.0f, 0.0f};
  auto lay = [&](float alpha) {
    const float w = (1.0f - cover) * alpha;
    for (int i = 0; i < 3; ++i) rgb[i] += w * runCol[i];
    cover += w;
  };
  for (; k < kEchoCopies; ++k) {
    if (uuA > static_cast<float>(kEchoBandHi) + pix) break;
    sample(k, cb, db);
    float peak = 0.0f, s = 0.0f;
    echoSweep(da, db, peak, s);
    if (peak > -0.5f * pix) {
      if (!inRun) {
        // The sheet starts here: its colour where it first covers the pixel.
        inRun = true;
        runBest = peak;
        const float body = ca.body + (cb.body - ca.body) * s;
        const float fade = ca.fade + (cb.fade - ca.fade) * s;
        const float glow = std::clamp((body - 0.80f) / 0.20f, 0.0f, 1.0f);
        const float gloss = 0.24f * glow * glow * fade;
        // Toward a band's dark edges the colour deepens instead of greying.
        const float deepen = 1.0f + 0.8f * (1.0f - body);
        const float shade = (0.74f + 0.26f * body) * fade;
        // A sheet that hangs just in front casts its shadow here.
        const float shadow = 1.0f - 0.72f * std::exp(-miss / 0.05f);
        // The copies' inside edges: a lit line where this pixel is within a
        // pixel of either copy's edge.
        const float edge = std::min(std::fabs(da[0]), std::fabs(db[0]));
        const float rim = 0.30f * rimShow * fade * std::clamp(1.0f - edge / (0.9f * pix), 0.0f, 1.0f);
        for (int i = 0; i < 3; ++i) {
          const float col = ca.col[i] + (cb.col[i] - ca.col[i]) * s;
          float e = std::pow(col, deepen) * shade * shadow;
          e += (1.0f - e) * gloss;
          e += (1.0f - e) * rim;
          runCol[i] = e;
        }
      } else {
        runBest = std::max(runBest, peak);
      }
      if (runBest >= 0.5f * pix) {
        lay(1.0f);
        break;
      }
    } else {
      if (inRun) {
        lay(std::clamp(runBest / pix + 0.5f, 0.0f, 1.0f));
        inRun = false;
        lastNear = nearBefore = -1e9f;
        if (cover > 0.996f) break;
      }
      // How near this stretch of trail comes to covering the pixel, through
      // its inside edge or a gap (not its outside edge). Where a sheet comes
      // near and turns away again it hangs in front of whatever lies behind,
      // and casts its shadow there; the sheet the pixel is about to meet
      // only comes nearer, so it casts none on itself.
      const float near0 = std::min(da[0], da[2]), near1 = std::min(db[0], db[2]);
      float nearest = std::max(near0, near1);
      const float slope = (db[0] - da[0]) - (db[2] - da[2]);
      if (std::fabs(slope) > 1e-9f) {
        const float x = (da[2] - da[0]) / slope;
        if (x > 0.0f && x < 1.0f) nearest = std::max(nearest, da[0] + (db[0] - da[0]) * x);
      }
      if (nearest < lastNear && lastNear >= nearBefore && lastNear < 0.0f) miss = std::min(miss, -lastNear);
      nearBefore = lastNear;
      lastNear = nearest;
    }
    ca = cb;
    for (int i = 0; i < 3; ++i) da[i] = db[i];
    uuA = U0 + (frac + static_cast<float>(k)) * shrink;
  }
  if (inRun && cover < 1.0f) lay(std::clamp(runBest / pix + 0.5f, 0.0f, 1.0f));
}

// Echo is drawn per pixel, edges soft: unlike the other modes its picture is
// not made of cells, so pixels does not apply. The card draws it at the
// output's full size; here, above kEchoCpuWidth it is drawn at that width and
// stretched smoothly, since every pixel here costs what a cell of the other
// modes costs many times over.
inline constexpr int kEchoCpuWidth = 960;
void buildSwirlEchoAt(DecodedFrame& frame, double t, const SwirlSettings& settings);
void buildSwirlEcho(DecodedFrame& frame, double t, const SwirlSettings& settings) {
  if (frame.width <= kEchoCpuWidth) {
    buildSwirlEchoAt(frame, t, settings);
    return;
  }
  DecodedFrame small;
  small.width = kEchoCpuWidth;
  small.height = std::max(1, static_cast<int>(std::lround(static_cast<double>(frame.height) * kEchoCpuWidth / frame.width)));
  small.format = FramePixelFormat::RGBA32;
  small.pixels.resize(static_cast<std::size_t>(small.width) * small.height * 4u);
  buildSwirlEchoAt(small, t, settings);
  const int W = frame.width, H = frame.height, sw = small.width, sh = small.height;
  deckboy::effects::detail::parallelRows(H, W * 8, [&](int r0, int r1) {
    for (int y = r0; y < r1; ++y) {
      const float fy = std::clamp((static_cast<float>(y) + 0.5f) * sh / H - 0.5f, 0.0f, static_cast<float>(sh - 1));
      const int y0 = static_cast<int>(fy), y1 = std::min(y0 + 1, sh - 1);
      const float ty = fy - static_cast<float>(y0);
      std::uint8_t* out = frame.pixels.data() + static_cast<std::size_t>(y) * W * 4u;
      for (int x = 0; x < W; ++x) {
        const float fx = std::clamp((static_cast<float>(x) + 0.5f) * sw / W - 0.5f, 0.0f, static_cast<float>(sw - 1));
        const int x0 = static_cast<int>(fx), x1 = std::min(x0 + 1, sw - 1);
        const float tx = fx - static_cast<float>(x0);
        const std::uint8_t* a = small.pixels.data() + (static_cast<std::size_t>(y0) * sw + x0) * 4u;
        const std::uint8_t* b = small.pixels.data() + (static_cast<std::size_t>(y0) * sw + x1) * 4u;
        const std::uint8_t* c = small.pixels.data() + (static_cast<std::size_t>(y1) * sw + x0) * 4u;
        const std::uint8_t* d = small.pixels.data() + (static_cast<std::size_t>(y1) * sw + x1) * 4u;
        for (int i = 0; i < 3; ++i) {
          const float top = a[i] + (b[i] - a[i]) * tx, bottom = c[i] + (d[i] - c[i]) * tx;
          out[x * 4 + i] = static_cast<std::uint8_t>(top + (bottom - top) * ty + 0.5f);
        }
        out[x * 4 + 3] = 255;
      }
    }
  });
}

void buildSwirlEchoAt(DecodedFrame& frame, double t, const SwirlSettings& settings) {
  const int W = frame.width, H = frame.height;
  const float aspect = static_cast<float>(W) / static_cast<float>(H);
  const EchoMoment m = echoMomentFor(t, settings, W, H);
  struct Copy {
    float lo[kEchoTable], hi[kEchoTable], body[kEchoTable], open[kEchoTable];
    float col[3];
    float fade;
  };
  // copies[0] is the ring being laid this moment, the trail's front edge;
  // copies[k + 1] is copy k.
  std::vector<Copy> copies(kEchoCopies + 1);
  deckboy::effects::detail::parallelRows(kEchoCopies + 1, kEchoTable * 400, [&](int j0, int j1) {
  for (int j = j0; j < j1; ++j) {
    const int k = j - 1;
    // In float, as the card works it out, so both cut the same copy.
    const float tauF = k < 0 ? (static_cast<float>(m.newest) + static_cast<float>(m.frac)) / static_cast<float>(kEchoRate)
                             : static_cast<float>(m.newest - k) / static_cast<float>(kEchoRate);
    const double tau = tauF;
    Copy& C = copies[static_cast<std::size_t>(j)];
    for (int i = 0; i < kEchoTable; ++i) {
      double lo = 0.0, hi = 0.0, body = 0.0, open = 0.0;
      echoStampAt(tau, i * kEchoTwoPi / kEchoTable, lo, hi, body, open);
      C.lo[i] = static_cast<float>(lo);
      C.hi[i] = static_cast<float>(hi);
      C.body[i] = static_cast<float>(body);
      C.open[i] = static_cast<float>(open);
    }
    const auto col = echoCopyColour(m, tau);
    for (int c = 0; c < 3; ++c) C.col[c] = static_cast<float>(col[static_cast<std::size_t>(c)]);
    C.fade = echoFadeAt(k < 0 ? 0.0f : static_cast<float>(m.frac) + static_cast<float>(k));
  }
  });
  deckboy::effects::detail::parallelRows(H, W * 40, [&](int r0, int r1) {
    for (int py = r0; py < r1; ++py) {
      std::uint8_t* row = frame.pixels.data() + static_cast<std::size_t>(py) * W * 4u;
      const float v = 1.0f - (static_cast<float>(py) + 0.5f) / static_cast<float>(H) * 2.0f;
      for (int px = 0; px < W; ++px) {
        const float u = (static_cast<float>(px) + 0.5f) / static_cast<float>(H) * 2.0f - aspect;
        float rgb[3] = {0.0f, 0.0f, 0.0f};
        echoPixel(m, u, v, H, [&](int k, float at, float fa) {
          const Copy& C = copies[static_cast<std::size_t>(k + 1)];
          const int i0 = static_cast<int>(at) % kEchoTable, i1 = (i0 + 1) % kEchoTable;
          EchoCut cut;
          cut.lo = C.lo[i0] + (C.lo[i1] - C.lo[i0]) * fa;
          cut.hi = C.hi[i0] + (C.hi[i1] - C.hi[i0]) * fa;
          cut.body = C.body[i0] + (C.body[i1] - C.body[i0]) * fa;
          cut.open = C.open[i0] + (C.open[i1] - C.open[i0]) * fa;
          for (int c = 0; c < 3; ++c) cut.col[c] = C.col[c];
          cut.fade = C.fade;
          return cut;
        }, rgb);
        std::uint8_t* q = row + static_cast<std::size_t>(px) * 4u;
        for (int c = 0; c < 3; ++c) q[c] = static_cast<std::uint8_t>(std::clamp(rgb[c], 0.0f, 1.0f) * 255.0f + 0.5f);
        q[3] = 255;
      }
    }
  });
}
}  // namespace

void buildSwirl(DecodedFrame& frame, double seconds, const SwirlSettings& settings) {
  const int W = frame.width, H = frame.height;
  if (W <= 0 || H <= 0) return;
  frame.format = FramePixelFormat::RGBA32;
  frame.pixels.resize(static_cast<std::size_t>(W) * static_cast<std::size_t>(H) * 4u);
  // A fixed field grid keeps both the look and the work independent of the
  // output raster, including widths that are not multiples of the cell count.
  const int cw = std::min(W, std::clamp(settings.cells, 64, 960));
  const int ch = std::clamp((H * cw + W / 2) / W, 1, H);
  // A little slower than real time, and well into the motion from the start.
  // Negative speed runs the field backwards from the same starting point.
  const double t = seconds * 0.9 * std::clamp(settings.speed, -3.0, 3.0) + 40.0;
  if (settings.mode >= 1 && settings.mode <= 3) {
    if (settings.mode == 1) buildSwirlStrata(frame, t, settings);
    else if (settings.mode == 2) buildSwirlPaint(frame, t, settings);
    else buildSwirlEcho(frame, t, settings);
    return;
  }
  const double twist = std::clamp(settings.twist, 0.0, 4.0);
  const double zoom = std::clamp(settings.zoom, 0.25, 4.0);
  const double flow = std::clamp(settings.flow, 0.0, 3.0);
  const double centreX = std::clamp(settings.centreX, 0.0, 1.0);
  const double centreY = std::clamp(settings.centreY, 0.0, 1.0);
  const int bands = std::clamp(settings.bands, 2, 8);
  // One field value per cell, plus a column and a row more for the outline.
  std::vector<double> field(static_cast<std::size_t>((cw + 1) * (ch + 1)));
  // TELL parallelRows THE REAL WORK. It runs on one thread below 120,000
  // units, and a cell is ~23 trig calls, not one: at the example show's 320
  // cells the bare grid (58k) fell under that line, and a Swirl on a 4K screen
  // played at 36 fps where 480 cells (130k, threaded) played at 60.
  deckboy::effects::detail::parallelRows(ch + 1, (cw + 1) * 16, [&](int r0, int r1) {
    for (int y = r0; y < r1; ++y) {
      for (int x = 0; x <= cw; ++x) {
        // The shader's y runs up the screen; ours runs down.
        field[static_cast<std::size_t>(y * (cw + 1) + x)] =
          swirlField(x + 0.5, (ch - 1 - y) + 0.5, cw, ch, t, twist, zoom, flow, centreX, centreY);
      }
    }
  });
  auto band = [bands](double v) {
    return std::clamp(static_cast<int>(std::floor((v * 0.5 + 0.5) * bands)), 0, bands - 1);
  };
  const auto palette = swirlPalette(settings, bands);
  // Each row of cells fills H / ch whole output rows.
  deckboy::effects::detail::parallelRows(ch, W * std::max(1, H / ch), [&](int r0, int r1) {
    for (int cy = r0; cy < r1; ++cy) {
      for (int cx = 0; cx < cw; ++cx) {
        const double v = field[static_cast<std::size_t>(cy * (cw + 1) + cx)];
        const int b = band(v);
        const bool edge =
          band(field[static_cast<std::size_t>(cy * (cw + 1) + cx + 1)]) != b ||
          band(field[static_cast<std::size_t>((cy + 1) * (cw + 1) + cx)]) != b;
        const auto& c = palette[static_cast<std::size_t>(edge ? bands + 1 : (v > 0.965 ? bands : b))];
        for (int py = cy * H / ch; py < (cy + 1) * H / ch; ++py) {
          std::uint8_t* row = frame.pixels.data() + (static_cast<std::size_t>(py) * W) * 4u;
          for (int px = cx * W / cw; px < (cx + 1) * W / cw; ++px) {
            std::uint8_t* p = row + static_cast<std::size_t>(px) * 4u;
            p[0] = c[0];
            p[1] = c[1];
            p[2] = c[2];
            p[3] = 255;
          }
        }
      }
    }
  });
}

// ---------------------------------------------------------------------------
// buildMoireField - a phase field folded through a rainbow-and-grey ramp.
//
// James's references are interference pictures: fine rainbow bands with grey
// zebra stripes, so fine that they beat against the pixel grid and throw up
// rings and crosses of their own. Six shapes, ported from the approved
// prototype (designs, 2026-10-16), each a smooth field F(u, v, t):
//
//     phase = F * density * rasterGain + scroll(t)
//
// and the colour is a function of the phase alone, so it is one table.
//
// THE FIELD IS SMOOTH; ONLY THE PHASE IS FINE. Every shape's F varies over a
// good fraction of the screen -- it is the density multiplier that makes the
// bands a pixel or two wide. So F is evaluated on a grid every kMoireStep
// pixels and interpolated per pixel, which is exact along each grid line for
// the quadratic shapes and within a few hundredths of a band for the others at
// their default density: trig per pixel at 4K was the frame budget several
// times over.
//
// rasterGain = min(W, H) / 540 keeps the band WIDTH IN PIXELS what the
// prototype's was at 540 px, so the beating looks the same on any raster:
// a bigger screen shows more bands, not fatter ones.
// ---------------------------------------------------------------------------
namespace {
constexpr int kMoireStep = 4;

// The speed control may be on an oscillator, so the field's time is
// INTEGRATED, not seconds * rate -- a rate that moved under a fixed clock
// would jump the whole picture each frame. One integrator per cue; the output
// and the preview call with the same cue clock, and a call that does not move
// it forward adds nothing.
double moireFieldTime(const std::string& cueId, double animTime, double rate) {
  struct Clock { double last = 0.0; double t = 0.0; };
  static std::mutex mutex;
  static std::map<std::string, Clock> clocks;
  std::lock_guard<std::mutex> lock(mutex);
  if (clocks.size() > 64) clocks.clear();
  auto [it, fresh] = clocks.try_emplace(cueId);
  Clock& c = it->second;
  // A fresh cue, a restart or a scrub: start from where the clock says.
  if (fresh || animTime < c.last - 0.25 || animTime > c.last + 2.0) {
    c.t = animTime * rate;
    c.last = animTime;
  } else if (animTime > c.last) {
    c.t += (animTime - c.last) * rate;
    c.last = animTime;
  }
  return c.t;
}

std::array<std::uint8_t, 3> moireHueRgb(double h6) {
  // h6 in 0-6 round the wheel, full saturation (the prototype's ramp).
  const double r = std::clamp(std::fabs(h6 - 3.0) - 1.0, 0.0, 1.0);
  const double g = std::clamp(2.0 - std::fabs(h6 - 2.0), 0.0, 1.0);
  const double b = std::clamp(2.0 - std::fabs(h6 - 4.0), 0.0, 1.0);
  return {static_cast<std::uint8_t>(std::lround(r * 255)), static_cast<std::uint8_t>(std::lround(g * 255)),
          static_cast<std::uint8_t>(std::lround(b * 255))};
}

std::array<std::uint8_t, 3> moireTurnHue(std::uint32_t rgb, double turn) {
  double r = ((rgb >> 16) & 255) / 255.0, g = ((rgb >> 8) & 255) / 255.0, b = (rgb & 255) / 255.0;
  const double hi = std::max({r, g, b}), lo = std::min({r, g, b}), delta = hi - lo;
  if (delta > 0.0 && turn > 0.0) {
    double h = hi == r ? (g - b) / delta : hi == g ? (b - r) / delta + 2 : (r - g) / delta + 4;
    h = std::fmod(h + turn * 6 + 6, 6);
    const double f = h - std::floor(h), q = hi - delta * f, u = lo + delta * f;
    const double sectors[6][3] {{hi, u, lo}, {q, hi, lo}, {lo, hi, u}, {lo, q, hi}, {u, lo, hi}, {hi, lo, q}};
    const int k = std::clamp(static_cast<int>(h), 0, 5);
    r = sectors[k][0]; g = sectors[k][1]; b = sectors[k][2];
  }
  return {static_cast<std::uint8_t>(std::lround(r * 255)), static_cast<std::uint8_t>(std::lround(g * 255)),
          static_cast<std::uint8_t>(std::lround(b * 255))};
}
}  // namespace

void buildMoireField(DecodedFrame& frame, double animTime, const MoireSettings& base,
                     const std::string& cueId) {
  const int W = frame.width, H = frame.height;
  if (W <= 0 || H <= 0) return;
  frame.format = FramePixelFormat::RGBA32;
  frame.pixels.resize(static_cast<std::size_t>(W) * static_cast<std::size_t>(H) * 4u);

  // The oscillators, on the show's one LFO clock.
  const auto clock = deckboy::effects::readLfoClock();
  auto mod = [&](int slot, double value) {
    const auto& lfo = base.lfo[static_cast<std::size_t>(slot)];
    return static_cast<double>(deckboy::effects::lfoApply(lfo, static_cast<float>(std::clamp(value, 0.0, 1.0)),
                                                          clock.seconds, clock.beats, clock.audio01));
  };
  const double density = mod(kMoireLfoDensity, base.density);
  const double speed = mod(kMoireLfoSpeed, base.speed);
  const double warp = mod(kMoireLfoWarp, base.warp) * 2.0;     // 1 = the prototype
  // An angle: its oscillator wraps round, so SPIN turns it for ever.
  const double turn = static_cast<double>(deckboy::effects::lfoApplyTurn(
      base.lfo[static_cast<std::size_t>(kMoireLfoTurn)], static_cast<float>(std::clamp(base.turn, 0.0, 1.0)),
      clock.seconds, clock.beats, clock.audio01)) * 6.283185307179586;
  const double centreX = mod(kMoireLfoCentreX, base.centreX);
  const double centreY = mod(kMoireLfoCentreY, base.centreY);
  const double grey = mod(kMoireLfoGrey, base.grey) * 0.9;
  const double hue = mod(kMoireLfoHue, base.hue);
  const int shape = std::clamp(base.shape, 0, kMoireShapeCount - 1);
  const int palette = std::clamp(base.palette, 0, kMoirePaletteCount - 1);

  const double S = static_cast<double>(std::min(W, H));
  const double freq = std::pow(4.0, density * 2.0 - 1.0) * (S / 540.0);
  const double t = moireFieldTime(cueId, animTime, speed * 3.0);
  const double cosT = std::cos(turn), sinT = std::sin(turn);
  const double cosTime = std::cos(t), sinTime = std::sin(t);

  // The phase that scrolls the bands outward, in cycles: added after the
  // density, so speed means the same thing at any density.
  double scroll = 0.0;
  switch (shape) {
    case 0: case 1: scroll = t; break;
    case 3: scroll = std::sin(t) * 20.0; break;
    case 4: scroll = t * 3.0; break;
    default: break;
  }

  // ---- The field, every kMoireStep pixels -----------------------------------
  const int gw = W / kMoireStep + 2;
  const int gh = H / kMoireStep + 2;
  std::vector<float> field(static_cast<std::size_t>(gw) * static_cast<std::size_t>(gh));
  const double sep = 0.15 + 0.15 * warp;      // twin: 0.3 at the prototype's warp
  // Weighted: a grid point is up to seven trig calls (see buildSwirl).
  deckboy::effects::detail::parallelRows(gh, gw * 8, [&](int r0, int r1) {
    for (int gy = r0; gy < r1; ++gy) {
      for (int gx = 0; gx < gw; ++gx) {
        const double px = (gx * kMoireStep - centreX * W) / S;
        const double py = (gy * kMoireStep - centreY * H) / S;
        const double u = px * cosT + py * sinT;
        const double v = -px * sinT + py * cosT;
        double f = 0.0;
        switch (shape) {
          case 0:  // zone: a zone plate, r squared
            f = (u * u + v * v) * 90.0;
            break;
          case 1:  // twin: two centres interfering
            f = (-4.0 * sep * u) * 40.0 + v * v * 60.0;
            break;
          case 2: {  // flow: a domain-warped field, islands and crosses
            const double wu = u + warp * (0.15 * std::sin(v * 7 + t * 0.7) + 0.1 * std::sin(u * 11 - t * 0.4));
            const double wv = v + warp * (0.15 * std::sin(u * 6 - t * 0.5) + 0.1 * std::cos(v * 9 + t * 0.3));
            f = (std::sin(wu * 9) + std::cos(wv * 8) + std::sin((wu + wv) * 5 + t)) * 7.0;
            break;
          }
          case 3:  // saddle: x^2 - y^2, warp leans it
            f = (u * u - v * v) * 120.0 + (warp - 1.0) * 120.0 * u * v;
            break;
          case 4: {  // ripple: radial with a four-fold wobble (no atan2: z^4)
            const double u2 = u * u, v2 = v * v, r2 = u2 + v2;
            const double re = u2 * u2 - 6.0 * u2 * v2 + v2 * v2;
            const double im = 4.0 * u * v * (u2 - v2);
            const double wobble = r2 > 1e-12 ? (im * cosTime + re * sinTime) / r2 : 0.0;
            f = 150.0 * (r2 + 0.08 * warp * wobble);
            break;
          }
          default:  // shear: a diagonal flow, crossed
            f = (u + v) * 30.0 + 8.0 * warp * std::sin(u * 13 + t) * std::cos(v * 9 - t * 0.7);
            break;
        }
        field[static_cast<std::size_t>(gy) * gw + gx] = static_cast<float>(f);
      }
    }
  });

  // ---- The colour, one table over two cycles --------------------------------
  // Two cycles because the grey stripes alternate with the cycle's parity
  // (the prototype's floor(phase * 7) % 2).
  constexpr int kPerCycle = 1024;
  std::vector<std::array<std::uint8_t, 4>> lut(kPerCycle * 2);
  std::array<std::array<std::uint8_t, 3>, 4> inks {};
  for (std::size_t i = 0; i < 4; ++i) inks[i] = moireTurnHue(base.themeInks[i], hue);
  const double greyShare = palette == 1 ? 0.0 : grey;
  for (int i = 0; i < kPerCycle * 2; ++i) {
    const double phase = (i + 0.5) / kPerCycle;          // 0-2
    const double q = phase - std::floor(phase);
    const bool stripe = (static_cast<int>(std::floor(phase * 7.0)) & 1) != 0;
    std::array<std::uint8_t, 3> c {};
    if (q > 1.0 - greyShare) {
      if (palette == 2) {
        c = stripe ? inks[3] : inks[0];
      } else {
        const auto g = static_cast<std::uint8_t>(std::lround((0.45 + 0.35 * (stripe ? 1 : 0)) * 255));
        c = {g, g, g};
      }
    } else {
      const double along = std::clamp(q / std::max(1e-6, 1.0 - greyShare), 0.0, 0.999);
      if (palette == 3) {
        // Mono: dark to light and back, so the band has no seam.
        const double tri = along < 0.5 ? along * 2.0 : 2.0 - along * 2.0;
        const auto g = static_cast<std::uint8_t>(std::lround((0.08 + 0.9 * tri) * 255));
        c = {g, g, g};
      } else if (palette == 2) {
        // The theme's four inks round the cycle, joined back to the first.
        const double at = along * 4.0;
        const int k = static_cast<int>(at) % 4;
        const double fr = at - std::floor(at);
        const auto& a = inks[static_cast<std::size_t>(k)];
        const auto& b = inks[static_cast<std::size_t>((k + 1) % 4)];
        for (std::size_t ch = 0; ch < 3; ++ch)
          c[ch] = static_cast<std::uint8_t>(std::lround(a[ch] + (b[ch] - a[ch]) * fr));
      } else {
        c = moireHueRgb(std::fmod(along * 6.0 + hue * 6.0, 6.0));
      }
    }
    lut[static_cast<std::size_t>(i)] = {c[0], c[1], c[2], 255};
  }

  // ---- Per pixel: interpolate the field, look up the colour ------------------
  const double lutScale = freq * kPerCycle;
  const double lutOffset = scroll * kPerCycle;
  deckboy::effects::detail::parallelRows(H, W, [&](int r0, int r1) {
    std::vector<float> row(static_cast<std::size_t>(gw));
    for (int y = r0; y < r1; ++y) {
      const int gy = y / kMoireStep;
      const float fy = static_cast<float>(y - gy * kMoireStep) / kMoireStep;
      const float* a = field.data() + static_cast<std::size_t>(gy) * gw;
      const float* b = a + gw;
      for (int gx = 0; gx < gw; ++gx) row[static_cast<std::size_t>(gx)] = a[gx] + (b[gx] - a[gx]) * fy;
      std::uint8_t* out = frame.pixels.data() + static_cast<std::size_t>(y) * W * 4u;
      // Along a row the phase is linear between grid points, so each run of
      // kMoireStep pixels is a start and a step in 16.16 fixed point: integer
      // adds, and an arithmetic shift that floors negatives too. 13 ms a 4K
      // frame with a floor per pixel; a fraction of that this way.
      for (int gx = 0, x = 0; x < W; ++gx) {
        const double p0 = row[static_cast<std::size_t>(gx)] * lutScale + lutOffset;
        const double p1 = row[static_cast<std::size_t>(gx) + 1] * lutScale + lutOffset;
        long long fixed = std::llround(p0 * 65536.0);
        const long long step = std::llround((p1 - p0) * (65536.0 / kMoireStep));
        const int end = std::min(W, x + kMoireStep);
        for (; x < end; ++x, fixed += step) {
          const auto idx = static_cast<std::size_t>((fixed >> 16) & (kPerCycle * 2 - 1));
          std::memcpy(out + static_cast<std::size_t>(x) * 4u, lut[idx].data(), 4);
        }
      }
    }
  });
}

// ---------------------------------------------------------------------------
// buildLumia - laser light through moving water, a prism and a tube of mirrors.
//
// A lumia machine (Wilfred, then the 1970s laser shows) shines lasers through
// a rippling jet of water and a prism into a tube of mirrors, and a lens throws
// the result onto a screen. The water bends the light into bright curved lines
// (caustics); the prism fans each line into its colours; the mirrors repeat it.
//
// HOW. Each frame light is TRACED into a small source picture: a grid of rays,
// each bent by the slope of a moving surface, lands where it lands, and the
// light piles up where rays crowd together. Only light above the average is
// kept, so the screen is dark between the lines. The mirrors and the lens then
// decide, for each output pixel, which point of the source it sees.
//
// The source is 240x160, or 480x320 for an output 600 pixels high or more, so
// the lines stay sharp at 1080p. The trail is kept on the source, per cue, and
// a second call at the same moment (the preview) reuses the traced frame, so
// the trail does not run twice as fast when the cue is also on the preview.
// ---------------------------------------------------------------------------
namespace {

struct LumiaPalette {
  int n;
  float c[6][3];
};
// In the order of lumiaPaletteName: rgb rainbow floyd warm cool green.
const LumiaPalette kLumiaPalettes[kLumiaPaletteCount] = {
  {3, {{1.0f, 0.05f, 0.08f}, {0.1f, 1.0f, 0.15f}, {0.15f, 0.25f, 1.0f}}},
  {6, {{1.0f, 0.05f, 0.05f}, {1.0f, 0.55f, 0.0f}, {0.9f, 1.0f, 0.0f}, {0.05f, 1.0f, 0.2f}, {0.0f, 0.6f, 1.0f},
       {0.6f, 0.1f, 1.0f}}},
  {4, {{1.0f, 0.05f, 0.25f}, {1.0f, 0.75f, 0.0f}, {0.1f, 0.9f, 0.3f}, {0.2f, 0.3f, 1.0f}}},
  {3, {{1.0f, 0.1f, 0.02f}, {1.0f, 0.45f, 0.0f}, {1.0f, 0.85f, 0.15f}}},
  {3, {{0.0f, 1.0f, 0.75f}, {0.0f, 0.55f, 1.0f}, {0.55f, 0.15f, 1.0f}}},
  {2, {{0.25f, 1.0f, 0.1f}, {0.05f, 1.0f, 0.35f}}},
};

// The jet's surface, rippled, and the prism's beam, smooth and slow with a few
// big curves. Only their slopes are needed (a ray bends by the slope), worked
// out by hand from the surfaces:
//   ripples = .25 sin(9x + 2.2t + 1.5 sin(3y + t)) + .2 sin(11y - 1.7t + 2x)
//           + .18 sin(7(x - y) + 1.3t) + .08 sin(17x + 5y - 2.9t)
//   lensy   = .6 sin(2.3x + .6t) + .5 sin(2.9y - .45t + .8x) + .3 sin(1.7(x + y) + .3t)
// Every time term is handed in as a phase already wrapped into [0, 2 pi)
// (lumiaPhase): a float keeps a wrapped phase exact however long the show has
// run. The slopes themselves are built from row and column tables in
// lumiaWithFrame.
struct LumiaRipplePhases { float t1, t22, t17, t13, t29; };   // t * 1, 2.2, 1.7, 1.3, 2.9
struct LumiaLensyPhases { float t06, t045, t03; };           // t * 0.6, 0.45, 0.3
float lumiaPhase(double t, double rate) {
  const double v = std::fmod(t * rate, 6.283185307179586);
  return static_cast<float>(v < 0 ? v + 6.283185307179586 : v);
}
LumiaRipplePhases lumiaRipplePhases(double t) {
  return {lumiaPhase(t, 1.0), lumiaPhase(t, 2.2), lumiaPhase(t, 1.7), lumiaPhase(t, 1.3), lumiaPhase(t, 2.9)};
}
LumiaLensyPhases lumiaLensyPhases(double t) {
  return {lumiaPhase(t, 0.6), lumiaPhase(t, 0.45), lumiaPhase(t, 0.3)};
}
// A smooth random wobble between -0.5 and 0.5: a random value at each whole
// number, eased from one to the next. The same x always gives the same value,
// so two renders of a cue are the same.
double lumiaWobble(double x) {
  auto at = [](double cell) {
    auto h = static_cast<std::uint32_t>(static_cast<std::int64_t>(cell));
    h ^= h >> 16;
    h *= 0x7feb352du;
    h ^= h >> 15;
    h *= 0x846ca68bu;
    h ^= h >> 16;
    return h / 4294967296.0 - 0.5;
  };
  const double cell = std::floor(x);
  const double f = x - cell;
  return at(cell) + (at(cell + 1) - at(cell)) * f * f * (3 - 2 * f);
}

struct LumiaSplatScratch {
  std::vector<std::uint32_t> order;
  std::vector<std::uint32_t> counts;
};
struct LumiaState {
  int sw = 0, sh = 0;
  double last = 0.0;     // the cue time of the last traced frame
  double lt = 0.0;       // the water's own time (integrated: flow may be on an LFO)
  double spinAt = 0.0;   // the picture's turn (integrated: spin may be on an LFO)
  double shimmerAt = 0.0;    // the shimmer's clock: seconds of traced frames
  std::uint64_t moment = 0;  // the card's: the number of the last moment traced
  std::vector<float> acc, wat, tmp, core;   // this frame's light
  std::vector<float> colTab, rowTab;        // the slopes' column and row tables
  std::vector<float> land;                  // where each ray lands, x y
  LumiaSplatScratch splat;
  std::vector<float> accShown, watShown;    // with the trail
};

// Pile the light of `count` rays (x y pairs in `land`) into `buf`, each spread
// over the four pixels round where it lands, split over the cores BY STRIPS OF
// THE SOURCE. The rays are first sorted by the strip they land in (a counting
// sort that keeps their order, so the result never depends on how many cores
// there are); then every strip piles its own rays. A ray writes its row and
// the one below, which can be the next strip's first row, so the even strips
// run first and the odd ones after: no two workers ever share a row.
// `e` is the light each ray carries, n values; with groupSize, ray r carries
// e + (r / groupSize) * n instead (the prism: one group per beam colour).
void lumiaSplat(std::vector<float>& buf, int sw, int sh, int n, const float* land, std::size_t count,
                const float* e, LumiaSplatScratch& scratch, std::size_t groupSize = 0) {
  float* b = buf.data();
  // A small pile in one straight pass: below this the sort and the trips
  // through the cores cost more than they save (the desk's quarter-density
  // picture spent 2.5 ms of a 3.5 ms frame on them).
  if (count * static_cast<std::size_t>(n) < 400000) {
    for (std::size_t r = 0; r < count; ++r) {
      const float x = land[r * 2], y = land[r * 2 + 1];
      if (!(x >= 0.0f && y >= 0.0f)) continue;
      const int ix = static_cast<int>(x), iy = static_cast<int>(y);
      if (ix >= sw - 1 || iy >= sh - 1) continue;
      const float fx = x - ix, fy = y - iy;
      const float* er = groupSize ? e + (r / groupSize) * n : e;
      float* a = b + (static_cast<std::size_t>(iy) * sw + ix) * n;
      float* d = a + static_cast<std::size_t>(sw) * n;
      for (int ch = 0; ch < n; ++ch) {
        a[ch] += (1 - fx) * (1 - fy) * er[ch];
        a[n + ch] += fx * (1 - fy) * er[ch];
        d[ch] += (1 - fx) * fy * er[ch];
        d[n + ch] += fx * fy * er[ch];
      }
    }
    return;
  }
  auto& pool = deckboy::effects::detail::RowPool::instance();
  constexpr int kChunks = 64;
  const int strips = std::clamp(sh / 8, 1, 64);
  const int stripRows = (sh + strips - 1) / strips;
  const std::size_t chunkSize = (count + kChunks - 1) / kChunks;
  const int buckets = strips + 1;   // the last: rays that land off the source
  scratch.counts.assign(static_cast<std::size_t>(kChunks) * buckets, 0);
  scratch.order.resize(count);
  auto stripOf = [&](std::size_t r) {
    const float x = land[r * 2], y = land[r * 2 + 1];
    if (!(x >= 0.0f && y >= 0.0f)) return strips;
    const int ix = static_cast<int>(x), iy = static_cast<int>(y);
    if (ix >= sw - 1 || iy >= sh - 1) return strips;
    return iy / stripRows;
  };
  pool.run(kChunks, [&](int c) {
    std::uint32_t* counts = scratch.counts.data() + static_cast<std::size_t>(c) * buckets;
    const std::size_t r1 = std::min(count, (c + 1) * chunkSize);
    for (std::size_t r = c * chunkSize; r < r1; ++r) ++counts[stripOf(r)];
  });
  // Where each chunk's rays for each strip go: strip by strip, chunks in order.
  std::vector<std::uint32_t> stripStart(static_cast<std::size_t>(buckets) + 1, 0);
  {
    std::uint32_t at = 0;
    for (int bk = 0; bk < buckets; ++bk) {
      stripStart[bk] = at;
      for (int c = 0; c < kChunks; ++c) {
        std::uint32_t& k = scratch.counts[static_cast<std::size_t>(c) * buckets + bk];
        const std::uint32_t here = k;
        k = at;
        at += here;
      }
    }
    stripStart[buckets] = at;
  }
  pool.run(kChunks, [&](int c) {
    std::uint32_t* next = scratch.counts.data() + static_cast<std::size_t>(c) * buckets;
    const std::size_t r1 = std::min(count, (c + 1) * chunkSize);
    for (std::size_t r = c * chunkSize; r < r1; ++r) scratch.order[next[stripOf(r)]++] = static_cast<std::uint32_t>(r);
  });
  for (int wave = 0; wave < 2; ++wave) {
    pool.run((strips + 1 - wave) / 2, [&](int k) {
      const int strip = k * 2 + wave;
      for (std::uint32_t o = stripStart[strip]; o < stripStart[strip + 1]; ++o) {
        const std::uint32_t r = scratch.order[o];
        const float x = land[r * 2], y = land[r * 2 + 1];
        const int ix = static_cast<int>(x), iy = static_cast<int>(y);
        const float fx = x - ix, fy = y - iy;
        const float* er = groupSize ? e + (r / groupSize) * n : e;
        float* a = b + (static_cast<std::size_t>(iy) * sw + ix) * n;
        float* d = a + static_cast<std::size_t>(sw) * n;
        for (int ch = 0; ch < n; ++ch) {
          a[ch] += (1 - fx) * (1 - fy) * er[ch];
          a[n + ch] += fx * (1 - fy) * er[ch];
          d[ch] += (1 - fx) * fy * er[ch];
          d[n + ch] += fx * fy * er[ch];
        }
      }
    });
  }
}

// A soft blur: three box blurs in a row, across and down. A running sum makes
// each box cost the same whatever its width. `spread` is the variance in
// source pixels squared; three boxes of radius r give r(r + 1), so r is
// picked to match it.
//
// Across and down are independent, so the three passes across run in ONE job
// per row (the row stays in the cache between them) and the three down in one
// job per band of columns -- two trips through the cores, not six.
void lumiaBlur(std::vector<float>& buf, std::vector<float>& tmp, int sw, int sh, int n, double spread) {
  const int r = std::max(1, static_cast<int>(std::lround((std::sqrt(1 + 4 * spread) - 1) * 0.5)));
  const float inv = 1.0f / (2 * r + 1);
  tmp.resize(buf.size());
  float* b = buf.data();
  float* t = tmp.data();
  const int rowFloats = sw * n;
  deckboy::effects::detail::parallelRows(sh, sw, [&](int y0, int y1) {
    std::vector<float> line(static_cast<std::size_t>(rowFloats));
    float sum[4];
    for (int y = y0; y < y1; ++y) {
      float* row = b + static_cast<std::size_t>(y) * rowFloats;
      for (int pass = 0; pass < 3; ++pass) {
        // row -> line, then line -> row: in place over two buffers.
        float* from = pass == 1 ? line.data() : row;
        float* into = pass == 1 ? row : line.data();
        for (int c = 0; c < n; ++c) {
          sum[c] = 0;
          for (int k = -r; k <= r; ++k) sum[c] += from[std::clamp(k, 0, sw - 1) * n + c];
        }
        for (int x = 0; x < sw; ++x) {
          const float* add = from + std::min(sw - 1, x + r + 1) * n;
          const float* sub = from + std::max(0, x - r) * n;
          for (int c = 0; c < n; ++c) {
            into[x * n + c] = sum[c] * inv;
            sum[c] += add[c] - sub[c];
          }
        }
      }
      std::copy(line.begin(), line.end(), row);
    }
  });
  // Down: a band of each row at a time, so the running sums and the rows
  // they read sit side by side in memory (walking down a column at a time
  // missed the cache on every step).
  deckboy::effects::detail::parallelRows(rowFloats, sh, [&](int i0, int i1) {
    const std::size_t stride = static_cast<std::size_t>(rowFloats);
    std::vector<float> sum(static_cast<std::size_t>(i1 - i0));
    for (int pass = 0; pass < 3; ++pass) {
      const float* from = pass == 1 ? t : b;
      float* into = pass == 1 ? b : t;
      std::fill(sum.begin(), sum.end(), 0.0f);
      for (int k = -r; k <= r; ++k) {
        const float* row = from + static_cast<std::size_t>(std::clamp(k, 0, sh - 1)) * stride;
        for (int i = i0; i < i1; ++i) sum[i - i0] += row[i];
      }
      for (int y = 0; y < sh; ++y) {
        float* out = into + static_cast<std::size_t>(y) * stride;
        const float* add = from + static_cast<std::size_t>(std::min(sh - 1, y + r + 1)) * stride;
        const float* sub = from + static_cast<std::size_t>(std::max(0, y - r)) * stride;
        for (int i = i0; i < i1; ++i) {
          out[i] = sum[i - i0] * inv;
          sum[i - i0] += add[i] - sub[i];
        }
      }
    }
    for (int y = 0; y < sh; ++y) {
      const std::size_t at = static_cast<std::size_t>(y) * stride;
      std::copy(t + at + i0, t + at + i1, b + at + i0);
    }
  });
}

}  // namespace

// What lumiaDraw needs from a traced frame.
struct LumiaView {
  const float* acc = nullptr;   // the prism's light, RGB, SW x SH
  const float* wat = nullptr;   // the water's light, SW x SH
  int SW = 0, SH = 0;
  double spinAt = 0, gain = 0, lens = 0, rimPow = 0, angle = 0;
  int mode = 0, mirrors = 0;
  bool topBottom = true;
};

// ONE MOMENT'S NUMBERS: the settings through their oscillators, the clocks
// stepped on, whether to trace and whether the trail starts again, and every
// number the trace and the draw work from. The CPU trace (lumiaWithFrame) and
// the card's (MediaEngine::planGpuSource, gpu_effects.hlsl lumia*Main) both
// take them from here, so the two can differ only in arithmetic, never in a
// setting. Costs microseconds.
struct LumiaStep {
  bool trace = false;   // a new moment: trace it (false: show the kept light)
  bool reset = false;   // a new cue, a restart or a scrub: no trail from before
  int q = 1, SW = 0, SH = 0;
  int NW = 0, NH = 0;                    // the water's rays
  int nb = 3, cols = 1, rows = 1;        // the prism's beams and each one's rays
  const LumiaPalette* pal = nullptr;
  double lt = 0, spinAt = 0;
  double rs = 1, k1 = 0, k2 = 0, split = 0, jet = 0;
  float rayShare = 1, raysW = 1, raysP = 1, waterGain = 0, prismGain = 0;
  double waterSpread = 1, accSpread = 1;  // the blurs' variance, source pixels squared
  float halo = 1, keep = 0, add = 1;      // the glow and the trail
  double gain = 0, lens = 0, angle = 0;   // the draw
  int mode = 0, mirrors = 0;
  bool topBottom = true;
};

LumiaStep lumiaStep(LumiaState& st, double animTime, const LumiaSettings& base, int q) {
  const auto clock = deckboy::effects::readLfoClock();
  auto mod = [&](int slot, double value) {
    const auto& lfo = base.lfo[static_cast<std::size_t>(slot)];
    return static_cast<double>(deckboy::effects::lfoApply(lfo, static_cast<float>(std::clamp(value, 0.0, 1.0)),
                                                          clock.seconds, clock.beats, clock.audio01));
  };
  const double flow = mod(kLumiaLfoFlow, base.flow);
  const double water = mod(kLumiaLfoWater, base.water);
  const double ripple = mod(kLumiaLfoRipple, base.ripple);
  const double jet = mod(kLumiaLfoJet, base.jet);
  const double prism = mod(kLumiaLfoPrism, base.prism);
  const double split = mod(kLumiaLfoSplit, base.split);
  const double focus = mod(kLumiaLfoFocus, base.focus);
  const double shimmer = mod(kLumiaLfoShimmer, base.shimmer);
  const double spin = mod(kLumiaLfoSpin, base.spin);
  const double glow = mod(kLumiaLfoGlow, base.glow);
  const double trail = mod(kLumiaLfoTrail, base.trail) * 0.92;   // 1 would never let go

  LumiaStep s;
  s.q = q;
  s.SW = 240 * q;
  s.SH = 160 * q;
  s.mirrors = static_cast<int>(std::lround(mod(kLumiaLfoMirrors, base.mirrors) * 12.0));
  s.angle = mod(kLumiaLfoAngle, base.angle);
  s.lens = mod(kLumiaLfoLens, base.lens);
  s.gain = 0.3 + mod(kLumiaLfoBright, base.bright) * 1.4;
  s.mode = std::clamp(base.mode, 0, kLumiaModeCount - 1);
  s.topBottom = base.topBottom;
  s.pal = &kLumiaPalettes[std::clamp(base.palette, 0, kLumiaPaletteCount - 1)];

  double dt = animTime - st.last;
  if (st.sw != s.SW || st.sh != s.SH) {
    st = LumiaState{};
    st.sw = s.SW;
    st.sh = s.SH;
    s.trace = s.reset = true;
    dt = 1.0 / 60.0;
  } else if (dt < -0.25 || dt > 2.0) {
    // A restart or a scrub: no trail from another moment.
    s.trace = s.reset = true;
    dt = 1.0 / 60.0;
  } else if (dt > 0.0) {
    s.trace = true;
    dt = std::min(dt, 0.1);
  }
  st.last = animTime;

  // Listening: the jet surges with the programme sound.
  const double beat = base.listens ? 0.6 + 1.2 * std::clamp(static_cast<double>(clock.audio01), 0.0, 1.0) : 1.0;
  if (s.trace) {
    st.lt += dt * (0.15 + flow * 1.4) * beat;
    st.spinAt += dt * spin * 0.6;
    st.shimmerAt += dt;
  }
  // Laser speckle: the whole beam's focus trembles. It eases from one random
  // value to the next, six a second, so the lines waver smoothly. In 0.99.428
  // it took a new random value every frame: each line jumped by up to 7% of
  // its bend from one frame to the next, and the picture shook.
  const double tremble = 1 + lumiaWobble(st.shimmerAt * 6.0) * shimmer * 0.5;
  s.lt = st.lt;
  s.spinAt = st.spinAt;

  // The water: rippled; a small ripple size is fine and busy. 1.6 rays per
  // source pixel: fewer leaves the ray grid showing as a fine lattice.
  s.rs = 0.6 + (1 - ripple) * 2.2;
  s.k1 = (0.01 + focus * 0.05) * beat * tremble / std::sqrt(s.rs);
  s.NW = 300 * q;
  s.NH = 210 * q;
  // The prism: each laser colour bent by its own amount (split). The board
  // traced 160x110 rays per frame; the ray grid showed through as a fine
  // dot pattern against the dark. kPrismDensity times as many rays, each
  // carrying that much less light, keep its brightness.
  s.k2 = (0.04 + focus * 0.16) * beat * tremble;
  s.split = split;
  s.jet = jet;
  s.nb = s.pal->n;
  constexpr double kPrismDensity = 3.0;
  const double per = 160.0 * 110.0 * q * q / s.nb * kPrismDensity;
  s.cols = std::max(1, static_cast<int>(std::lround(std::sqrt(per * 1.45))));
  s.rows = std::max(1, static_cast<int>(std::lround(per / s.cols)));
  s.rayShare = static_cast<float>(160.0 * 110.0 * q * q / s.nb / (static_cast<double>(s.cols) * s.rows));
  // Only the light above the average shows: dark between the lines.
  const double n = static_cast<double>(s.SW) * s.SH;
  s.raysW = static_cast<float>(static_cast<double>(s.NW) * s.NH / n);
  s.raysP = static_cast<float>(static_cast<double>(s.cols) * s.rows * s.nb * s.rayShare / n / 3.0);
  s.waterGain = static_cast<float>(0.643 * water * 0.6);
  s.prismGain = static_cast<float>(prism * 1.4);
  // Soften the water into patches; glow round the prism's sharp cores. The
  // spreads are the board's (a [1 2 1] pass adds 0.5), times q*q so the
  // bigger source looks the same.
  s.waterSpread = 1.5 * q * q;
  s.accSpread = 0.5 * (1 + glow * 3) * q * q;
  s.halo = static_cast<float>(0.4 + glow * 2.2);
  s.keep = static_cast<float>(trail);
  s.add = static_cast<float>(1 - trail * 0.6);
  return s;
}

// The box radius lumiaBlur uses for a spread (the card's blur takes the same).
int lumiaBoxRadius(double spread) {
  return std::max(1, static_cast<int>(std::lround((std::sqrt(1 + 4 * spread) - 1) * 0.5)));
}

// The light of this moment for one cue at quality q (1: a 240x160 source,
// 2: 480x320), traced once on the CPU and kept per cue -- a second call at
// the same moment (the preview, a second output) reuses it -- and handed to
// `use` with the lock held. lumiaDraw reads it.
template <typename Fn>
void lumiaWithFrame(double animTime, const LumiaSettings& base, const std::string& cueId, int q, Fn&& use) {
  static std::mutex mutex;
  static std::map<std::string, LumiaState> states;
  std::lock_guard<std::mutex> lock(mutex);
  const std::string key = cueId + (q == 2 ? "#hi" : "#lo");
  if (states.size() > 16 && states.find(key) == states.end()) states.clear();
  LumiaState& st = states[key];
  const LumiaStep s = lumiaStep(st, animTime, base, q);
  const int SW = s.SW, SH = s.SH;
  if (s.reset || st.accShown.size() != static_cast<std::size_t>(SW) * SH * 3) {
    const std::size_t n = static_cast<std::size_t>(SW) * SH;
    st.acc.assign(n * 3, 0.0f);
    st.wat.assign(n, 0.0f);
    st.accShown.assign(n * 3, 0.0f);
    st.watShown.assign(n, 0.0f);
  }

  if (s.trace) {
    const double lt = s.lt, rs = s.rs, k1 = s.k1, k2 = s.k2, split = s.split, jet = s.jet;
    const int NW = s.NW, NH = s.NH, nb = s.nb, cols = s.cols, rows = s.rows;
    const LumiaPalette& pal = *s.pal;
    const float rayShare = s.rayShare, raysW = s.raysW, raysP = s.raysP;
    const float waterGain = s.waterGain, prismGain = s.prismGain, halo = s.halo, keep = s.keep, add = s.add;
    std::fill(st.acc.begin(), st.acc.end(), 0.0f);
    std::fill(st.wat.begin(), st.wat.end(), 0.0f);
    // The water: rippled; a small ripple size is fine and busy.
    // Rays land in parallel, then pile up in one pass. 1.6 rays per source
    // pixel: fewer leaves the ray grid showing as a fine lattice.
    st.land.resize(static_cast<std::size_t>(NW) * NH * 2);
    float* land = st.land.data();
    // Every angle in the surface's slope is a part that depends only on
    // the ray's column plus a part that depends only on its row
    // (the surface above), so cos(a + b) comes from two small tables and a
    // ray costs a few multiplies, not five cosines.
    const LumiaRipplePhases rp = lumiaRipplePhases(lt);
    std::vector<float>& wcol = st.colTab;
    std::vector<float>& wrow = st.rowTab;
    wcol.resize(static_cast<std::size_t>(NW) * 8);
    wrow.resize(static_cast<std::size_t>(NH) * 9);
    for (int i = 0; i < NW; ++i) {
      const double x = (i + 0.5) / NW * 2 * rs;
      float* c = wcol.data() + static_cast<std::size_t>(i) * 8;
      c[0] = static_cast<float>(std::cos(9 * x));  c[1] = static_cast<float>(std::sin(9 * x));
      c[2] = static_cast<float>(std::cos(2 * x));  c[3] = static_cast<float>(std::sin(2 * x));
      c[4] = static_cast<float>(std::cos(7 * x));  c[5] = static_cast<float>(std::sin(7 * x));
      c[6] = static_cast<float>(std::cos(17 * x)); c[7] = static_cast<float>(std::sin(17 * x));
    }
    for (int j = 0; j < NH; ++j) {
      const double y = (j + 0.5) / NH * 2 * rs;
      const double inner = 3 * y + rp.t1;
      const double cy = rp.t22 + std::sin(inner) * 1.5;   // ca: 9x + this
      const double ay = 11 * y - rp.t17;                   // cb: 2x + this
      const double by = -7 * y + rp.t13;                   // cc: 7x + this
      const double dy = 5 * y - rp.t29;                    // cd: 17x + this
      float* r = wrow.data() + static_cast<std::size_t>(j) * 9;
      r[0] = static_cast<float>(std::cos(inner));
      r[1] = static_cast<float>(std::cos(cy)); r[2] = static_cast<float>(std::sin(cy));
      r[3] = static_cast<float>(std::cos(ay)); r[4] = static_cast<float>(std::sin(ay));
      r[5] = static_cast<float>(std::cos(by)); r[6] = static_cast<float>(std::sin(by));
      r[7] = static_cast<float>(std::cos(dy)); r[8] = static_cast<float>(std::sin(dy));
    }
    const float fk1 = static_cast<float>(k1), fSW = static_cast<float>(SW), fSH = static_cast<float>(SH);
    deckboy::effects::detail::parallelRows(NH, NW, [&](int j0, int j1) {
      for (int j = j0; j < j1; ++j) {
        const float* r = wrow.data() + static_cast<std::size_t>(j) * 9;
        const float v = (static_cast<float>(j) + 0.5f) / static_cast<float>(NH);
        float* o = land + static_cast<std::size_t>(j) * NW * 2;
        for (int i = 0; i < NW; ++i) {
          const float* c = wcol.data() + static_cast<std::size_t>(i) * 8;
          const float ca = c[0] * r[1] - c[1] * r[2];
          const float cb = c[2] * r[3] - c[3] * r[4];
          const float cc = c[4] * r[5] - c[5] * r[6];
          const float cd = c[6] * r[7] - c[7] * r[8];
          const float gx = 2.25f * ca + 0.4f * cb + 1.26f * cc + 1.36f * cd;
          const float gy = 1.125f * r[0] * ca + 2.2f * cb - 1.26f * cc + 0.4f * cd;
          const float u = (static_cast<float>(i) + 0.5f) / static_cast<float>(NW);
          o[i * 2] = (u + gx * fk1) * fSW;
          o[i * 2 + 1] = (v + gy * fk1) * fSH;
        }
      }
    });
    const float one = 1.0f;
    lumiaSplat(st.wat, SW, SH, 1, land, static_cast<std::size_t>(NW) * NH, &one, st.splat);
    // The prism: each laser colour bent by its own amount (split), so each
    // sharp line comes out as a fringe of colour. A second jet crossing the
    // first adds its own curves, turned a quarter.
    // Every beam's rays land in one parallel pass (one beam alone is under
    // the size at which parallelRows bothers to split), then pile up.
    const std::size_t perBeam = static_cast<std::size_t>(cols) * rows;
    st.land.resize(perBeam * nb * 2);
    land = st.land.data();
    // The beam's slope from tables, as the water's: with
    // x = 3u (the column) and y = 2v (the row) for the beam, and x = 3v + 7,
    // y = 2u + 3 for the crossing jet, every angle is a column part plus a
    // row part. Per column (shared by every beam): cos/sin of 0.8x and 1.7x
    // for the beam, 2.9y and 1.7y for the jet. Per beam and column: the
    // beam's first term. Per beam and row: the rest.
    std::vector<float>& pc = st.colTab;
    std::vector<float>& pr = st.rowTab;
    constexpr int kPC = 8, kPCB = 1, kPR = 9;
    pc.resize(static_cast<std::size_t>(cols) * (kPC + kPCB * nb));
    pr.resize(static_cast<std::size_t>(rows) * kPR * nb);
    for (int i = 0; i < cols; ++i) {
      const double u = (i + 0.5) / cols, x = u * 3, yj = u * 2 + 3;
      float* c = pc.data() + static_cast<std::size_t>(i) * (kPC + kPCB * nb);
      c[0] = static_cast<float>(std::cos(0.8 * x)); c[1] = static_cast<float>(std::sin(0.8 * x));
      c[2] = static_cast<float>(std::cos(1.7 * x)); c[3] = static_cast<float>(std::sin(1.7 * x));
      c[4] = static_cast<float>(std::cos(2.9 * yj)); c[5] = static_cast<float>(std::sin(2.9 * yj));
      c[6] = static_cast<float>(std::cos(1.7 * yj)); c[7] = static_cast<float>(std::sin(1.7 * yj));
      for (int bi = 0; bi < nb; ++bi) {
        const LumiaLensyPhases bp = lumiaLensyPhases(lt + bi * 0.02);
        c[kPC + bi] = static_cast<float>(std::cos(x * 2.3 + bp.t06));
      }
    }
    for (int bi = 0; bi < nb; ++bi) {
      const LumiaLensyPhases bp = lumiaLensyPhases(lt + bi * 0.02);
      const LumiaLensyPhases jp = lumiaLensyPhases(lt * 1.3 + bi * 0.02);
      for (int j = 0; j < rows; ++j) {
        const double v = (j + 0.5) / rows, y = v * 2, xj = v * 3 + 7;
        float* r = pr.data() + (static_cast<std::size_t>(bi) * rows + j) * kPR;
        const double b1 = 2.9 * y - bp.t045, b2 = 1.7 * y + bp.t03;          // beam: cb, cc
        const double j1 = 0.8 * xj - jp.t045, j2 = 1.7 * xj + jp.t03;        // jet: cb, cc
        r[0] = static_cast<float>(std::cos(b1)); r[1] = static_cast<float>(std::sin(b1));
        r[2] = static_cast<float>(std::cos(b2)); r[3] = static_cast<float>(std::sin(b2));
        r[4] = static_cast<float>(std::cos(xj * 2.3 + jp.t06));             // jet: ca
        r[5] = static_cast<float>(std::cos(j1)); r[6] = static_cast<float>(std::sin(j1));
        r[7] = static_cast<float>(std::cos(j2)); r[8] = static_cast<float>(std::sin(j2));
      }
    }
    const float fjet = static_cast<float>(jet);
    const bool withJet = jet > 0.01;
    const float pSW = static_cast<float>(SW), pSH = static_cast<float>(SH);
    deckboy::effects::detail::parallelRows(rows * nb, cols, [&](int j0, int j1) {
      for (int jb = j0; jb < j1; ++jb) {
        const int bi = jb / rows, j = jb % rows;
        const float kd = static_cast<float>(k2 * (1 + (bi - (nb - 1) / 2.0) / std::max(1, nb - 1) * split * 0.8));
        const float* r = pr.data() + (static_cast<std::size_t>(bi) * rows + j) * kPR;
        const float v = (static_cast<float>(j) + 0.5f) / static_cast<float>(rows);
        float* o = land + static_cast<std::size_t>(jb) * cols * 2;
        for (int i = 0; i < cols; ++i) {
          const float* c = pc.data() + static_cast<std::size_t>(i) * (kPC + kPCB * nb);
          const float ca = c[kPC + bi];
          const float cb = c[0] * r[0] - c[1] * r[1];
          const float cc = c[2] * r[2] - c[3] * r[3];
          float gx = 1.38f * ca + 0.4f * cb + 0.51f * cc;
          float gy = 1.45f * cb + 0.51f * cc;
          if (withJet) {
            const float jcb = c[4] * r[5] - c[5] * r[6];
            const float jcc = c[6] * r[7] - c[7] * r[8];
            const float hx = 1.38f * r[4] + 0.4f * jcb + 0.51f * jcc;
            const float hy = 1.45f * jcb + 0.51f * jcc;
            gx += hy * fjet;
            gy += hx * fjet;
          }
          const float u = (static_cast<float>(i) + 0.5f) / static_cast<float>(cols);
          o[i * 2] = (u + gx * kd) * pSW;
          o[i * 2 + 1] = (v + gy * kd) * pSH;
        }
      }
    });
    float beamLight[6 * 3];
    for (int bi = 0; bi < nb; ++bi) {
      for (int c = 0; c < 3; ++c) beamLight[bi * 3 + c] = pal.c[bi][c] * 3.0f / nb * rayShare;
    }
    lumiaSplat(st.acc, SW, SH, 3, land, perBeam * nb, beamLight, st.splat, perBeam);
    // Only the light above the average shows: dark between the lines.
    st.core.resize(st.acc.size());
    deckboy::effects::detail::parallelRows(SH, SW, [&](int y0, int y1) {
      for (std::size_t i = static_cast<std::size_t>(y0) * SW; i < static_cast<std::size_t>(y1) * SW; ++i) {
        st.wat[i] = std::max(0.0f, st.wat[i] / raysW - 0.9f) * waterGain;
        for (int c = 0; c < 3; ++c) {
          float& a = st.acc[i * 3 + c];
          a = std::max(0.0f, a - raysP * 1.25f) * prismGain;
          st.core[i * 3 + c] = a;   // the sharp lines, before the glow spreads them
        }
      }
    });
    // Soften the water into patches; glow round the prism's sharp cores. The
    // spreads are the board's (a [1 2 1] pass adds 0.5), times q*q so the
    // bigger source looks the same.
    lumiaBlur(st.wat, st.tmp, SW, SH, 1, s.waterSpread);
    lumiaBlur(st.acc, st.tmp, SW, SH, 3, s.accSpread);
    // Light below 1/4096 of a step is gone: it is snapped to zero. Left to
    // fade by the trail, it sinks into denormal floats, which the CPU handles
    // many times slower than ordinary ones (measured: the whole frame slowed).
    auto settle = [](float v) { return v < 1.0f / 4096.0f ? 0.0f : v; };
    deckboy::effects::detail::parallelRows(SH, SW, [&](int y0, int y1) {
      for (std::size_t i = static_cast<std::size_t>(y0) * SW; i < static_cast<std::size_t>(y1) * SW; ++i) {
        for (int c = 0; c < 3; ++c) {
          float& shown = st.accShown[i * 3 + c];
          shown = settle(shown * keep + (st.acc[i * 3 + c] * halo + st.core[i * 3 + c] * 0.5f) * add);
        }
        st.watShown[i] = settle(st.watShown[i] * keep + st.wat[i] * add);
      }
    });
  }

  LumiaView view;
  view.acc = st.accShown.data();
  view.wat = st.watShown.data();
  view.SW = SW;
  view.SH = SH;
  view.spinAt = s.spinAt;
  view.gain = s.gain;
  view.lens = s.lens;
  view.rimPow = 6 - s.lens * 3;
  view.angle = s.angle;
  view.mode = s.mode;
  view.mirrors = s.mirrors;
  view.topBottom = s.topBottom;
  use(view);
}

// The mirrors and the lens over a traced frame, into `frame` (already sized).
void lumiaDraw(DecodedFrame& frame, const LumiaView& v) {
  // ---- The mirrors and the lens: each output pixel finds its source point ----
  const int W = frame.width, H = frame.height;
  const int SW = v.SW, SH = v.SH, mode = v.mode, mirrors = v.mirrors;
  const double lens = v.lens, angle = v.angle;
  const float* acc = v.acc;
  const float* wat = v.wat;
  const double asp = static_cast<double>(W) / H;
  const double cx = W * 0.5, cy = H * 0.5;
  const double ca0 = std::cos(v.spinAt), sa0 = std::sin(v.spinAt);
  const double gain = v.gain;
  const double rimPow = v.rimPow;
  // Tables, built once a frame, for what would otherwise be a pow, three exps
  // and a cos/sin per output pixel. The rim by the squared radius (it reaches
  // 0 well before r^2 = 2); the screen's response by the light; each mirror
  // panel's tilt by its number.
  constexpr int kRimN = 1024, kGlowN = 2048;
  constexpr double kRimMax = 2.0, kGlowMax = 12.0;
  std::array<float, kRimN + 1> rimLut;
  for (int i = 0; i <= kRimN; ++i) {
    rimLut[i] = static_cast<float>(std::max(0.0, 1 - std::pow(i * kRimMax / kRimN, rimPow * 0.5)));
  }
  std::array<std::uint8_t, kGlowN + 1> glowLut;
  for (int i = 0; i <= kGlowN; ++i) {
    glowLut[i] = static_cast<std::uint8_t>(255.0 * (1.0 - std::exp(-(i * kGlowMax / kGlowN) * 0.9)) + 0.5);
  }
  constexpr int kTiles = 64;
  std::array<float, kTiles * 2> tiltLut;
  for (int k = 0; k < kTiles; ++k) {
    const double tilt = k * angle * 0.35 * ((k & 1) ? -1 : 1);
    tiltLut[k * 2] = static_cast<float>(std::cos(tilt));
    tiltLut[k * 2 + 1] = static_cast<float>(std::sin(tilt));
  }
  const bool topBottom = v.topBottom;
  // The per-pixel work in float: two million pixels a frame, and nothing here
  // needs more than float's precision (the source is 480 pixels across).
  const float fAsp = static_cast<float>(asp), fInvAsp = static_cast<float>(1.0 / asp);
  const float fCa0 = static_cast<float>(ca0), fSa0 = static_cast<float>(sa0);
  const float fLens = static_cast<float>(lens * 0.55), fGain = static_cast<float>(gain);
  const float fInvCx = static_cast<float>(1.0 / cx), fInvCy = static_cast<float>(1.0 / cy);
  const float fCx = static_cast<float>(cx), fCy = static_cast<float>(cy);
  const float fMirrors = static_cast<float>(mirrors + 0.5);
  const float wedge = static_cast<float>(3.14159265358979323846 / (mirrors + 1));
  const float rimScale = static_cast<float>(kRimN / kRimMax), glowScale = static_cast<float>(kGlowN / kGlowMax);
  const float fRimMax = static_cast<float>(kRimMax), fGlowMax = static_cast<float>(kGlowMax);
  const float fSW = static_cast<float>(SW), fSH = static_cast<float>(SH);
  std::uint8_t* out = frame.pixels.data();
  deckboy::effects::detail::parallelRows(H, W, [&](int firstRow, int lastRow) {
    static constexpr float kTint[3] = {0.55f, 0.75f, 1.0f};   // the water: pale blue, never white-hot
    for (int y = firstRow; y < lastRow; ++y) {
      std::uint8_t* row = out + static_cast<std::size_t>(y) * W * 4;
      const float ny0 = (static_cast<float>(y) + 0.5f - fCy) * fInvCy;
      const float nyy = ny0 * ny0;
      for (int x = 0; x < W; ++x) {
        float nx = (static_cast<float>(x) + 0.5f - fCx) * fInvCx;
        const float nxx = nx * nx;
        // The round lens: a barrel, dark outside it.
        const float r2 = std::min(fRimMax, nxx * 0.5f + nyy * 1.05f);
        const float rim = rimLut[static_cast<int>(r2 * rimScale)];
        const float barrel = 1 + fLens * (nxx * 0.55f + nyy);
        nx *= barrel;
        float ny = ny0 * barrel;
        // Spin the whole picture, in true proportions.
        const float rx = nx * fCa0 - ny * fSa0 * fInvAsp, ry = nx * fSa0 * fAsp + ny * fCa0;
        nx = rx;
        ny = ry;
        float sxx, syy, seam = 1;
        if (mode == 1 && mirrors > 0) {
          // Mandala: a ring of wedges round the centre, each the mirror of the next.
          float ang = std::atan2(ny, nx * fAsp);
          const float r = std::sqrt(nx * nx * fAsp * fAsp + ny * ny) * 0.45f;
          ang -= 2 * wedge * std::floor(ang / (2 * wedge));
          if (ang > wedge) ang = 2 * wedge - ang;
          sxx = ang / wedge;
          syy = r;
        } else {
          float sy;
          if (topBottom) {
            // Top mirrors bottom, round a dark seam, as the real one has.
            sy = std::fabs(ny);
            seam = std::clamp(sy * 6 - 0.15f, 0.0f, 1.0f);
          } else {
            sy = ny * 0.5f + 0.5f;
          }
          const float sx = std::fabs(nx);
          syy = sy;
          if (mode == 0 && mirrors > 0) {
            // A tube of mirrors: panels shrink towards the edge, each
            // reflected and tilted a little from the one before.
            const float t = sx * fMirrors / (1.15f - std::min(1.1f, sx * 0.35f));
            const int tile = static_cast<int>(t);
            float f = t - static_cast<float>(tile);
            if (tile & 1) f = 1 - f;
            const int k = std::min(tile, kTiles - 1);
            const float ca = tiltLut[k * 2], sa = tiltLut[k * 2 + 1];
            const float qx = f - 0.5f, qy = sy - 0.5f;
            sxx = qx * ca - qy * sa + 0.5f;
            syy = qx * sa + qy * ca + 0.5f;
          } else {
            sxx = 0.5f + nx * 0.5f;
          }
        }
        // Bilinear. Across, past the source's edge the picture folds back, as
        // it would in a mirror: wrapping round left a hard seam where the lens
        // pushes past the edge. Down stops at the edge.
        const float fold = sxx - 2.0f * std::floor(sxx * 0.5f);   // 0-2
        const float su = std::min(0.9999f, fold > 1.0f ? 2.0f - fold : fold);
        const float fxs = std::max(0.0f, su * fSW - 0.5f);
        const float fys = std::max(0.0f, std::clamp(syy, 0.0f, 0.999f) * fSH - 0.5f);
        const int x0 = std::min(static_cast<int>(fxs), SW - 1), y0 = std::min(static_cast<int>(fys), SH - 1);
        const float tx = fxs - static_cast<float>(x0), ty = fys - static_cast<float>(y0);
        const int x1 = std::min(x0 + 1, SW - 1), y1 = std::min(y0 + 1, SH - 1);
        const std::size_t i00 = static_cast<std::size_t>(y0) * SW + x0, i10 = static_cast<std::size_t>(y0) * SW + x1;
        const std::size_t i01 = static_cast<std::size_t>(y1) * SW + x0, i11 = static_cast<std::size_t>(y1) * SW + x1;
        const float w00 = (1 - tx) * (1 - ty), w10 = tx * (1 - ty), w01 = (1 - tx) * ty, w11 = tx * ty;
        const float wv = wat[i00] * w00 + wat[i10] * w10 + wat[i01] * w01 + wat[i11] * w11;
        const float fade = rim * seam * fGain;
        std::uint8_t* px = row + static_cast<std::size_t>(x) * 4;
        for (int c = 0; c < 3; ++c) {
          const float a = acc[i00 * 3 + c] * w00 + acc[i10 * 3 + c] * w10 + acc[i01 * 3 + c] * w01 +
                          acc[i11 * 3 + c] * w11;
          // Each colour saturates on its own: overlaps mix, they do not wash white.
          const float light = std::min(fGlowMax, (a + wv * kTint[c]) * fade);
          px[c] = glowLut[static_cast<int>(light * glowScale)];
        }
        px[3] = 255;
      }
    }
  });
}

// At quality q (see lumiaWithFrame). buildLumia picks q from the frame's
// height; the GPU path's desk picture asks for the output's.
void buildLumiaAt(DecodedFrame& frame, double animTime, const LumiaSettings& base, const std::string& cueId,
                  int q) {
  const int W = frame.width, H = frame.height;
  if (W <= 0 || H <= 0) return;
  frame.format = FramePixelFormat::RGBA32;
  frame.pixels.resize(static_cast<std::size_t>(W) * static_cast<std::size_t>(H) * 4u);

  // ABOVE 1200 LINES, DRAWN SMALLER AND SCALED UP. The light is traced into a
  // 480x320 source, so a 4K output holds no detail a 1080p one does not; only
  // the lens rim and the panel edges would be a pixel sharper. Drawn at full
  // size it cost 50 ms a frame at 4K; this way it costs what 1080p does.
  if (H > 1200) {
    const int f = (H + 1079) / 1080;
    DecodedFrame small;
    small.width = std::max(1, W / f);
    small.height = std::max(1, H / f);
    buildLumiaAt(small, animTime, base, cueId, q);
    const int sw = small.width, sh = small.height;
    const std::uint8_t* in = small.pixels.data();
    std::uint8_t* out = frame.pixels.data();
    const float kx = static_cast<float>(sw) / W, ky = static_cast<float>(sh) / H;
    deckboy::effects::detail::parallelRows(H, W, [&](int y0, int y1) {
      for (int y = y0; y < y1; ++y) {
        const float fy = std::max(0.0f, (y + 0.5f) * ky - 0.5f);
        const int iy = std::min(static_cast<int>(fy), sh - 1), iy1 = std::min(iy + 1, sh - 1);
        const int ty = static_cast<int>((fy - iy) * 256.0f);
        const std::uint8_t* r0 = in + static_cast<std::size_t>(iy) * sw * 4;
        const std::uint8_t* r1 = in + static_cast<std::size_t>(iy1) * sw * 4;
        std::uint8_t* o = out + static_cast<std::size_t>(y) * W * 4;
        for (int x = 0; x < W; ++x) {
          const float fx = std::max(0.0f, (x + 0.5f) * kx - 0.5f);
          const int ix = std::min(static_cast<int>(fx), sw - 1), ix1 = std::min(ix + 1, sw - 1);
          const int tx = static_cast<int>((fx - ix) * 256.0f);
          for (int c = 0; c < 3; ++c) {
            const int top = r0[ix * 4 + c] * (256 - tx) + r0[ix1 * 4 + c] * tx;
            const int bot = r1[ix * 4 + c] * (256 - tx) + r1[ix1 * 4 + c] * tx;
            o[x * 4 + c] = static_cast<std::uint8_t>((top * (256 - ty) + bot * ty + 32768) >> 16);
          }
          o[x * 4 + 3] = 255;
        }
      }
    });
    return;
  }

  lumiaWithFrame(animTime, base, cueId, q, [&](const LumiaView& v) { lumiaDraw(frame, v); });
}

// ---------------------------------------------------------------------------
// buildIllusion - pictures that trick the eye (IllusionSettings, batch 1 of
// the 2026-11-13 board). Each is drawn per output pixel at the output's
// raster: the effect lives in edges a pixel or two wide, and scaling a smaller
// picture up would blur exactly those.
//
// ONE MOMENT, TWO DRAWERS. illusionStep works out the moment's numbers -- the
// controls after their oscillators, the integrated clock, the inks -- and both
// this builder and the card's illusionMain (gpu_effects.hlsl) draw from them.
// Every size is a share of the picture's short side, so the same numbers draw
// the same picture at any raster: the desk's small copy included.
//
// The drift field: each shape is a body with a black crescent on one side and
// a white one on the other; the eye reads the order black -> white as motion,
// so the crescents' direction turns the field. The shapes sit on a honeycomb
// and each owns the pixels nearer its centre than any other's (the card finds
// the nearest centre per pixel; here each shape is drawn in its own box and
// gives up the pixels a neighbour is nearer to), so big shapes meet at a seam
// instead of piling on each other in drawing order.
// ---------------------------------------------------------------------------
namespace {
struct IllusionInks {
  std::array<std::uint8_t, 3> dark, light, body, ground;
  std::array<std::uint8_t, 3> dots, grid;   // vanish: the dots that go, the crosses that turn
};

IllusionInks illusionInks(const IllusionSettings& s, double hue1, double hue2) {
  auto rgb = [](std::uint32_t c) {
    return std::array<std::uint8_t, 3> {static_cast<std::uint8_t>((c >> 16) & 255),
                                        static_cast<std::uint8_t>((c >> 8) & 255),
                                        static_cast<std::uint8_t>(c & 255)};
  };
  auto mix = [](std::array<std::uint8_t, 3> a, std::array<std::uint8_t, 3> b, double t) {
    std::array<std::uint8_t, 3> o {};
    for (std::size_t i = 0; i < 3; ++i) o[i] = static_cast<std::uint8_t>(std::lround(a[i] + (b[i] - a[i]) * t));
    return o;
  };
  const std::array<std::uint8_t, 3> black {0, 0, 0}, white {255, 255, 255};
  switch (std::clamp(s.palette, 0, kIllusionPaletteCount - 1)) {
    case 1:  // theme: the inks it captured, dark to light
      return {rgb(s.themeInks[0]), rgb(s.themeInks[3]), rgb(s.themeInks[2]), rgb(s.themeInks[1]),
              rgb(s.themeInks[3]), rgb(s.themeInks[2])};
    case 2: {  // hues: the two colours, and a dark and a light of them for the tiles
      const auto a = moireHueRgb(hue1 * 6.0), b = moireHueRgb(hue2 * 6.0);
      return {mix(a, black, 0.75), mix(b, white, 0.6), a, mix(b, black, 0.35), a, b};
    }
    default:  // classic: black and white, the drift field's orange on green, yellow dots on blue
      return {black, white, {232, 98, 44}, {127, 174, 60}, {255, 226, 0}, {30, 90, 255}};
  }
}

// The dancer's limbs, each a capsule in its own 3D space (y up, feet at 0,
// head at about 1): a robot on one leg, the other leg reaching back, one arm
// up and one out. Turned about the vertical axis and drawn flat -- no shading,
// no depth -- so nothing says which way it turns (illusionStep).
struct IllusionLimb {
  float a[3], b[3], r;
  bool reaches;   // follows the pose control
};
constexpr IllusionLimb kIllusionDancer[] = {
  {{0.00f, 0.44f, 0.00f}, {0.00f, 0.74f, 0.00f}, 0.075f, false},    // body
  {{0.00f, 0.86f, 0.00f}, {0.00f, 0.86f, 0.00f}, 0.085f, false},    // head
  {{0.00f, 0.93f, 0.00f}, {0.04f, 1.04f, 0.02f}, 0.013f, false},    // antenna
  {{0.03f, 0.44f, 0.00f}, {0.02f, 0.03f, 0.02f}, 0.045f, false},    // standing leg
  {{0.02f, 0.03f, 0.02f}, {0.10f, 0.00f, 0.06f}, 0.030f, false},    // its foot
  {{-0.03f, 0.44f, 0.00f}, {-0.17f, 0.30f, -0.12f}, 0.042f, true},  // the other thigh
  {{-0.17f, 0.30f, -0.12f}, {-0.35f, 0.36f, -0.24f}, 0.036f, true}, // and shin, reaching back
  {{0.07f, 0.71f, 0.00f}, {0.17f, 0.85f, 0.07f}, 0.032f, true},     // the raised arm
  {{0.17f, 0.85f, 0.07f}, {0.12f, 1.00f, 0.12f}, 0.028f, true},
  {{-0.07f, 0.71f, 0.00f}, {-0.21f, 0.69f, 0.09f}, 0.030f, true},   // the arm held out
  {{-0.21f, 0.69f, 0.09f}, {-0.33f, 0.76f, 0.15f}, 0.026f, true},
};
constexpr int kIllusionLimbs = static_cast<int>(sizeof(kIllusionDancer) / sizeof(kIllusionDancer[0]));

struct IllusionStep {
  int shape = 0, form = 0, flow = 0;
  bool flip = false;
  double size = 0, count = 0, edge = 0, centreX = 0.5, centreY = 0.5, tone = 0.5;
  double t = 0;   // the integrated clock: turn, wander, slide, spin
  double angle = 0;   // drift: the whole field turned round its centre, radians
  IllusionInks ink {};
  // The dancer, turned and flattened: each limb's two ends and radius, as
  // shares of the short side from the centre (x right, y down).
  float limb[kIllusionLimbs][5] = {};
};

IllusionStep illusionStep(const IllusionSettings& base, double animTime, const std::string& cueId) {
  const auto clock = deckboy::effects::readLfoClock();
  auto mod = [&](int slot, double value) {
    const auto& lfo = base.lfo[static_cast<std::size_t>(slot)];
    return static_cast<double>(deckboy::effects::lfoApply(lfo, static_cast<float>(std::clamp(value, 0.0, 1.0)),
                                                          clock.seconds, clock.beats, clock.audio01));
  };
  IllusionStep s;
  s.shape = std::clamp(base.shape, 0, kIllusionShapeCount - 1);
  s.form = std::clamp(base.form, 0, kIllusionFormCount - 1);
  s.flow = std::clamp(base.flow, 0, kIllusionFlowCount - 1);
  s.flip = base.flip;
  s.size = mod(kIllusionLfoSize, base.size);
  s.count = mod(kIllusionLfoCount, base.count);
  s.edge = mod(kIllusionLfoEdge, base.edge);
  s.centreX = mod(kIllusionLfoCentreX, base.centreX);
  s.centreY = mod(kIllusionLfoCentreY, base.centreY);
  s.tone = mod(kIllusionLfoTone, base.tone);
  s.ink = illusionInks(base, mod(kIllusionLfoHue1, base.hue1), mod(kIllusionLfoHue2, base.hue2));
  // The field's rotation is an angle: its oscillator wraps (SPIN goes round).
  s.angle = static_cast<double>(deckboy::effects::lfoApplyTurn(
      base.lfo[static_cast<std::size_t>(kIllusionLfoAngle)], static_cast<float>(std::clamp(base.angle, 0.0, 1.0)),
      clock.seconds, clock.beats, clock.audio01)) * 6.283185307179586;
  // Integrated, as Moire's: an oscillating speed never jumps the picture.
  // The card's plan and the desk's copy ask for the same moment; a second
  // call at the same time adds nothing. The vanishing dots and the dancer
  // only work while something moves, so they move at speed 0 too.
  const double speed = mod(kIllusionLfoSpeed, base.speed);
  const double rate = s.shape == 3 ? 0.3 + speed * 1.5                        // radians a second
                    : s.shape == 5 ? 6.2831853 * (0.45 + speed * 1.2)         // turns a second
                    : speed * 1.5;
  s.t = moireFieldTime(cueId + "#illusion", animTime, rate);
  if (s.flip && (s.shape == 3 || s.shape == 5)) s.t = -s.t;
  if (s.shape == 5) {
    const double height = 0.5 + 0.45 * s.size;     // the figure, as a share of the short side
    const double reach = 0.6 + 0.8 * s.edge;       // the pose: how far the free limbs reach
    const float c = static_cast<float>(std::cos(s.t)), sn = static_cast<float>(std::sin(s.t));
    for (int k = 0; k < kIllusionLimbs; ++k) {
      const IllusionLimb& L = kIllusionDancer[k];
      float a[3] = {L.a[0], L.a[1], L.a[2]}, b[3] = {L.b[0], L.b[1], L.b[2]};
      if (L.reaches) {
        // Out from the hip or the shoulder, in proportion.
        const float anchorY = L.a[1] > 0.6f ? 0.71f : 0.44f;
        for (float* q : {a, b}) {
          q[0] *= static_cast<float>(reach);
          q[2] *= static_cast<float>(reach);
          q[1] = anchorY + (q[1] - anchorY) * static_cast<float>(reach);
        }
      }
      auto flat = [&](const float* q, float* out2) {
        out2[0] = static_cast<float>((q[0] * c + q[2] * sn) * height);
        out2[1] = static_cast<float>((0.52 - q[1]) * height);   // feet low, centred on the middle
      };
      flat(a, &s.limb[k][0]);
      flat(b, &s.limb[k][2]);
      s.limb[k][4] = static_cast<float>(L.r * height);
    }
  }
  return s;
}

// How much of a pixel an ellipse covers: 1 inside, 0 outside, a pixel's
// worth of ramp across the edge. (u, v) are pixels from its centre on its
// own axes; a and b its radii in pixels. (illusionCover in the shaders.)
inline float illusionEllipse(float u, float v, float a, float b) {
  const float f = (u * u) / (a * a) + (v * v) / (b * b);
  const float m = std::min(a, b);
  // Well inside or well outside: no square root. Only the one-pixel band at
  // the edge needs it, and that is a small share of the pixels.
  const float inner = std::max(0.0f, 1.0f - 0.5f / m), outer = 1.0f + 0.5f / m;
  if (f <= inner * inner) return 1.0f;
  if (f >= outer * outer) return 0.0f;
  return std::clamp((1.0f - std::sqrt(f)) * m + 0.5f, 0.0f, 1.0f);
}

// lround and floor are calls under MSVC; at 4K they were most of the frame.
inline std::uint8_t illusionByte(float c) {
  return static_cast<std::uint8_t>((c < 0.0f ? 0.0f : c > 255.0f ? 255.0f : c) + 0.5f);
}
inline long long illusionFloor(double v) {
  const long long i = static_cast<long long>(v);
  return i - (v < static_cast<double>(i) ? 1 : 0);
}

inline void illusionBlend(float* c, const std::array<std::uint8_t, 3>& ink, float cover) {
  for (std::size_t i = 0; i < 3; ++i) c[i] += (ink[i] - c[i]) * cover;
}
}  // namespace

void buildIllusion(DecodedFrame& frame, double animTime, const IllusionSettings& base,
                   const std::string& cueId) {
  const int W = frame.width, H = frame.height;
  if (W <= 0 || H <= 0) return;
  frame.format = FramePixelFormat::RGBA32;
  frame.pixels.resize(static_cast<std::size_t>(W) * static_cast<std::size_t>(H) * 4u);
  const IllusionStep st = illusionStep(base, animTime, cueId);
  const IllusionInks& ink = st.ink;
  const double S = static_cast<double>(std::min(W, H));
  const double cx = st.centreX * W, cy = st.centreY * H;
  const double t = st.t;
  std::uint8_t* out = frame.pixels.data();
  auto put = [out](std::size_t at, const float* c) {
    out[at] = illusionByte(c[0]);
    out[at + 1] = illusionByte(c[1]);
    out[at + 2] = illusionByte(c[2]);
    out[at + 3] = 255;
  };
  auto fill = [](float* c, const std::array<std::uint8_t, 3>& ink3) {
    for (std::size_t i = 0; i < 3; ++i) c[i] = ink3[i];
  };

  if (st.shape == 0 && st.angle != 0.0) {
    // ---- Drift field, TURNED round its centre ----------------------------------
    // Each pixel is turned back into the field's own frame and drawn from
    // the shape nearest it there -- illusionMain's arithmetic, line for line,
    // so the card and this agree. (The shape-by-shape drawing below assumes
    // the honeycomb's rows run across the screen, which a turned field's do
    // not.)
    const float Sf = static_cast<float>(S);
    const float pitch = Sf / (6.0f + static_cast<float>(st.count) * 34.0f);
    const float rowH = pitch * 0.866f;
    const float rx = pitch * 0.5f * (0.45f + 0.55f * static_cast<float>(st.size));
    const float aspect = st.form == 0 ? 0.53f : (st.form == 1 ? 0.75f : 1.0f);
    const float ry = rx * aspect;
    const float e = rx * (0.05f + 0.3f * static_cast<float>(st.edge));
    const float cxf = static_cast<float>(cx), cyf = static_cast<float>(cy), tf = static_cast<float>(t);
    const float cr = static_cast<float>(std::cos(st.angle)), sr = static_cast<float>(std::sin(st.angle));
    const std::array<std::uint8_t, 3> black {0, 0, 0}, white {255, 255, 255};
    // Each shape's turn, worked out once per shape rather than per pixel
    // (three trig calls a pixel were most of the frame): the screen's four
    // corners in the field's frame bound the rows and columns any pixel can
    // reach, one either side for the nearest-centre search.
    float qMinX = 1e30f, qMaxX = -1e30f, qMinY = 1e30f, qMaxY = -1e30f;
    for (const float px : {0.0f, static_cast<float>(W)}) {
      for (const float py : {0.0f, static_cast<float>(H)}) {
        const float ox = px - cxf, oy = py - cyf;
        const float qx = cxf + ox * cr + oy * sr, qy = cyf - ox * sr + oy * cr;
        qMinX = std::min(qMinX, qx); qMaxX = std::max(qMaxX, qx);
        qMinY = std::min(qMinY, qy); qMaxY = std::max(qMaxY, qy);
      }
    }
    const int rLo = static_cast<int>(std::floor((qMinY - 0.5f) / rowH)) - 1;
    const int rHi = static_cast<int>(std::floor((qMaxY - 0.5f) / rowH)) + 3;
    const int cLo = static_cast<int>(std::floor(qMinX / pitch)) - 2;
    const int cHi = static_cast<int>(std::ceil(qMaxX / pitch)) + 3;
    const int tRows = rHi - rLo + 1, tCols = cHi - cLo + 1;
    std::vector<float> turnCos(static_cast<std::size_t>(tRows) * static_cast<std::size_t>(tCols));
    std::vector<float> turnSin(turnCos.size());
    for (int r = rLo; r <= rHi; ++r) {
      for (int c = cLo; c <= cHi; ++c) {
        const float off = ((r - 1) & 1) != 0 ? pitch * 0.5f : 0.0f;
        const float ddx = static_cast<float>(c - 1) * pitch + off - cxf, ddy = static_cast<float>(r - 1) * rowH - cyf;
        const float radial = std::atan2(ddy, ddx);
        float a = st.flow == 0 ? radial + 1.5707963f
                : (st.flow == 1 ? radial : (st.flow == 2 ? radial + 3.14159265f : std::sin(ddy / Sf * 12.0f + tf) * 1.2f));
        if (st.flow != 3) a += tf;
        if (st.flip) a += 3.14159265f;
        const std::size_t at = static_cast<std::size_t>(r - rLo) * static_cast<std::size_t>(tCols) + static_cast<std::size_t>(c - cLo);
        turnCos[at] = std::cos(a);
        turnSin[at] = std::sin(a);
      }
    }
    deckboy::effects::detail::parallelRows(H, W * 8, [&](int y0, int y1) {
      for (int y = y0; y < y1; ++y) {
        for (int x = 0; x < W; ++x) {
          const float ox = x + 0.5f - cxf, oy = y + 0.5f - cyf;
          const float qx = cxf + ox * cr + oy * sr, qy = cyf - ox * sr + oy * cr;
          const int r0 = static_cast<int>(std::floor((qy - 0.5f) / rowH)) + 1;
          float bestD = 1e30f, bx = 0.0f, by = 0.0f;
          int br = r0, bc = 1;
          for (int r = r0 - 1; r <= r0 + 1; ++r) {
            const float off = ((r - 1) & 1) != 0 ? pitch * 0.5f : 0.0f;
            const float fc = (qx - off) / pitch;
            const int c = static_cast<int>((fc < 0.0f ? -1.0f : 1.0f) * std::floor(std::fabs(fc) + 0.5f)) + 1;
            const float ex = static_cast<float>(c - 1) * pitch + off, ey = static_cast<float>(r - 1) * rowH;
            const float d = (qx - ex) * (qx - ex) + (qy - ey) * (qy - ey);
            if (d < bestD) { bestD = d; bx = ex; by = ey; br = r; bc = c; }
          }
          const std::size_t at = static_cast<std::size_t>(std::clamp(br - rLo, 0, tRows - 1)) * static_cast<std::size_t>(tCols) +
                                 static_cast<std::size_t>(std::clamp(bc - cLo, 0, tCols - 1));
          const float ca = turnCos[at], sa = turnSin[at];
          const float dx = qx - bx, dy = qy - by;
          const float u = dx * ca + dy * sa, v = -dx * sa + dy * ca;
          float col[3];
          fill(col, ink.ground);
          illusionBlend(col, black, illusionEllipse(u - e, v, rx, ry));
          illusionBlend(col, white, illusionEllipse(u + e, v, rx, ry));
          illusionBlend(col, ink.body, illusionEllipse(u, v, rx * 0.97f, ry * 0.85f));
          if (st.form == 3) illusionBlend(col, ink.ground, illusionEllipse(u, v, rx * 0.45f, ry * 0.45f));
          put((static_cast<std::size_t>(y) * static_cast<std::size_t>(W) + static_cast<std::size_t>(x)) * 4u, col);
        }
      }
    });
    return;
  } else if (st.shape == 0) {
    // ---- Drift field ---------------------------------------------------------
    const double across = 6.0 + st.count * 34.0;         // shapes across the short side
    const double pitch = S / across;
    const double rowH = pitch * 0.866;                    // a honeycomb: six neighbours a pitch away
    const float rx = static_cast<float>(pitch * 0.5 * (0.45 + 0.55 * st.size));
    static const float kAspect[kIllusionFormCount] = {0.53f, 0.75f, 1.0f, 1.0f};
    const float ry = rx * kAspect[st.form];
    const float e = rx * static_cast<float>(0.05 + 0.3 * st.edge);   // how far each crescent shows
    const int rows = static_cast<int>(H / rowH) + 3;
    const int cols = static_cast<int>(W / pitch) + 3;
    std::vector<float> cosA(static_cast<std::size_t>(rows) * static_cast<std::size_t>(cols)), sinA(cosA.size());
    for (int r = 0; r < rows; ++r) {
      for (int c = 0; c < cols; ++c) {
        const double x = (c - 1) * pitch + (((r - 1) & 1) ? pitch * 0.5 : 0.0);
        const double y = (r - 1) * rowH;
        const double dx = x - cx, dy = y - cy;
        const double radial = std::atan2(dy, dx);
        double a = st.flow == 0 ? radial + 1.5707963 : st.flow == 1 ? radial : st.flow == 2 ? radial + 3.14159265
                 : std::sin(dy / S * 12.0 + t) * 1.2;
        if (st.flow != 3) a += t;
        if (st.flip) a += 3.14159265;
        const std::size_t at = static_cast<std::size_t>(r) * static_cast<std::size_t>(cols) + static_cast<std::size_t>(c);
        cosA[at] = static_cast<float>(std::cos(a));
        sinA[at] = static_cast<float>(std::sin(a));
      }
    }
    const std::array<std::uint8_t, 3> black {0, 0, 0}, white {255, 255, 255};   // the mechanism, always
    const float reach = rx + e + 1.0f;
    // Inside half a pitch a pixel is this shape's whatever the neighbours;
    // past it, a neighbour nearer than its own centre takes it.
    const double own2 = pitch * pitch * 0.25;
    const double nbX[6] = {pitch, -pitch, pitch * 0.5, -pitch * 0.5, pitch * 0.5, -pitch * 0.5};
    const double nbY[6] = {0.0, 0.0, rowH, rowH, -rowH, -rowH};
    deckboy::effects::detail::parallelRows(H, W * 2, [&](int y0, int y1) {
      for (int y = y0; y < y1; ++y) {
        std::uint8_t* row = out + static_cast<std::size_t>(y) * static_cast<std::size_t>(W) * 4u;
        for (int x = 0; x < W; ++x) {
          row[x * 4] = ink.ground[0];
          row[x * 4 + 1] = ink.ground[1];
          row[x * 4 + 2] = ink.ground[2];
          row[x * 4 + 3] = 255;
        }
      }
      const int rFirst = std::max(0, static_cast<int>(std::floor((y0 - reach) / rowH)) + 1);
      const int rLast = std::min(rows - 1, static_cast<int>(std::ceil((y1 + reach) / rowH)) + 1);
      for (int r = rFirst; r <= rLast; ++r) {
        const double off = ((r - 1) & 1) ? pitch * 0.5 : 0.0;
        const double ey = (r - 1) * rowH;
        const int ya = std::max(y0, static_cast<int>(std::floor(ey - reach)));
        const int yb = std::min(y1 - 1, static_cast<int>(std::ceil(ey + reach)));
        if (ya > yb) continue;
        for (int c = 0; c < cols; ++c) {
          const double ex = (c - 1) * pitch + off;
          const int xa = std::max(0, static_cast<int>(std::floor(ex - reach)));
          const int xb = std::min(W - 1, static_cast<int>(std::ceil(ex + reach)));
          if (xa > xb) continue;
          const std::size_t at = static_cast<std::size_t>(r) * static_cast<std::size_t>(cols) + static_cast<std::size_t>(c);
          const float ca = cosA[at], sa = sinA[at];
          for (int y = ya; y <= yb; ++y) {
            const double pyd = y + 0.5 - ey;
            const float dy = static_cast<float>(pyd);
            std::uint8_t* row = out + static_cast<std::size_t>(y) * static_cast<std::size_t>(W) * 4u;
            for (int x = xa; x <= xb; ++x) {
              const double pxd = x + 0.5 - ex;
              const float dx = static_cast<float>(pxd);
              const float u = dx * ca + dy * sa, v = -dx * sa + dy * ca;
              if (std::fabs(v) > ry + 1.0f || std::fabs(u) > rx + e + 1.0f) continue;
              const double d2 = pxd * pxd + pyd * pyd;
              if (d2 > own2) {
                bool theirs = false;
                for (int k = 0; k < 6 && !theirs; ++k) {
                  const double qx = pxd - nbX[k], qy = pyd - nbY[k];
                  theirs = qx * qx + qy * qy < d2;
                }
                if (theirs) continue;
              }
              const float cbody = illusionEllipse(u, v, rx * 0.97f, ry * 0.85f);
              if (cbody >= 1.0f && st.form != 3) {
                std::uint8_t* px = row + static_cast<std::size_t>(x) * 4u;
                px[0] = ink.body[0];
                px[1] = ink.body[1];
                px[2] = ink.body[2];
                continue;
              }
              const float cb = illusionEllipse(u - e, v, rx, ry);
              const float cw = illusionEllipse(u + e, v, rx, ry);
              if (cb <= 0.0f && cw <= 0.0f && cbody <= 0.0f) continue;
              float col[3];
              fill(col, ink.ground);
              illusionBlend(col, black, cb);
              illusionBlend(col, white, cw);
              illusionBlend(col, ink.body, cbody);
              if (st.form == 3) illusionBlend(col, ink.ground, illusionEllipse(u, v, rx * 0.45f, ry * 0.45f));
              put((static_cast<std::size_t>(y) * static_cast<std::size_t>(W) + static_cast<std::size_t>(x)) * 4u, col);
            }
          }
        }
      }
    });
    return;
  }

  if (st.shape == 1) {
    // ---- Ouchi ---------------------------------------------------------------
    const double tw = S * (0.025 + 0.11 * st.size);       // a tile's length
    const double th = tw * (0.12 + 0.5 * st.count);       // and its thickness
    const float R = static_cast<float>(S * (0.08 + 0.4 * st.edge));
    // With speed up, the disc wanders a little round its place; its tiles go
    // with it, so it reads as a thing of its own.
    const double discX = cx + S * 0.04 * std::cos(t), discY = cy + S * 0.04 * std::sin(t * 1.3);
    const double invTh = 1.0 / th, invTw = 1.0 / tw;
    deckboy::effects::detail::parallelRows(H, W * 3, [&](int y0, int y1) {
      long long lastTile = -1;
      for (int y = y0; y < y1; ++y) {
        const double py = y + 0.5 - H * 0.5;
        const long long tileRow = illusionFloor(py * invTw);
        const bool clearOfDisc = std::fabs(y + 0.5 - discY) > R + 1.0;
        std::uint8_t* row = out + static_cast<std::size_t>(y) * static_cast<std::size_t>(W) * 4u;
        // A row clear of the disc is the row above it, down a tile.
        if (clearOfDisc && y > y0 && tileRow == lastTile) {
          std::memcpy(row, row - static_cast<std::size_t>(W) * 4u, static_cast<std::size_t>(W) * 4u);
          continue;
        }
        lastTile = clearOfDisc ? tileRow : -1;
        for (int x = 0; x < W; ++x) {
          const double px = x + 0.5 - W * 0.5;
          const bool down = ((illusionFloor(px * invTh) + tileRow) & 1) != 0;
          float col[3];
          fill(col, down ? ink.dark : ink.light);
          const float ux = static_cast<float>(x + 0.5 - discX), uy = static_cast<float>(y + 0.5 - discY);
          const float cover = std::fabs(ux) > R + 1.0f || std::fabs(uy) > R + 1.0f ? 0.0f : illusionEllipse(ux, uy, R, R);
          if (cover > 0.0f) {
            const bool across = ((illusionFloor(ux * invTw) + illusionFloor(uy * invTh)) & 1) != 0;
            illusionBlend(col, across ? ink.dark : ink.light, cover);
          }
          put((static_cast<std::size_t>(y) * static_cast<std::size_t>(W) + static_cast<std::size_t>(x)) * 4u, col);
        }
      }
    });
    return;
  }

  if (st.shape == 3) {
    // ---- Vanishing dots (motion-induced blindness) ---------------------------
    // Crosses on a grid that turns round the centre, three still dots, and a
    // point to look at. Stare at the point: the dots go, one or two at a time,
    // and come back.
    const double pitch = S / (4.0 + st.count * 20.0);
    const float arm = static_cast<float>(pitch * (0.15 + 0.3 * st.edge));
    const float thick = std::max(1.0f, arm * 0.28f);
    const float dotR = static_cast<float>(S * (0.008 + 0.03 * st.size));
    const double ca = std::cos(t), sa = std::sin(t);
    const double ring = S * 0.28;
    double dots[3][2];
    for (int k = 0; k < 3; ++k) {
      const double a = -1.5707963 + k * 2.0943951;
      dots[k][0] = cx + ring * std::cos(a);
      dots[k][1] = cy + ring * std::sin(a);
    }
    const double invPitch = 1.0 / pitch;
    deckboy::effects::detail::parallelRows(H, W * 3, [&](int y0, int y1) {
      for (int y = y0; y < y1; ++y) {
        const double qy = y + 0.5 - cy;
        // Only the dots (and the point) this row passes through are tested.
        bool rowDots[3];
        for (int k = 0; k < 3; ++k) rowDots[k] = std::fabs(y + 0.5 - dots[k][1]) <= dotR + 1.0;
        const bool rowPoint = std::fabs(qy) <= dotR + 1.0;
        // The turned grid, stepped along the row (in grid cells) rather than
        // turned per pixel. Most pixels are the ground: written as they are.
        const float pf = static_cast<float>(pitch);
        const float cu = static_cast<float>(ca * invPitch), cv = static_cast<float>(sa * invPitch);
        float uc = static_cast<float>(((0.5 - cx) * ca + qy * sa) * invPitch);
        float vc = static_cast<float>((-(0.5 - cx) * sa + qy * ca) * invPitch);
        std::uint8_t* row = out + static_cast<std::size_t>(y) * static_cast<std::size_t>(W) * 4u;
        for (int x = 0; x < W; ++x, uc += cu, vc -= cv) {
          const double qx = x + 0.5 - cx;
          const float ur = uc + 0.5f, vr = vc + 0.5f;
          const int ui = static_cast<int>(ur) - (ur < static_cast<float>(static_cast<int>(ur)) ? 1 : 0);
          const int vi = static_cast<int>(vr) - (vr < static_cast<float>(static_cast<int>(vr)) ? 1 : 0);
          const float lu = std::fabs(uc - static_cast<float>(ui)) * pf;
          const float lv = std::fabs(vc - static_cast<float>(vi)) * pf;
          const bool nearDot = (rowDots[0] || rowDots[1] || rowDots[2] || rowPoint);
          if (!nearDot && (lu > arm + 0.5f || lv > arm + 0.5f) &&
              (lu > thick * 0.5f + 0.5f && lv > thick * 0.5f + 0.5f)) {
            std::uint8_t* px = row + static_cast<std::size_t>(x) * 4u;
            px[0] = ink.dark[0];
            px[1] = ink.dark[1];
            px[2] = ink.dark[2];
            px[3] = 255;
            continue;
          }
          const float across = std::clamp(arm - lu + 0.5f, 0.0f, 1.0f) * std::clamp(thick * 0.5f - lv + 0.5f, 0.0f, 1.0f);
          const float down = std::clamp(arm - lv + 0.5f, 0.0f, 1.0f) * std::clamp(thick * 0.5f - lu + 0.5f, 0.0f, 1.0f);
          float col[3];
          fill(col, ink.dark);
          illusionBlend(col, ink.grid, std::max(across, down));
          for (int k = 0; k < 3; ++k) {
            if (!rowDots[k]) continue;
            const float dx = static_cast<float>(x + 0.5 - dots[k][0]), dy = static_cast<float>(y + 0.5 - dots[k][1]);
            if (std::fabs(dx) <= dotR + 1.0f && std::fabs(dy) <= dotR + 1.0f)
              illusionBlend(col, ink.dots, illusionEllipse(dx, dy, dotR, dotR));
          }
          if (rowPoint) {
            const float fx = static_cast<float>(qx), fy = static_cast<float>(qy);
            if (std::fabs(fx) <= dotR + 1.0f)
              illusionBlend(col, ink.light, illusionEllipse(fx, fy, dotR * 0.6f, dotR * 0.6f));
          }
          put((static_cast<std::size_t>(y) * static_cast<std::size_t>(W) + static_cast<std::size_t>(x)) * 4u, col);
        }
      }
    });
    return;
  }

  if (st.shape == 4) {
    // ---- Scintillating grid --------------------------------------------------
    // Grey streets between dark squares, a light disc at every crossing. Dark
    // dots flicker in the discs you are not looking at; none is there.
    const double pitch = S / (4.0 + st.count * 20.0);
    const float bar = static_cast<float>(pitch * (0.06 + 0.25 * st.edge));
    const float disc = bar * static_cast<float>(0.5 + 0.4 * st.size);
    const double drift = t * pitch * 0.3;   // speed slides the grid diagonally
    std::array<std::uint8_t, 3> grey {};
    for (std::size_t i = 0; i < 3; ++i) grey[i] = illusionByte(static_cast<float>(ink.light[i] * st.tone));
    deckboy::effects::detail::parallelRows(H, W * 2, [&](int y0, int y1) {
      for (int y = y0; y < y1; ++y) {
        const double qy = y + 0.5 - cy + drift;
        const float ly = static_cast<float>(std::fabs(qy - pitch * illusionFloor(qy / pitch + 0.5)));
        for (int x = 0; x < W; ++x) {
          const double qx = x + 0.5 - cx + drift;
          const float lx = static_cast<float>(std::fabs(qx - pitch * illusionFloor(qx / pitch + 0.5)));
          float col[3];
          fill(col, ink.dark);
          illusionBlend(col, grey, std::clamp(bar * 0.5f - std::min(lx, ly) + 0.5f, 0.0f, 1.0f));
          if (lx <= disc + 1.0f && ly <= disc + 1.0f) illusionBlend(col, ink.light, illusionEllipse(lx, ly, disc, disc));
          put((static_cast<std::size_t>(y) * static_cast<std::size_t>(W) + static_cast<std::size_t>(x)) * 4u, col);
        }
      }
    });
    return;
  }

  if (st.shape == 5) {
    // ---- Spinning dancer -----------------------------------------------------
    // A flat silhouette turning in place. Nothing in it says which way: half
    // a room sees it go one way, half the other, and it can flip as you watch.
    const float Sf = static_cast<float>(S);
    float minX = 1e9f, maxX = -1e9f, minY = 1e9f, maxY = -1e9f;
    for (const auto& L : st.limb) {
      minX = std::min({minX, L[0] - L[4], L[2] - L[4]});
      maxX = std::max({maxX, L[0] + L[4], L[2] + L[4]});
      minY = std::min({minY, L[1] - L[4], L[3] - L[4]});
      maxY = std::max({maxY, L[1] + L[4], L[3] + L[4]});
    }
    const int bx0 = std::max(0, static_cast<int>(std::floor(cx + minX * Sf)) - 2);
    const int bx1 = std::min(W, static_cast<int>(std::ceil(cx + maxX * Sf)) + 2);
    (void) minY;
    (void) maxY;
    deckboy::effects::detail::parallelRows(H, W * 2, [&](int y0, int y1) {
      for (int y = y0; y < y1; ++y) {
        const float py = static_cast<float>((y + 0.5 - cy) / S);
        // The limbs this row crosses (a pixel of ramp either side), and the
        // span of the row they cover; every other pixel is the ground.
        int active[kIllusionLimbs];
        int nActive = 0;
        float spanLo = 1e9f, spanHi = -1e9f;
        const float px1 = 1.0f / Sf;
        for (int k = 0; k < kIllusionLimbs; ++k) {
          const auto& L = st.limb[k];
          if (py < std::min(L[1], L[3]) - L[4] - px1 || py > std::max(L[1], L[3]) + L[4] + px1) continue;
          active[nActive++] = k;
          spanLo = std::min({spanLo, L[0] - L[4], L[2] - L[4]});
          spanHi = std::max({spanHi, L[0] + L[4], L[2] + L[4]});
        }
        const int xa = std::max(bx0, static_cast<int>(std::floor(cx + spanLo * Sf)) - 2);
        const int xb = std::min(bx1, static_cast<int>(std::ceil(cx + spanHi * Sf)) + 2);
        for (int x = 0; x < W; ++x) {
          float col[3];
          fill(col, ink.light);
          if (nActive > 0 && x >= xa && x < xb) {
            const float px = static_cast<float>((x + 0.5 - cx) / S);
            float cover = 0.0f;
            for (int n = 0; n < nActive; ++n) {
              const auto& L = st.limb[active[n]];
              const float ax = px - L[0], ay = py - L[1], dx = L[2] - L[0], dy = L[3] - L[1];
              const float len2 = dx * dx + dy * dy;
              const float h = len2 > 0.0f ? std::clamp((ax * dx + ay * dy) / len2, 0.0f, 1.0f) : 0.0f;
              const float ex = ax - dx * h, ey = ay - dy * h;
              const float dist = (std::sqrt(ex * ex + ey * ey) - L[4]) * Sf;   // pixels outside the limb
              cover = std::max(cover, std::clamp(0.5f - dist, 0.0f, 1.0f));
              if (cover >= 1.0f) break;
            }
            illusionBlend(col, ink.dark, cover);
          }
          put((static_cast<std::size_t>(y) * static_cast<std::size_t>(W) + static_cast<std::size_t>(x)) * 4u, col);
        }
      }
    });
    return;
  }

  // ---- Cafe wall -------------------------------------------------------------
  const double T = S * (0.04 + 0.16 * st.size);            // a tile
  const double mortar = T * (0.01 + 0.12 * st.edge);
  // Row r is shifted by d * {0, 1, 2, 1}[r % 4]: the classic wedge. Speed
  // swings the shift back and forth, so the rows bend and straighten.
  const double d = st.count * T * 0.5 * std::cos(t);
  std::array<std::uint8_t, 3> grey {};
  for (std::size_t i = 0; i < 3; ++i) grey[i] = illusionByte(static_cast<float>(ink.light[i] * st.tone));
  deckboy::effects::detail::parallelRows(H, W * 2, [&](int y0, int y1) {
    static const int kWedge[4] = {0, 1, 2, 1};
    long long lastRow = -1;
    float lastMortar = -1.0f;
    for (int y = y0; y < y1; ++y) {
      const double py = y + 0.5 - H * 0.5;
      const long long r = illusionFloor(py / T);
      const double within = py - static_cast<double>(r) * T;
      const double shift = d * kWedge[((r % 4) + 4) % 4];
      // The mortar line, with a pixel of ramp so a thin one stays even.
      const double toEdge = std::min(within, T - within);
      const float mortarCover = static_cast<float>(std::clamp(mortar * 0.5 - toEdge + 0.5, 0.0, 1.0));
      std::uint8_t* row = out + static_cast<std::size_t>(y) * static_cast<std::size_t>(W) * 4u;
      // The same tile row and the same mortar: the row above, copied.
      if (y > y0 && r == lastRow && mortarCover == lastMortar) {
        std::memcpy(row, row - static_cast<std::size_t>(W) * 4u, static_cast<std::size_t>(W) * 4u);
        continue;
      }
      lastRow = r;
      lastMortar = mortarCover;
      for (int x = 0; x < W; ++x) {
        const double px = x + 0.5 - W * 0.5 - shift;
        const bool dark = (illusionFloor(px / T) & 1) == 0;
        float col[3];
        fill(col, dark ? ink.dark : ink.light);
        if (mortarCover > 0.0f) illusionBlend(col, grey, mortarCover);
        put((static_cast<std::size_t>(y) * static_cast<std::size_t>(W) + static_cast<std::size_t>(x)) * 4u, col);
      }
    }
  });
}

// planIllusionSource - one moment of an Illusion for the card
// (gpu_effects.hlsl illusionMain): the numbers illusionStep works out, which
// the kernel draws at whatever size it is asked for. tab: the four inks (dark,
// light, body, ground; 0-255), then size, count, edge, centre x, centre y,
// tone and the clock; 19-24 the vanishing dots' two inks; 25 the dancer's
// limb count and from 32 its limbs, five floats each. i: shape, form, flow, flip.
static bool planIllusionSource(const Cue& cue, double animTime, int width, int height,
                               deckboy::gpu::SourcePlan& plan) {
  static std::atomic<std::uint64_t> moments {0};
  const IllusionStep st = illusionStep(cue.illusion, animTime, cue.id);
  plan.kind = deckboy::gpu::SourcePlan::Illusion;
  plan.width = width;
  plan.height = height;
  plan.srcW = 2;   // nothing traced: the runner's buffers stay a token size
  plan.srcH = 2;
  plan.moment = ++moments;
  plan.i[0] = st.shape;
  plan.i[1] = st.form;
  plan.i[2] = st.flow;
  plan.i[3] = st.flip ? 1 : 0;
  const std::array<std::uint8_t, 3>* inks[4] = {&st.ink.dark, &st.ink.light, &st.ink.body, &st.ink.ground};
  for (int k = 0; k < 4; ++k) {
    for (int c = 0; c < 3; ++c) plan.tab[k * 3 + c] = static_cast<float>((*inks[k])[static_cast<std::size_t>(c)]);
  }
  plan.tab[12] = static_cast<float>(st.size);
  plan.tab[13] = static_cast<float>(st.count);
  plan.tab[14] = static_cast<float>(st.edge);
  plan.tab[15] = static_cast<float>(st.centreX);
  plan.tab[16] = static_cast<float>(st.centreY);
  plan.tab[17] = static_cast<float>(st.tone);
  plan.tab[18] = static_cast<float>(st.t);
  for (int c = 0; c < 3; ++c) {
    plan.tab[19 + c] = static_cast<float>(st.ink.dots[static_cast<std::size_t>(c)]);
    plan.tab[22 + c] = static_cast<float>(st.ink.grid[static_cast<std::size_t>(c)]);
  }
  plan.tab[25] = static_cast<float>(kIllusionLimbs);
  plan.tab[26] = static_cast<float>(st.angle);
  for (int k = 0; k < kIllusionLimbs; ++k) {
    for (int c = 0; c < 5; ++c) plan.tab[32 + k * 5 + c] = st.limb[k][c];
  }
  return true;
}

// THE SUTEKH TIME TUNNELLER (engine/sutekh_tunneller.hpp). One state per
// cue AND size: the desk's small row picture is drawn on its own thread at
// its own moments, and sharing the output's state would make the tunnel jump
// between two clocks. A second call at the same moment and size (the preview
// beside the output) gets the frame already made rather than moving the
// tunnel on twice.
// cue id -> (where it is, the picture's pixel count, when), for the desk.
struct SutekhWhere {
  double pos = -1.0;
  int a = 0, b = 0;      // the machines it is between (not next to each other on a random route)
  double w = 0.0;        // how far from a to b
  long long pixels = 0;
  std::chrono::steady_clock::time_point at {};
};
std::mutex& sutekhWhereMutex() { static std::mutex m; return m; }
std::map<std::string, SutekhWhere>& sutekhWhere() { static std::map<std::string, SutekhWhere> m; return m; }

// The biggest picture of the cue is the one on air; a row picture or the
// desk's small copy must not say where IT is. The card's plan says it too,
// since with the card drawing the output no CPU picture of it may be made.
void noteSutekhWhere(const std::string& cueId, const deckboy::sutekh::Where& where, long long px) {
  const auto now = std::chrono::steady_clock::now();
  std::lock_guard<std::mutex> whereLock(sutekhWhereMutex());
  SutekhWhere& w = sutekhWhere()[cueId];
  if (px >= w.pixels || now - w.at > std::chrono::seconds(2)) {
    w.pos = where.pos;
    w.a = where.a;
    w.b = where.b;
    w.w = where.w;
    w.pixels = px;
    w.at = now;
  }
}

// The cue's settings as the tunneller's controls: one place, for the CPU
// picture and the card's plan alike. The dice come from the cue's id, so the
// desk's picture and the card's take the same random route.
deckboy::sutekh::Controls sutekhControls(const SutekhSettings& set, const std::string& cueId) {
  deckboy::sutekh::Controls c;
  std::uint32_t h = 2166136261u;
  for (unsigned char ch : cueId) h = (h ^ ch) * 16777619u;
  c.seed = h;
  c.year = set.machine / std::max(1.0, kSutekhMachines - 1.0);
  c.travel = set.travel;
  c.linger = set.linger;
  c.glide = set.glide;
  c.from = set.from;
  c.to = set.to;
  c.bounce = set.bounce;
  c.speed = set.speed;
  c.scale = set.scale;
  c.colour = set.colour;
  c.feedback = set.feedback;
  c.listens = set.listens;
  c.bright = set.bright;
  c.detail = set.detail;
  // Each machine's own controls; `set` outlives every use of `c`.
  if (set.tweak.size() == static_cast<std::size_t>(kSutekhMachines) * kSutekhTweakStride) c.tweak = set.tweak.data();
  return c;
}

// The programme's sound now: its level and its latest samples (in `wave`).
deckboy::sutekh::Audio sutekhAudioNow(std::vector<float>& wave) {
  deckboy::effects::readProgramWave(wave);
  deckboy::sutekh::Audio audio;
  audio.level = deckboy::effects::readLfoClock().audio01;
  audio.wave = wave.size() > 1 ? wave.data() : nullptr;
  audio.count = static_cast<int>(wave.size());
  return audio;
}

void buildSutekh(DecodedFrame& frame, double animTime, const SutekhSettings& set, const std::string& cueId) {
  const int W = frame.width, H = frame.height;
  if (W <= 0 || H <= 0) return;
  frame.format = FramePixelFormat::RGBA32;
  frame.pixels.resize(static_cast<std::size_t>(W) * static_cast<std::size_t>(H) * 4u);
  struct Kept {
    std::mutex mutex;
    deckboy::sutekh::State state;
    std::vector<std::uint8_t> last;
    double at = -1.0;
    SutekhSettings settings;
    bool drawn = false;
  };
  // Each cue-and-size keeps its own lock, so the desk's row picture (its own
  // thread, its own moments) never makes the output wait for it: under one
  // lock for all of them, the output's frame queued behind every small one.
  // The table's lock is held only to find the entry.
  static std::mutex tableMutex;
  static std::map<std::string, std::shared_ptr<Kept>> states;
  const std::string key = cueId + "#" + std::to_string(W) + "x" + std::to_string(H);
  std::shared_ptr<Kept> keptHere;
  {
    std::lock_guard<std::mutex> tableLock(tableMutex);
    if (states.size() > 16 && states.find(key) == states.end()) states.clear();
    std::shared_ptr<Kept>& slot = states[key];
    if (!slot) slot = std::make_shared<Kept>();
    keptHere = slot;
  }
  std::lock_guard<std::mutex> lock(keptHere->mutex);
  Kept& kept = *keptHere;
  if (kept.drawn && kept.at == animTime && kept.last.size() == frame.pixels.size() && kept.settings == set) {
    std::memcpy(frame.pixels.data(), kept.last.data(), kept.last.size());
    return;
  }
  // The same moment with other settings is a picture drawn at a fixed time
  // (the row's): no time passes for it to glide in, so start where it is set.
  if (kept.drawn && animTime <= kept.at && !(kept.settings == set)) kept.state = deckboy::sutekh::State{};
  kept.settings = set;
  kept.drawn = true;
  const deckboy::sutekh::Controls c = sutekhControls(set, cueId);
  static thread_local std::vector<float> wave;
  const deckboy::sutekh::Audio audio = sutekhAudioNow(wave);
  const deckboy::sutekh::Where where =
    deckboy::sutekh::render(kept.state, c, animTime, audio, W, H, frame.pixels.data(),
                            [](int height, int width, auto&& fn) {
                              deckboy::effects::detail::parallelRows(height, width, fn);
                            });
  noteSutekhWhere(cueId, where, static_cast<long long>(W) * H);
  kept.last = frame.pixels;
  kept.at = animTime;
}

double MediaEngine::sutekhPositionNow(const std::string& cueId) {
  std::lock_guard<std::mutex> lock(sutekhWhereMutex());
  const auto found = sutekhWhere().find(cueId);
  if (found == sutekhWhere().end() || std::chrono::steady_clock::now() - found->second.at > std::chrono::seconds(2)) {
    return -1.0;
  }
  return found->second.pos;
}

bool MediaEngine::sutekhLegNow(const std::string& cueId, int& a, int& b, double& w) {
  std::lock_guard<std::mutex> lock(sutekhWhereMutex());
  const auto found = sutekhWhere().find(cueId);
  if (found == sutekhWhere().end() || std::chrono::steady_clock::now() - found->second.at > std::chrono::seconds(2)) {
    return false;
  }
  a = found->second.a;
  b = found->second.b;
  w = found->second.w;
  return true;
}

void buildLumia(DecodedFrame& frame, double animTime, const LumiaSettings& base, const std::string& cueId) {
  buildLumiaAt(frame, animTime, base, cueId, frame.height >= 600 ? 2 : 1);
}

void MediaEngine::offerGpuSourceDesk(const std::vector<std::uint8_t>& rgba, int w, int h, std::uint64_t moment) {
  std::lock_guard<std::mutex> lock(gpuDeskMutex_);
  if ((moment & deckboy::optical::gpuMomentBase) != 0) {
    if (moment >= opticalDeskMoment_) {
      opticalDeskPixels_ = rgba;
      opticalDeskW_ = w;
      opticalDeskH_ = h;
      opticalDeskMoment_ = moment;
    }
    return;
  }
  if (moment < gpuDeskMoment_ && gpuDeskW_ == w && gpuDeskH_ == h) return;   // an older copy, late
  gpuDeskPixels_ = rgba;
  gpuDeskW_ = w;
  gpuDeskH_ = h;
  gpuDeskMoment_ = moment;
}

// THE TRACKER'S SONG (core/music_live.hpp) on the CPU: the clips each channel
// plays, tiled, at the moment its sound is coming out -- of this deck when
// this deck carries it, which is the usual case. The desk's picture, the
// file render's, and an output's when the card cannot draw it (planTracker).
static void composeTrackerFrame(DecodedFrame& frame) {
  auto& live = deckboy::music::Live::get();
  frame.pixels.resize(static_cast<std::size_t>(frame.width) * static_cast<std::size_t>(frame.height) * 4u);
  std::fill(frame.pixels.begin(), frame.pixels.end(), static_cast<std::uint8_t>(0));
  for (std::size_t i = 3; i < frame.pixels.size(); i += 4) frame.pixels[i] = 255;
  int x = 0, y = 0, fw = frame.width, fh = frame.height;
  // The moment is taken under the song's lock and drawn outside it: a chain of
  // picture effects must not hold up the sound.
  deckboy::music::DrawList moment;
  {
    std::lock_guard<std::mutex> lock(live.mutex());
    if (live.shape() == 0) deckboy::music::fitNineSixteen(frame.width, frame.height, x, y, fw, fh);
    moment = live.engine().drawList(live.heardTime(SDL_GetTicks()), fw, fh);
  }
  // What the effects remember, one for each size drawn: the desk's picture and
  // an output's are different sizes, and each must see its own last frame.
  static std::mutex memoryMutex;
  static std::map<std::pair<int, int>, deckboy::music::PictureMemory> memories;
  std::lock_guard<std::mutex> lock(memoryMutex);
  if (memories.size() > 6 && !memories.count({fw, fh})) memories.clear();
  deckboy::music::rasterDrawList(moment, frame.pixels.data() + (static_cast<std::size_t>(y) * static_cast<std::size_t>(frame.width) +
                                                                 static_cast<std::size_t>(x)) * 4u,
                                 frame.width * 4, &memories[{fw, fh}]);
}

// THE TRACKER'S SONG ON THE CARD (James, 2026-12-21: "All of these new things
// need to be on gpu as well"): the same moment, as the list of tiles the
// output's renderer draws at its full size (gpu_effects.cpp). The clip frames
// go to the card once each and stay while they are used.
static bool planTrackerSource(int width, int height, deckboy::gpu::SourcePlan& plan) {
  static std::atomic<std::uint64_t> moments {0};
  auto& live = deckboy::music::Live::get();
  std::lock_guard<std::mutex> lock(live.mutex());
  const double t = live.heardTime(SDL_GetTicks());
  int x = 0, y = 0, fw = width, fh = height;
  if (live.shape() == 0) deckboy::music::fitNineSixteen(width, height, x, y, fw, fh);
  plan.kind = deckboy::gpu::SourcePlan::Tracker;
  plan.width = width;
  plan.height = height;
  plan.srcW = width;
  plan.srcH = height;
  plan.moment = ++moments;
  plan.tracker = std::make_shared<const deckboy::music::DrawList>(live.engine().drawList(t, fw, fh));
  plan.trackerX = x;
  plan.trackerY = y;
  return true;
}

#include "engine/neon_drift_source.ipp"   // Neon Drift's clock, CPU picture and card plan

bool MediaEngine::awaitNeonDriftAssets(const Cue& cue, int timeoutMs) {
  const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
  for (;;) {
    const NeonMoment m = neonDriftMoment(cue.neonDrift, 0.0, false);
    bool all = true;
    auto done = [&](const std::shared_ptr<NeonLoaded>& a) { if (a && !a->done.load()) all = false; };
    done(m.picture);
    done(m.logo);
    for (const auto& a : m.models) done(a);
    if (all) return true;
    if (std::chrono::steady_clock::now() >= until) return false;
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
  }
}

void MediaEngine::buildGpuSourceDeskPicture(DecodedFrame& frame, const Cue& cue, double animTime) {
#ifdef DECKBOY_EXPERIMENTAL_LIQUID_GPU
  if(deckboy::liquid::known(normalizePatternTypeId(cue.path))){
    buildPatternFrameInto(frame,cue,animTime,frame.width,frame.height);return;
  }
#endif
  if (stripPatternMotionSuffix(normalizePatternTypeId(cue.path)) == "tracker") {
    composeTrackerFrame(frame);
    return;
  }
  if (normalizePatternTypeId(cue.path) == "isf") {
    // A shader has no CPU version: until the card's own copy comes back the
    // desk shows black, not a card that says the shader cannot run.
    frame.pixels.assign(static_cast<std::size_t>(frame.width) * static_cast<std::size_t>(frame.height) * 4u, 0);
    for (std::size_t i = 3; i < frame.pixels.size(); i += 4) frame.pixels[i] = 255;
    return;
  }
  if (normalizePatternTypeId(cue.path) == "swirl") {
    // Swirl's Echo, as the CPU path draws it, on the same clock.
    SwirlSettings swirl = cue.swirl;
    const double swirlTime = moireFieldTime(cue.id + "#swirl", animTime, std::clamp(swirl.speed, -3.0, 3.0));
    swirl.speed = 1.0;
    buildSwirl(frame, swirlTime, swirl);
    return;
  }
  if (normalizePatternTypeId(cue.path) == "optical-lab") {
    buildPatternFrameInto(frame, cue, animTime, frame.width, frame.height);
    return;
  }
  if (normalizePatternTypeId(cue.path) == "illusion") {
    // Every size is a share of the short side: this is the card's picture, small.
    buildIllusion(frame, animTime, cue.illusion, cue.id);
    return;
  }
  if (normalizePatternTypeId(cue.path) == "sutekh") {
    // The CPU's own picture at the desk's size (its own clock, by size).
    buildSutekh(frame, animTime, cue.sutekh, cue.id);
    return;
  }
  if (normalizePatternTypeId(cue.path) == "neondrift") {
    // The CPU's own picture at the desk's size, on the cue's one clock.
    buildNeonDrift(frame, animTime, cue.neonDrift, cue.id);
    return;
  }
  buildLumiaAt(frame, animTime, cue.lumia, cue.id, 1);
}

bool MediaEngine::patternMadeOnGpu(const std::string& patternPath) {
  const std::string base = stripPatternMotionSuffix(normalizePatternTypeId(patternPath));
#ifdef DECKBOY_EXPERIMENTAL_LIQUID_GPU
  if (deckboy::liquid::enabled(base) && base!="filament-trails") return true;
#ifdef DECKBOY_EXPERIMENTAL_FILAMENT_GPU
  if (deckboy::liquid::enabled(base) && base=="filament-trails") return true;
#endif
#endif
  return base == "lumia" || base == "isf" || base == "illusion" || base == "sutekh" || base == "tracker" ||
         base == "neondrift" || base == "optical-lab";
}

bool MediaEngine::cueGpuSourceFxEligible(const Cue& cue) {
#ifdef _WIN32
  if (cue.kind != CueKind::Pattern || !deckboy::effects::cueEffectStackActive(cue.effects) ||
      stripPatternMotionSuffix(normalizePatternTypeId(cue.path)) != "lumia") return false;
  for (const auto& fx : cue.effects) {
    if (fx.bypassed) continue;
    if (fx.kind != deckboy::effects::CueEffectKind::Ripple &&
        fx.kind != deckboy::effects::CueEffectKind::Glow) return false;
    for (const auto& lfo : fx.lfo) if (lfo.on) return false;
  }
  return true;
#else
  (void)cue;
  return false;
#endif
}

bool MediaEngine::cueMadeOnGpu(const Cue& cue) {
  if (patternMadeOnGpu(cue.path)) return true;
  // Swirl's Strata, Paint and Echo; the original Swirl stays on the CPU.
  return stripPatternMotionSuffix(normalizePatternTypeId(cue.path)) == "swirl" && cue.swirl.mode >= 1 &&
         cue.swirl.mode <= 3;
}

// planSwirlEchoSource - one moment of Swirl's Echo for the card
// (gpu_effects.hlsl swirlEchoMain): echoMomentFor, the numbers the CPU
// builder starts from, on the swirl's own clock (moireFieldTime, as the CPU
// path keeps it). The kernel draws them per pixel at whatever size it is
// asked for. tab: the frame's numbers, then the eyes and the palette
// (swirlEchoMain has the layout); i: the newest copy, the cells (unused), the bands.
static bool planSwirlEchoSource(const Cue& cue, double animTime, int width, int height,
                                deckboy::gpu::SourcePlan& plan) {
  static std::atomic<std::uint64_t> moments {0};
  const double swirlTime = moireFieldTime(cue.id + "#swirl", animTime, std::clamp(cue.swirl.speed, -3.0, 3.0));
  const double t = swirlTime * 0.9 + 40.0;   // buildSwirl's clock at speed 1
  const EchoMoment m = echoMomentFor(t, cue.swirl, width, height);
  plan.kind = deckboy::gpu::SourcePlan::SwirlEcho;
  plan.width = width;
  plan.height = height;
  plan.srcW = 2;   // nothing traced: the runner's buffers stay a token size
  plan.srcH = 2;
  plan.moment = ++moments;
  plan.i[0] = static_cast<std::int32_t>(m.newest);
  plan.i[1] = cue.swirl.cells;
  plan.i[2] = m.bands;
  const double head[10] = {m.frac, m.turn, m.zoom, m.eyeU, m.eyeV, m.marble, m.spin, m.phaseA, m.phaseB, m.hueDrift};
  for (int i = 0; i < 10; ++i) plan.tab[i] = static_cast<float>(head[i]);
  for (int e = 0; e < 2; ++e)
    for (int j = 0; j < 4; ++j) plan.tab[10 + e * 4 + j] = static_cast<float>(m.eye[e][j]);
  for (int k = 0; k < m.bands; ++k)
    for (int c = 0; c < 3; ++c) plan.tab[18 + k * 3 + c] = m.palette[k][c];
  return true;
}

// planSwirlStrataSource - one moment of Swirl's Strata for the card
// (gpu_effects.hlsl swirlStrataMain): strataFrameFor's layers, the numbers the
// CPU picture starts from, laid in `data` STRATA_STRIDE float4s apiece; the
// kernel traces each cell's ray through them as buildSwirlStrata does.
static bool planSwirlStrataSource(const Cue& cue, double animTime, int width, int height,
                                  deckboy::gpu::SourcePlan& plan) {
  static std::atomic<std::uint64_t> moments {0};
  constexpr int kStride = 5 + kStrataTable / 4;   // float4s a layer (STRATA_STRIDE)
  const double swirlTime = moireFieldTime(cue.id + "#swirl", animTime, std::clamp(cue.swirl.speed, -3.0, 3.0));
  const double t = swirlTime * 0.9 + 40.0;   // buildSwirl's clock at speed 1
  const int cw = std::min(width, std::clamp(cue.swirl.cells, 64, 960));
  const int ch = std::clamp((height * cw + width / 2) / width, 1, height);
  const StrataFrame frame = strataFrameFor(t, cue.swirl, cw, ch);
  plan.kind = deckboy::gpu::SourcePlan::SwirlStrata;
  plan.width = width;
  plan.height = height;
  // lumiaA holds srcW x srcH float4s: room for every layer, the same size
  // every moment so the buffers are made once.
  plan.srcW = 64;
  plan.srcH = (kStrataLayers * kStride + 63) / 64;
  plan.moment = ++moments;
  plan.i[0] = static_cast<std::int32_t>(frame.layers.size());
  plan.i[1] = cue.swirl.cells;
  plan.tab[0] = static_cast<float>(frame.shiftU);
  plan.tab[1] = static_cast<float>(frame.shiftV);
  plan.tab[2] = static_cast<float>(std::fmod(t * 0.35, 6.283185307179586));   // the light shafts' phase
  plan.data.assign(frame.layers.size() * kStride * 4, 0.0f);
  for (std::size_t k = 0; k < frame.layers.size(); ++k) {
    const StrataLayer& L = frame.layers[k];
    float* d = plan.data.data() + k * kStride * 4;
    const double head[20] = {L.c[0],  L.c[1],  L.c[2],  L.rMin, L.n[0],   L.n[1],   L.n[2],   L.rMax,
                             L.e1[0], L.e1[1], L.e1[2], L.rOut, L.e2[0],  L.e2[1],  L.e2[2],  L.inkw,
                             L.col[0], L.col[1], L.col[2], L.light};
    for (int i = 0; i < 20; ++i) d[i] = static_cast<float>(head[i]);
    for (int i = 0; i < kStrataTable; ++i) d[20 + i] = L.radius[i];
  }
  return true;
}

// planSwirlPaintSource - one moment of Swirl's Paint for the card
// (gpu_effects.hlsl swirlPaintMain): the palette, the controls and the
// clock's phases; the kernel paints each cell as buildSwirlPaint does.
static bool planSwirlPaintSource(const Cue& cue, double animTime, int width, int height,
                                 deckboy::gpu::SourcePlan& plan) {
  static std::atomic<std::uint64_t> moments {0};
  const double swirlTime = moireFieldTime(cue.id + "#swirl", animTime, std::clamp(cue.swirl.speed, -3.0, 3.0));
  const double t = swirlTime * 0.9 + 40.0;
  const SwirlSettings& s = cue.swirl;
  plan.kind = deckboy::gpu::SourcePlan::SwirlPaint;
  plan.width = width;
  plan.height = height;
  plan.srcW = 2;   // nothing traced: the runner's buffers stay a token size
  plan.srcH = 2;
  plan.moment = ++moments;
  plan.i[0] = s.cells;
  plan.i[1] = std::clamp(s.bands, 2, 8);
  const auto palette = swirlPalette(s, plan.i[1]);
  for (int k = 0; k < plan.i[1]; ++k)
    for (int c = 0; c < 3; ++c)
      plan.tab[k * 3 + c] = palette[static_cast<std::size_t>(k)][static_cast<std::size_t>(c)];
  constexpr double kTurn = 6.283185307179586;
  const double at[10] = {std::clamp(s.zoom, 0.25, 4.0), std::clamp(s.twist, 0.0, 4.0), std::clamp(s.flow, 0.0, 3.0),
                         std::clamp(s.centreX, 0.0, 1.0), std::clamp(s.centreY, 0.0, 1.0),
                         std::fmod(t * 0.12, kTurn), std::fmod(t * 0.43, kTurn), std::fmod(t * 0.37, kTurn),
                         std::fmod(t * 0.2, kTurn), std::fmod(t * 0.3, kTurn)};
  for (int i = 0; i < 10; ++i) plan.tab[24 + i] = static_cast<float>(at[i]);
  return true;
}

// A SHADER's plan (ISF): the compiled program, each input's value for this
// moment (oscillators applied), the clock and the frame number. False when
// the file cannot run, which leaves the cue its card (buildShaderCard).
static bool planIsfSource(const Cue& cue, double animTime, int width, int height,
                          deckboy::gpu::SourcePlan& plan, deckboy::isf::FrameClock* clock) {
  if (!std::isfinite(animTime)) return false;
  const auto shader = deckboy::isf::project_assets::loadBoundShader(cue.path, cue.isfProjectBinding);
  if (!shader || !shader->ok()) {
    if (clock) clock->reset();
    return false;
  }
  // One-shot callers without a frame clock have frame zero; the playing
  // engine and dumps explicitly own the state across logical moments.
  deckboy::isf::FrameClock oneShot;
  // Offline render workers deliberately do not listen to unrelated live audio.
  // A plan pins the spectrum for its logical moment and every output/desk copy.
  auto spectrum = shader->audioFftWidth && !deckboy::effects::lfoClockThreadOverride()
    ? deckboy::isf::spectrumHub().request() : std::shared_ptr<const deckboy::isf::SpectrumFrame>{};
  const auto moment = (clock ? *clock : oneShot).sample(cue.id, shader->id, animTime,
      std::time(nullptr), std::move(spectrum));
  static std::atomic<std::uint64_t> moments {0};
  plan.kind = deckboy::gpu::SourcePlan::Isf;
  plan.width = width;
  plan.height = height;
  plan.srcW = width;
  plan.srcH = height;
  plan.moment = ++moments;
  plan.shader = shader;
  deckboy::isf::cueValues(cue, *shader, plan.isfValues);
  plan.isfTime = moment.time;
  plan.isfDelta = moment.delta;
  plan.isfFrame = moment.frame;
  plan.isfGeneration = moment.generation;
  plan.isfDate = moment.date;
  plan.isfSpectrum = moment.spectrum;
  return true;
}

// planSutekhSource - one moment of the Sutekh Time Tunneller for the card
// (gpu_effects.hlsl sutekh*Main). The CPU moves the tunnel on and works out
// every number its pixels read (sutekh::stepFrame, the code the CPU picture
// runs), and draws the beam, which is three thousand points and no pixels;
// the card does the rest. Its own clock per cue, as Lumia's: the desk's CPU
// picture keeps another. The size is the one the CPU picture would be drawn
// at (half, while that is above 1200 rows): the scan lines, the blocks and
// the snow are a share of that size, and the output stretches it as before.
static bool planSutekhSource(const Cue& cue, double animTime, int width, int height,
                             deckboy::gpu::SourcePlan& plan) {
  while (height > 1200 && width % 2 == 0 && height % 2 == 0 && width / 2 >= 320 && height / 2 >= 180) {
    width /= 2;
    height /= 2;
  }
  struct Kept {
    deckboy::sutekh::State state;
    double at = -1.0;
    SutekhSettings settings;
    deckboy::gpu::SourcePlan plan;
  };
  static std::mutex mutex;
  static std::map<std::string, Kept> states;
  static std::uint64_t moments = 0;
  std::lock_guard<std::mutex> lock(mutex);
  const std::string key = cue.id + "#" + std::to_string(width) + "x" + std::to_string(height);
  if (states.size() > 16 && states.find(key) == states.end()) states.clear();
  Kept& kept = states[key];
  // The same moment again (a pause, the engine asking twice): the same plan,
  // so the card draws it again rather than moving the tunnel on.
  if (kept.plan.kind == deckboy::gpu::SourcePlan::Sutekh && kept.at == animTime && kept.settings == cue.sutekh) {
    plan = kept.plan;
    return true;
  }
  deckboy::sutekh::State& st = kept.state;
  if (kept.at >= 0.0 && animTime <= kept.at && !(kept.settings == cue.sutekh)) st = deckboy::sutekh::State {};
  const deckboy::sutekh::Controls c = sutekhControls(cue.sutekh, cue.id);
  static thread_local std::vector<float> wave;
  const deckboy::sutekh::Audio audio = sutekhAudioNow(wave);
  const deckboy::sutekh::Step sp = deckboy::sutekh::stepFrame(st, c, animTime, audio, width, height);
  const deckboy::sutekh::Numbers nums = deckboy::sutekh::numbersFor(sp);
  const deckboy::sutekh::Recipe& r = sp.F.r;

  plan = deckboy::gpu::SourcePlan {};
  plan.kind = deckboy::gpu::SourcePlan::Sutekh;
  plan.width = width;
  plan.height = height;
  plan.srcW = sp.IW;
  plan.srcH = sp.IH * 4;   // the buffers are four rasters each
  plan.moment = ++moments;
  plan.reset = sp.reset;
  plan.i[0] = (r.lines > 0.001f ? 1 : 0) | (r.glow > 0.001f ? 2 : 0) | (r.composite > 0.001f ? 4 : 0);
  plan.i[1] = nums.gap;
  plan.i[2] = nums.lineRows;
  plan.i[3] = std::max(1, sp.IH / 90);
  plan.seed = deckboy::sutekh::noiseSeed(st);
  deckboy::sutekh::packForCard(sp, nums, st, plan.tab);
  if (r.beam > 0.001f) {
    // drawBeam on the CPU, at the raster's size, into the state's own buffer.
    if (st.iw != sp.IW || st.ih != sp.IH) {
      st.iw = sp.IW;
      st.ih = sp.IH;
      st.beamBuf.assign(static_cast<std::size_t>(sp.IW) * sp.IH, 0.0f);
    }
    deckboy::sutekh::drawBeam(st, sp.F, audio, [](int h, int w, auto&& fn) {
      deckboy::effects::detail::parallelRows(h, w, fn);
    });
    plan.beam = st.beamBuf;
  }
  noteSutekhWhere(cue.id, sp.where, static_cast<long long>(width) * height);
  kept.at = animTime;
  kept.settings = cue.sutekh;
  kept.plan = plan;
  return true;
}

// planGpuSource - one moment of Lumia for the card (gpu_effects.hlsl
// lumia*Main and sourceMain). The CPU steps the clocks and works out every
// number (lumiaStep, the code the CPU trace runs); the card traces and draws.
// Its own clocks, per cue: the CPU trace of the same cue (the desk's picture)
// keeps its own, stepped by the same moments.
bool MediaEngine::planGpuSource(const Cue& cue, double animTime, int width, int height,
                                deckboy::gpu::SourcePlan& plan, deckboy::isf::FrameClock* isfClock, bool liquidIntegratedPhase, const deckboy::liquid::Settings* liveLiquid) {
  if (!cueMadeOnGpu(cue) || width < 2 || height < 2) return false;
#ifdef DECKBOY_EXPERIMENTAL_LIQUID_GPU
  const auto liquidType=stripPatternMotionSuffix(normalizePatternTypeId(cue.path));
#ifdef DECKBOY_EXPERIMENTAL_FILAMENT_GPU
  if (deckboy::liquid::enabled(liquidType) && liquidType=="filament-trails") {
    const double shrink=std::min({1.0,960.0/width,540.0/height});
    const int fw=std::max(2,int(std::round(width*shrink))),fh=std::max(2,int(std::round(height*shrink)));
    auto geometry=std::make_shared<deckboy::liquid::gpu::filament::Plan>();
    const auto settings=deckboy::liquid::forCue(liveLiquid?*liveLiquid:cue.liquid,cue.id);
    if (!deckboy::liquid::gpu::filament::make(settings,animTime,fw,fh,*geometry,liquidIntegratedPhase))return false;
    static std::atomic<std::uint64_t> filamentMoments{0};
    plan=deckboy::gpu::SourcePlan{};
    plan.kind=deckboy::gpu::SourcePlan::LiquidSources;plan.width=fw;plan.height=fh;plan.srcW=plan.srcH=2;
    // Disjoint moment range from four-mode plans: same shared lease/pool.
    plan.moment=0x8000000000000000ull | ++filamentMoments;plan.filament=std::move(geometry);
    return true;
  }
#endif
  if (deckboy::liquid::enabled(liquidType) && liquidType!="filament-trails") {
    auto params=std::make_shared<deckboy::liquid::gpu::Params>();
    const auto settings=deckboy::liquid::forCue(liveLiquid?*liveLiquid:cue.liquid,cue.id);
    const auto mode=static_cast<deckboy::liquid::Mode>(deckboy::liquid::modeFor(liquidType));
    if (!deckboy::liquid::gpu::make(mode,settings,animTime,width,height,*params,liquidIntegratedPhase))return false;
    static std::atomic<std::uint64_t> liquidMoments{0};
    plan=deckboy::gpu::SourcePlan{};
    plan.kind=deckboy::gpu::SourcePlan::LiquidSources;
    plan.width=width;plan.height=height;plan.srcW=plan.srcH=2;
    plan.moment=++liquidMoments;plan.liquid=std::move(params);
    // CPU preview is rendered at identical phase; no readback allocations.
    plan.deskW=plan.deskH=0;return plan.moment!=0;
  }
#else
  (void)liquidIntegratedPhase; (void)liveLiquid;
#endif
  if (plan.isfSpectrum && stripPatternMotionSuffix(normalizePatternTypeId(cue.path)) != "isf") plan.isfSpectrum.reset();
  if (stripPatternMotionSuffix(normalizePatternTypeId(cue.path)) == "swirl") {
    if (cue.swirl.mode == 1) return planSwirlStrataSource(cue, animTime, width, height, plan);
    if (cue.swirl.mode == 2) return planSwirlPaintSource(cue, animTime, width, height, plan);
    return planSwirlEchoSource(cue, animTime, width, height, plan);
  }
  if (stripPatternMotionSuffix(normalizePatternTypeId(cue.path)) == "optical-lab") {
    const auto shader = deckboy::optical::readyGpuShader();
    if (!shader) return false;
    static std::atomic<std::uint64_t> moments {deckboy::optical::gpuMomentBase};
    plan.kind = deckboy::gpu::SourcePlan::Isf;
    plan.width = plan.srcW = width;
    plan.height = plan.srcH = height;
    plan.moment = ++moments;
    plan.opticalGeneration = plan.moment;  // independent offline plan; live engine assigns the take generation
    plan.shader = shader;
    plan.isfValues = deckboy::optical::gpuValues(deckboy::optical::Moment(cue.opticalLab, animTime));
    plan.isfTime = plan.isfDelta = 0;
    plan.isfFrame = 0;
    return true;
  }
  if (stripPatternMotionSuffix(normalizePatternTypeId(cue.path)) == "isf") {
    return planIsfSource(cue, animTime, width, height, plan, isfClock);
  }
  if (stripPatternMotionSuffix(normalizePatternTypeId(cue.path)) == "illusion") {
    return planIllusionSource(cue, animTime, width, height, plan);
  }
  if (stripPatternMotionSuffix(normalizePatternTypeId(cue.path)) == "sutekh") {
    return planSutekhSource(cue, animTime, width, height, plan);
  }
  if (stripPatternMotionSuffix(normalizePatternTypeId(cue.path)) == "tracker") {
    return planTrackerSource(width, height, plan);
  }
  if (stripPatternMotionSuffix(normalizePatternTypeId(cue.path)) == "neondrift") {
    return planNeonDriftSource(cue, animTime, width, height, plan);
  }
  const int q = height >= 600 ? 2 : 1;
  static std::mutex mutex;
  static std::map<std::string, LumiaState> states;
  static std::uint64_t moments = 0;
  std::lock_guard<std::mutex> lock(mutex);
  const std::string key = cue.id + (q == 2 ? "#hi" : "#lo");
  if (states.size() > 16 && states.find(key) == states.end()) states.clear();
  LumiaState& st = states[key];
  const LumiaStep s = lumiaStep(st, animTime, cue.lumia, q);
  if (s.trace) st.moment = ++moments;

  plan.kind = deckboy::gpu::SourcePlan::Lumia;
  plan.width = width;
  plan.height = height;
  plan.srcW = s.SW;
  plan.srcH = s.SH;
  plan.moment = st.moment;
  plan.reset = s.reset;
  // ti: water rays across, down; prism rays across, down, beams; blur radii.
  plan.ti[0] = s.NW;
  plan.ti[1] = s.NH;
  plan.ti[2] = s.cols;
  plan.ti[3] = s.rows;
  plan.ti[4] = s.nb;
  plan.ti[5] = lumiaBoxRadius(s.accSpread);
  plan.ti[6] = lumiaBoxRadius(s.waterSpread);
  // tf: ripple size, the water's bend, its five phases; the jet (0: none);
  // the thresholds and gains; the halo, keep and add of the trail.
  const LumiaRipplePhases rp = lumiaRipplePhases(s.lt);
  const float tf[15] = {static_cast<float>(s.rs), static_cast<float>(s.k1), rp.t1, rp.t22, rp.t17, rp.t13, rp.t29,
                        s.jet > 0.01 ? static_cast<float>(s.jet) : 0.0f, s.raysW, s.raysP, s.waterGain,
                        s.prismGain, s.halo, s.keep, s.add};
  std::copy(std::begin(tf), std::end(tf), plan.tf);
  // beams, ten to a beam: its light, its bend, its phases and its jet's.
  for (int bi = 0; bi < s.nb; ++bi) {
    float* b = plan.beams + bi * 10;
    for (int c = 0; c < 3; ++c) b[c] = s.pal->c[bi][c] * 3.0f / s.nb * s.rayShare;
    b[3] = static_cast<float>(s.k2 * (1 + (bi - (s.nb - 1) / 2.0) / std::max(1, s.nb - 1) * s.split * 0.8));
    const LumiaLensyPhases bp = lumiaLensyPhases(s.lt + bi * 0.02);
    const LumiaLensyPhases jp = lumiaLensyPhases(s.lt * 1.3 + bi * 0.02);
    b[4] = bp.t06;
    b[5] = bp.t045;
    b[6] = bp.t03;
    b[7] = jp.t06;
    b[8] = jp.t045;
    b[9] = jp.t03;
  }
  // The draw: lumiaDraw's numbers.
  plan.i[0] = s.mode;
  plan.i[1] = s.mirrors;
  plan.i[2] = s.topBottom ? 1 : 0;
  plan.i[3] = 0;
  plan.f[0] = static_cast<float>(static_cast<double>(width) / height);
  plan.f[1] = static_cast<float>(std::cos(s.spinAt));
  plan.f[2] = static_cast<float>(std::sin(s.spinAt));
  plan.f[3] = static_cast<float>(s.lens * 0.55);
  plan.f[4] = static_cast<float>(s.gain);
  plan.f[5] = static_cast<float>(6 - s.lens * 3);
  for (int k = 0; k < 64; ++k) {
    const double tilt = k * s.angle * 0.35 * ((k & 1) ? -1 : 1);
    plan.tab[k * 2] = static_cast<float>(std::cos(tilt));
    plan.tab[k * 2 + 1] = static_cast<float>(std::sin(tilt));
  }
  return true;
}

// ---------------------------------------------------------------------------
// buildPortal - a swarm of particles melted into metaballs, each blob a window
// into deep space with a neon rim.
//
// Made after a Unity "VFX portal": particles born inside a circle, drifting
// out and growing then shrinking over their life, smooth-unioned so that
// neighbours melt into one shape, the edge drawn as a glowing line whose
// colour runs round the wheel, and a starfield through the middle. Outside the
// shapes it is TRANSPARENT, because the point of it is to sit on a layer over
// something else.
//
// THE DISTANCE FIELD IS COMPUTED SMALL AND SHADED LARGE. Every pixel against
// every blob is two million times eighteen smooth-mins a frame; a quarter-
// resolution grid is a sixteenth of that. The grid holds DISTANCE, not colour,
// and distance interpolates bilinearly without losing anything -- so the rim
// is still drawn at full resolution, one pixel sharp. (The CLAUDE.md rule: a
// field whose job is to be smooth can be computed small; sample it back
// bilinearly or it shows squares.)
//
// Deterministic in t. Every blob's life is a function of the clock and a hash
// of its index and generation, so the same t is the same picture: dumpable,
// and two outputs showing it cannot disagree.
// ---------------------------------------------------------------------------
namespace {

inline std::uint64_t portalHash(std::uint64_t x) {
  x += 0x9e3779b97f4a7c15ull;
  x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ull;
  x = (x ^ (x >> 27)) * 0x94d049bb133111ebull;
  return x ^ (x >> 31);
}

inline double portalRand(std::uint64_t seed, int k) {
  return static_cast<double>(portalHash(seed * 131ull + static_cast<std::uint64_t>(k)) >> 11) *
         (1.0 / 9007199254740992.0);
}

// Polynomial smooth minimum: the metaball melt. k is the distance over which
// two shapes start to merge; 0 is a hard union.
inline float portalSmin(float a, float b, float k) {
  if (k <= 0.0f) {
    return a < b ? a : b;
  }
  const float h = std::clamp(0.5f + 0.5f * (b - a) / k, 0.0f, 1.0f);
  return b + (a - b) * h - k * h * (1.0f - h);
}

// exp(-x*x) without the exp: close enough for a glow, and this runs for every
// pixel in the rim band.
inline float portalBell(float x) {
  const float x2 = x * x;
  return 1.0f / (1.0f + x2 + 0.5f * x2 * x2);
}

// Smooth value noise on a lattice, for the nebula inside. Two octaves.
inline float portalNoise(float x, float y, std::uint64_t salt) {
  auto lattice = [salt](int ix, int iy) {
    return static_cast<float>(portalRand(salt ^ (static_cast<std::uint64_t>(
             static_cast<std::uint32_t>(ix)) << 32 | static_cast<std::uint32_t>(iy)), 0));
  };
  float total = 0.0f;
  float amp = 0.65f;
  for (int octave = 0; octave < 2; ++octave) {
    const int ix = static_cast<int>(std::floor(x));
    const int iy = static_cast<int>(std::floor(y));
    const float fx = x - static_cast<float>(ix);
    const float fy = y - static_cast<float>(iy);
    const float sx = fx * fx * (3.0f - 2.0f * fx);
    const float sy = fy * fy * (3.0f - 2.0f * fy);
    const float a = lattice(ix, iy);
    const float b = lattice(ix + 1, iy);
    const float c = lattice(ix, iy + 1);
    const float d = lattice(ix + 1, iy + 1);
    total += amp * ((a + (b - a) * sx) + ((c + (d - c) * sx) - (a + (b - a) * sx)) * sy);
    x *= 2.03f;
    y *= 2.03f;
    amp *= 0.5f;
  }
  return total / 0.975f;
}

// The rim's colour wheel: green, yellow, pink, violet, blue, back to green,
// tabled. Shared by the Portal source and the Portal transition so the two are
// one look.
inline void portalWheel(float (&wheel)[256][3]) {
  static const float kStops[6][3] = {
    {60, 255, 80}, {255, 244, 90}, {255, 150, 228},
    {175, 125, 255}, {70, 120, 255}, {60, 255, 80},
  };
  for (int i = 0; i < 256; ++i) {
    const float u = static_cast<float>(i) / 256.0f * 5.0f;
    const int s = std::min(4, static_cast<int>(u));
    const float f = u - static_cast<float>(s);
    for (int c = 0; c < 3; ++c) {
      wheel[i][c] = kStops[s][c] + (kStops[s + 1][c] - kStops[s][c]) * f;
    }
  }
}

}  // namespace

void MediaEngine::buildPortal(DecodedFrame& frame, double t, const PortalSettings& in) {
  const int W = frame.width;
  const int H = frame.height;
  if (W <= 0 || H <= 0 || frame.pixels.size() < static_cast<std::size_t>(W) * H * 4u) {
    return;
  }
  const int blobs = std::clamp(in.blobs, 3, 48);
  const double size = std::clamp(in.size, 0.0, 1.0);
  const double blend = std::clamp(in.blend, 0.0, 1.0);
  const double outline = std::clamp(in.outline, 0.0, 1.0);
  const double speed = std::clamp(in.speed, 0.05, 4.0);
  const double hue = in.hue - std::floor(in.hue);

  const double unit = static_cast<double>(std::min(W, H));
  const double cx = W * 0.5;
  const double cy = H * 0.5;
  const double clock = t * speed;

  // ── THE PARTICLES ─────────────────────────────────────────────────────
  //
  // Each index is a slot that is reborn every `life` seconds as a new
  // generation, staggered so births are spread out rather than in waves.
  struct Blob { float x, y, r; };
  std::vector<Blob> live;
  live.reserve(static_cast<std::size_t>(blobs));
  const double life = 7.0;
  const double emitR = unit * 0.30;
  const double travel = unit * 0.20;
  const double maxR = unit * (0.045 + 0.16 * size);
  for (int i = 0; i < blobs; ++i) {
    const double at = clock / life + static_cast<double>(i) / blobs;
    const double generation = std::floor(at);
    const double age = at - generation;
    const std::uint64_t seed = portalHash(static_cast<std::uint64_t>(i) * 7919ull +
                                          static_cast<std::uint64_t>(
                                            static_cast<std::int64_t>(generation) + (1ll << 40)));
    const double angle0 = portalRand(seed, 1) * 6.283185307179586;
    const double born = std::sqrt(portalRand(seed, 2)) * emitR;
    // A slow sideways sway, so they drift in curves rather than rays.
    const double angle = angle0 + 0.55 * std::sin(clock * 0.6 + portalRand(seed, 3) * 6.283) * age;
    const double dist = born + travel * age * (0.4 + portalRand(seed, 4));
    // Size over life: up quickly, down slowly -- the same hump as the clip's
    // size-over-lifetime curve.
    const double hump = std::pow(std::sin(3.141592653589793 * std::pow(age, 0.7)), 0.8);
    const double r = maxR * (0.35 + 0.65 * portalRand(seed, 5)) * hump;
    if (r < 0.75) {
      continue;
    }
    live.push_back({static_cast<float>(cx + std::cos(angle) * dist),
                    static_cast<float>(cy + std::sin(angle) * dist),
                    static_cast<float>(r)});
  }

  // ── THE FIELD, SMALL ──────────────────────────────────────────────────
  const int step = unit >= 480.0 ? 4 : 2;
  const int gw = W / step + 2;
  const int gh = H / step + 2;
  std::vector<float> field(static_cast<std::size_t>(gw) * gh);
  std::vector<float> nebula(static_cast<std::size_t>(gw) * gh);
  const float meltK = static_cast<float>(unit * (0.004 + 0.13 * blend));
  // NOT `far`: that is a macro in the Windows headers, with near, min, max
  // and small, and a local by that name silently stops being C++ there.
  const float outOfReach = static_cast<float>(unit * 4.0);
  const float nebScale = static_cast<float>(3.2 / unit);
  const float nebDrift = static_cast<float>(t * 0.035);
  deckboy::effects::detail::parallelRows(gh, gw * 8, [&](int y0, int y1) {
    for (int gy = y0; gy < y1; ++gy) {
      const float py = static_cast<float>(gy * step);
      for (int gx = 0; gx < gw; ++gx) {
        const float px = static_cast<float>(gx * step);
        float d = outOfReach;
        for (const Blob& b : live) {
          const float dx = px - b.x;
          const float dy = py - b.y;
          const float di = std::sqrt(dx * dx + dy * dy) - b.r;
          if (di < d + meltK) {
            d = portalSmin(d, di, meltK);
          }
        }
        const std::size_t at = static_cast<std::size_t>(gy) * gw + gx;
        field[at] = d;
        nebula[at] = portalNoise(px * nebScale + nebDrift, py * nebScale, 0x5eedull);
      }
    }
  });

  // ── THE RIM'S COLOURS ─────────────────────────────────────────────────
  //
  // Green, yellow, pink, violet, blue, back to green -- a wheel, tabled, and
  // looked up from a smooth field over the frame rather than from the angle
  // round the centre. The angle has a singularity in the middle: every
  // colour met at one point and the glow there drew a little pinwheel.
  float wheel[256][3];
  portalWheel(wheel);

  const float rimW = static_cast<float>(unit * (0.0018 + 0.010 * outline));
  const float glowW = rimW * 3.5f + static_cast<float>(unit * 0.006);
  const float cutoff = glowW * 5.0f;
  const float spin = static_cast<float>(hue + clock * 0.015);
  const float hueFx = static_cast<float>(3.1 / unit);
  const float hueFy = static_cast<float>(2.6 / unit);
  const float invStep = 1.0f / static_cast<float>(step);
  const double starShift = t * unit * 0.012;   // the stars drift, slowly
  const int starCell = std::max(10, static_cast<int>(unit / 46.0));

  // ── SHADED LARGE ──────────────────────────────────────────────────────
  deckboy::effects::detail::parallelRows(H, W, [&](int y0, int y1) {
    for (int y = y0; y < y1; ++y) {
      std::uint8_t* row = frame.pixels.data() + static_cast<std::size_t>(y) * W * 4u;
      const float gyf = static_cast<float>(y) * invStep;
      const int gy = std::min(gh - 2, static_cast<int>(gyf));
      const float fy = gyf - static_cast<float>(gy);
      for (int x = 0; x < W; ++x) {
        const float gxf = static_cast<float>(x) * invStep;
        const int gx = std::min(gw - 2, static_cast<int>(gxf));
        const float fx = gxf - static_cast<float>(gx);
        const std::size_t a = static_cast<std::size_t>(gy) * gw + gx;
        const float d0 = field[a] + (field[a + 1] - field[a]) * fx;
        const float d1 = field[a + gw] + (field[a + gw + 1] - field[a + gw]) * fx;
        const float d = d0 + (d1 - d0) * fy;
        std::uint8_t* px = row + static_cast<std::size_t>(x) * 4u;
        if (d > cutoff) {
          px[0] = px[1] = px[2] = px[3] = 0;   // outside: nothing, for the layer below
          continue;
        }
        // The rim: a bright line on the boundary, a white-hot core, and a
        // glow that falls away outside.
        float rimR = 0.0f;
        float rimG = 0.0f;
        float rimB = 0.0f;
        float core = 0.0f;
        float glow = 0.0f;
        if (d > -rimW * 4.0f) {
          float u = 0.5f + 0.32f * std::sin(static_cast<float>(x) * hueFx + spin * 6.2831853f) +
                    0.32f * std::cos(static_cast<float>(y) * hueFy - spin * 4.3982297f);
          u -= std::floor(u);
          const float* wc = wheel[std::min(255, static_cast<int>(u * 256.0f))];
          core = portalBell(d / rimW);
          const float hot = portalBell(d / (rimW * 0.45f)) * 0.55f;
          rimR = wc[0] + (255.0f - wc[0]) * hot;
          rimG = wc[1] + (255.0f - wc[1]) * hot;
          rimB = wc[2] + (255.0f - wc[2]) * hot;
          if (d > 0.0f) {
            glow = 0.6f * portalBell(d / glowW);
          }
        } else if (d > 0.0f) {
          glow = 0.0f;
        }
        if (d >= 0.0f) {
          // Outside the shape: the rim's colour, as much of it as shows.
          const float alpha = std::max(core, glow);
          px[0] = static_cast<std::uint8_t>(std::min(255.0f, rimR));
          px[1] = static_cast<std::uint8_t>(std::min(255.0f, rimG));
          px[2] = static_cast<std::uint8_t>(std::min(255.0f, rimB));
          px[3] = static_cast<std::uint8_t>(std::clamp(alpha * 255.0f, 0.0f, 255.0f));
          continue;
        }
        // INSIDE: deep space. Navy into indigo on the nebula, lifting toward
        // blue near the edge so the rim reads as light spilling in.
        const float n = nebula[a] + (nebula[a + 1] - nebula[a]) * fx;
        float r = 10.0f + 34.0f * n;
        float g = 6.0f + 10.0f * n;
        float b = 42.0f + 88.0f * n;
        const float edge = std::clamp(1.0f + d / (rimW * 22.0f), 0.0f, 1.0f);
        const float edge2 = edge * edge;
        r += 26.0f * edge2;
        g += 50.0f * edge2;
        b += 118.0f * edge2;
        // Stars: one candidate per cell of a slowly drifting grid.
        {
          const double sx = static_cast<double>(x) + starShift;
          const int cxs = static_cast<int>(std::floor(sx / starCell));
          const int cys = y / starCell;
          const std::uint64_t cell = portalHash((static_cast<std::uint64_t>(
                                         static_cast<std::uint32_t>(cxs)) << 32) |
                                       static_cast<std::uint32_t>(cys));
          if ((cell & 0xff) < 110) {
            const double ox = cxs * static_cast<double>(starCell) +
                              ((cell >> 8) & 0xff) / 255.0 * starCell;
            const double oy = cys * static_cast<double>(starCell) +
                              ((cell >> 16) & 0xff) / 255.0 * starCell;
            const float dx = static_cast<float>(sx - ox);
            const float dy = static_cast<float>(y - oy);
            if (std::abs(dx) < 4.0f && std::abs(dy) < 4.0f) {
              const float twinkle = 0.55f + 0.45f * std::sin(static_cast<float>(t) * 2.6f +
                                                             static_cast<float>((cell >> 24) & 0xff));
              const float big = ((cell >> 32) & 0xff) < 40 ? 1.6f : 1.0f;
              float s = portalBell(std::sqrt(dx * dx + dy * dy) / (0.9f * big)) * twinkle;
              // The odd one sparkles: a little cross, as in the clip.
              if (((cell >> 40) & 0xff) < 12) {
                s = std::max(s, twinkle * 0.7f *
                                  std::max(portalBell(dy * 1.6f) * portalBell(dx * 0.35f),
                                           portalBell(dx * 1.6f) * portalBell(dy * 0.35f)));
              }
              r += 225.0f * s;
              g += 225.0f * s;
              b += 240.0f * s;
            }
          }
        }
        // The rim over the inside of the edge.
        r += (rimR - r) * core;
        g += (rimG - g) * core;
        b += (rimB - b) * core;
        px[0] = static_cast<std::uint8_t>(std::clamp(r, 0.0f, 255.0f));
        px[1] = static_cast<std::uint8_t>(std::clamp(g, 0.0f, 255.0f));
        px[2] = static_cast<std::uint8_t>(std::clamp(b, 0.0f, 255.0f));
        px[3] = 255;
      }
    }
  });
}

// ---------------------------------------------------------------------------
// buildPortalTransition - the Portal as a way from one cue to the next.
//
// The outgoing picture has holes melted through it: a heart at the centre that
// grows until it has swallowed every corner, and a ring of smaller blobs that
// open late, further out, and run into it. Every edge carries the source's neon
// rim, and just inside it a band of deep space before the incoming picture
// shows. What is drawn is the OUTGOING layer only -- the incoming cue is already
// on the output underneath, live, so this costs one pass over one frame.
//
// It must END on the incoming picture, never on a stray island of the old one,
// so the heart's final radius is sized to the far corner with room to spare;
// the satellites are decoration on the way.
//
// Deterministic in (progress, elapsed, seed): two outputs showing one deck
// draw the same frame.
// ---------------------------------------------------------------------------
// THE OUTGOING PICTURE IN RGBA, KEPT. A held frame does not change for the
// length of its transition (a playing one changes once per new frame), and
// portal, shatter, clouds and ghastly converted it from NV12 or P010 with
// SDL's converter -- one core, ~25 ms at 4K -- on EVERY frame they drew
// (check_hotspots.py, 2026-11-12). The same conversion, done once per frame
// and kept: four entries, for a few transitions at once.
std::shared_ptr<const std::vector<std::uint8_t>> outgoingRgba(const DecodedFrame& f) {
  const int w = f.width;
  const int h = f.height;
  const std::size_t n = static_cast<std::size_t>(std::max(0, w)) * static_cast<std::size_t>(std::max(0, h));
  if (w <= 0 || h <= 0 || (w % 2) != 0 || (h % 2) != 0) return nullptr;
  const bool nv12 = f.format == FramePixelFormat::NV12 && f.pixels.size() >= n + n / 2;
  const bool p010 = f.format == FramePixelFormat::P010 && f.pixels.size() >= n * 3u;
  if (!nv12 && !p010) return nullptr;
  struct Entry {
    const void* data = nullptr;
    std::size_t size = 0;
    std::uint64_t index = 0;
    int w = 0, h = 0;
    FramePixelFormat format = FramePixelFormat::RGBA32;
    SDL_Colorspace colorspace = SDL_COLORSPACE_UNKNOWN;
    std::shared_ptr<const std::vector<std::uint8_t>> rgba;
  };
  static std::mutex lock;
  static Entry kept[4];
  static int next = 0;
  std::lock_guard<std::mutex> hold(lock);
  for (const Entry& e : kept) {
    if (e.rgba && e.data == f.pixels.data() && e.size == f.pixels.size() && e.index == f.index && e.w == w &&
        e.h == h && e.format == f.format && e.colorspace == frameColorspace(f)) {
      return e.rgba;
    }
  }
  auto rgba = std::make_shared<std::vector<std::uint8_t>>(n * 4u);
  const bool ok = SDL_ConvertPixelsAndColorspace(w, h, nv12 ? SDL_PIXELFORMAT_NV12 : SDL_PIXELFORMAT_P010,
    frameColorspace(f), 0, f.pixels.data(), nv12 ? w : w * 2, SDL_PIXELFORMAT_RGBA32,
    SDL_COLORSPACE_SRGB, 0, rgba->data(), w * 4);
  if (!ok) return nullptr;
  Entry& e = kept[next];
  next = (next + 1) % 4;
  e = {f.pixels.data(), f.pixels.size(), f.index, w, h, f.format, frameColorspace(f), rgba};
  return rgba;
}

// ---------------------------------------------------------------------------
// THE TRANSITIONS' SMALL INPUTS. Portal, shatter, clouds and ghastly each work
// out a little per frame -- the blob field, the shard table, the cloud field,
// the wisp line -- and then one pass per pixel. The CPU builders below and the
// GPU kernel (engine/gpu_effects, transMain) both start from these, so the two
// cannot drift apart; only the per-pixel pass is written twice.
namespace {

// Portal: the field and its hue on a coarse grid, the edge's profile and the
// colour wheel, in one array in that order (the GPU reads it as one texture).
struct PortalPrep {
  int step = 0, gw = 0, gh = 0;
  bool live = false;               // any hole open at all
  float outsideCut = 0, insideCut = 0, profileScale = 0;
  static constexpr int kProfileN = 2048;
  std::vector<float> aux;          // field[gw*gh] | hue[gw*gh] | profile[2048*4] | wheel[256*3]
  float* field() { return aux.data(); }
  float* hue() { return aux.data() + static_cast<std::size_t>(gw) * gh; }
  float* profile() { return hue() + static_cast<std::size_t>(gw) * gh; }
  float* wheel() { return profile() + kProfileN * 4; }
};

void preparePortal(int W, int H, double progress, double elapsedSeconds, std::uint64_t seed, PortalPrep& prep) {
  const double p = std::clamp(progress, 0.0, 1.0);
  const double t = std::max(0.0, elapsedSeconds);
  const double unit = static_cast<double>(std::min(W, H));
  const double cx = W * 0.5;
  const double cy = H * 0.5;
  const double reach = std::sqrt(cx * cx + cy * cy);   // centre to corner

  auto smooth = [](double a, double b, double x) {
    const double k = std::clamp((x - a) / (b - a), 0.0, 1.0);
    return k * k * (3.0 - 2.0 * k);
  };

  struct Blob { float x, y, r; };
  std::vector<Blob> live;
  live.reserve(24);
  // THE HEART. Seen opening from the first frames, and reaching the last
  // corner only at the very end: a steeper curve left the first third looking
  // like nothing had happened and the last third with nothing left to open.
  {
    const double s = smooth(0.0, 1.0, p);
    // FAR ENOUGH PAST THE CORNER THAT THE ALPHA RAMP FINISHES TOO.
    //
    // 1.04 * reach put the corners only about fifteen pixels inside the hole at
    // progress 1, while the shading takes `spaceW` -- nearer forty at 1080p --
    // to bring alpha down to nothing. So the four corners still held a little
    // of the outgoing picture on the last frame: --transition-dump measured
    // maxAlpha 85 of 255 there, against the promise that this ends on the
    // incoming picture and never on an island of the old one.
    //
    // The overshoot is now DERIVED from the ramp that has to complete inside
    // it, plus a couple of pixels, rather than being a constant that happened
    // to look right. spaceW is computed further down from rimW; both come from
    // `unit`, so this repeats the arithmetic rather than reordering the file.
    const double rampInside = unit * 0.0065 * 16.0;
    const double overshoot = reach + rampInside + 2.0;
    const double r = overshoot * std::pow(s, 1.35);
    if (r >= 0.75) {
      live.push_back({static_cast<float>(cx), static_cast<float>(cy), static_cast<float>(r)});
    }
  }
  // THE SATELLITES: born further out the later they open, so the opening reads
  // as spreading rather than as twenty holes appearing at once.
  const std::uint64_t salt = portalHash(seed ^ 0x9072a1ull);
  for (int i = 0; i < 20; ++i) {
    const std::uint64_t bs = portalHash(salt + static_cast<std::uint64_t>(i) * 7919ull);
    const double out01 = 0.2 + 0.8 * std::sqrt(portalRand(bs, 1));
    const double start = 0.04 + 0.42 * out01 + 0.10 * portalRand(bs, 2);
    const double grow = smooth(start, start + 0.34, p);
    if (grow <= 0.0) {
      continue;
    }
    const double angle = portalRand(bs, 3) * 6.283185307179586 +
                         0.18 * std::sin(t * 1.3 + portalRand(bs, 4) * 6.283);
    const double dist = out01 * reach * 0.88 * (1.0 + 0.12 * p);
    const double r = unit * (0.06 + 0.09 * portalRand(bs, 5)) * grow * (1.0 + 0.8 * p);
    if (r < 0.75) {
      continue;
    }
    live.push_back({static_cast<float>(cx + std::cos(angle) * dist),
                    static_cast<float>(cy + std::sin(angle) * dist),
                    static_cast<float>(r)});
  }

  // ── THE FIELD, SMALL (as the source does it) ─────────────────────────
  // The same grid in picture terms at every raster: a 4K frame on the 1080p
  // step would compute four times the cells for nothing the eye can see.
  const int step = unit >= 1400.0 ? 8 : (unit >= 480.0 ? 4 : 2);
  const int gw = W / step + 2;
  const int gh = H / step + 2;
  prep.step = step;
  prep.gw = gw;
  prep.gh = gh;
  prep.live = !live.empty();
  const std::size_t cells = static_cast<std::size_t>(gw) * gh;
  prep.aux.assign(cells * 2 + PortalPrep::kProfileN * 4 + 256 * 3, 0.0f);
  const float outOfReach = static_cast<float>(unit * 4.0);
  float* field = prep.field();
  float* hueField = prep.hue();
  std::fill(field, field + cells, outOfReach);
  const float meltK = static_cast<float>(unit * 0.08);
  // A slow ripple on every edge, so a growing circle never looks like a
  // compass drew it.
  const float rippleAmp = static_cast<float>(unit * 0.006);
  const float rippleFx = static_cast<float>(9.0 / unit);
  const float rippleFy = static_cast<float>(7.0 / unit);
  const float tf = static_cast<float>(t);
  const float spin = static_cast<float>(t * 0.12);
  const float hueFx = static_cast<float>(3.1 / unit);
  const float hueFy = static_cast<float>(2.6 / unit);
  if (!live.empty()) {
    deckboy::effects::detail::parallelRows(gh, gw * 8, [&](int y0, int y1) {
      for (int gy = y0; gy < y1; ++gy) {
        const float py = static_cast<float>(gy * step);
        for (int gx = 0; gx < gw; ++gx) {
          const float px = static_cast<float>(gx * step);
          float d = outOfReach;
          for (const Blob& b : live) {
            const float dx = px - b.x;
            const float dy = py - b.y;
            const float di = std::sqrt(dx * dx + dy * dy) - b.r;
            if (di < d + meltK) {
              d = portalSmin(d, di, meltK);
            }
          }
          d += rippleAmp * std::sin(px * rippleFx + tf * 2.1f) *
               std::cos(py * rippleFy - tf * 1.7f);
          const std::size_t at = static_cast<std::size_t>(gy) * gw + gx;
          field[at] = d;
          // NOT wrapped here: interpolating between 0.95 and 0.05 lands on 0.5,
          // a thin line of the wrong colour wherever the wheel comes round.
          // Wrapped per pixel, after the interpolation.
          hueField[at] = 0.5f + 0.32f * std::sin(px * hueFx + spin * 6.2831853f) +
                         0.32f * std::cos(py * hueFy - spin * 4.3982297f);
        }
      }
    });
  }

  float wheel[256][3];
  portalWheel(wheel);
  std::memcpy(prep.wheel(), wheel, sizeof(wheel));
  const float rimW = static_cast<float>(unit * 0.0065);
  const float glowW = rimW * 3.5f + static_cast<float>(unit * 0.006);
  const float spaceW = rimW * 16.0f;
  // Where each side's light has fallen below a level of the eight bits.
  const float outsideCut = glowW * 3.5f;
  const float insideCut = std::max(spaceW, glowW * 3.5f);
  prep.outsideCut = outsideCut;
  prep.insideCut = insideCut;

  // THE EDGE'S PROFILE, TABLED. Everything the shading needs except the
  // picture and the colour depends only on the distance to the edge, and the
  // band is a few hundred pixels wide -- so it is worked out once per frame
  // rather than three divisions per pixel, which was most of the 4K cost.
  // Four floats an entry: core, hot, light, space.
  constexpr int kProfileN = PortalPrep::kProfileN;
  float* profile = prep.profile();
  const float profileSpan = insideCut + outsideCut;
  const float profileScale = static_cast<float>(kProfileN - 1) / profileSpan;
  prep.profileScale = profileScale;
  for (int i = 0; i < kProfileN; ++i) {
    const float d = -insideCut + static_cast<float>(i) / profileScale;
    float* pr = profile + static_cast<std::size_t>(i) * 4;
    pr[0] = portalBell(d / rimW);
    pr[1] = portalBell(d / (rimW * 0.45f)) * 0.55f;
    if (d >= 0.0f) {
      pr[2] = 0.6f * portalBell(d / glowW);   // glow over the old picture
      pr[3] = 0.0f;
    } else {
      pr[2] = std::max(pr[0], 0.45f * portalBell(d / glowW));
      const float sp = std::clamp(1.0f + d / spaceW, 0.0f, 1.0f);
      pr[3] = sp * sp * 0.8f;
    }
  }
}

}  // namespace

void MediaEngine::buildPortalTransition(const DecodedFrame& outgoing,
                                        std::vector<std::uint8_t>& dst,
                                        double progress, double elapsedSeconds,
                                        std::uint64_t seed) {
  const int W = outgoing.width;
  const int H = outgoing.height;
  const std::size_t pixelsN = static_cast<std::size_t>(std::max(0, W)) *
                              static_cast<std::size_t>(std::max(0, H));
  const std::size_t bytes = pixelsN * 4u;
  const bool rgba = outgoing.format == FramePixelFormat::RGBA32 &&
                    outgoing.pixels.size() >= bytes;
  // A video cue's held frame is very often NV12 -- the pipe hands it over that
  // way whenever the cue needs no CPU work -- so it is converted here rather
  // than turned away; turning it away would make the Portal a dissolve on
  // exactly the cues it is most likely to be used on.
  const bool nv12 = outgoing.format == FramePixelFormat::NV12 &&
                    (W % 2) == 0 && (H % 2) == 0 &&
                    outgoing.pixels.size() >= pixelsN + pixelsN / 2;
  if (W <= 0 || H <= 0 || (!rgba && !nv12)) {
    dst.clear();
    return;
  }
  dst.resize(bytes);
  const std::uint8_t* src = outgoing.pixels.data();
  std::shared_ptr<const std::vector<std::uint8_t>> converted;
  if (nv12) {
    converted = outgoingRgba(outgoing);
    if (!converted) {
      dst.clear();
      return;
    }
    src = converted->data();
  }
  auto fetch = [&](int x, int y, std::uint8_t* o) {
    std::memcpy(o, src + (static_cast<std::size_t>(y) * W + x) * 4u, 4);
  };

  PortalPrep prep;
  preparePortal(W, H, progress, elapsedSeconds, seed, prep);
  const int step = prep.step;
  const int gw = prep.gw;
  const int gh = prep.gh;
  const float* field = prep.field();
  const float* hueField = prep.hue();
  const float* wheel = prep.wheel();
  const float* profile = prep.profile();
  constexpr int kProfileN = PortalPrep::kProfileN;
  const float outsideCut = prep.outsideCut;
  const float insideCut = prep.insideCut;
  const float profileScale = prep.profileScale;
  const float invStep = 1.0f / static_cast<float>(step);
  // Deep space just inside the edge, the source's navy, fading into the
  // incoming picture.
  const float navyR = 12.0f;
  const float navyG = 10.0f;
  const float navyB = 58.0f;

  // ── WHICH CELLS NEED SHADING ─────────────────────────────────────────
  //
  // Bilinear interpolation never leaves the range of its four corners, so a
  // grid cell whose corners are all clear of the edge is clear everywhere
  // inside it: the old picture untouched, or a hole with nothing in it. Only
  // cells ON an edge are shaded per pixel. Shading every pixel measured 15-20ms
  // a frame at 1080p mid-transition, which is a dropped frame at 60.
  enum : std::uint8_t { kKeep = 0, kClear = 1, kShade = 2 };
  const int cw = gw - 1;
  const int ch = gh - 1;
  std::vector<std::uint8_t> cellKind(static_cast<std::size_t>(cw) * ch, kKeep);
  if (prep.live) {
    deckboy::effects::detail::parallelRows(ch, cw * 8, [&](int y0, int y1) {
      for (int gy = y0; gy < y1; ++gy) {
        for (int gx = 0; gx < cw; ++gx) {
          const std::size_t a = static_cast<std::size_t>(gy) * gw + gx;
          const float c0 = field[a];
          const float c1 = field[a + 1];
          const float c2 = field[a + gw];
          const float c3 = field[a + gw + 1];
          const float lo = std::min(std::min(c0, c1), std::min(c2, c3));
          const float hi = std::max(std::max(c0, c1), std::max(c2, c3));
          cellKind[static_cast<std::size_t>(gy) * cw + gx] =
            lo > outsideCut ? kKeep : (hi < -insideCut ? kClear : kShade);
        }
      }
    });
  }

  // ── SHADED LARGE ──────────────────────────────────────────────────────
  deckboy::effects::detail::parallelRows(H, W, [&](int y0, int y1) {
    for (int y = y0; y < y1; ++y) {
      std::uint8_t* row = dst.data() + static_cast<std::size_t>(y) * W * 4u;
      const float gyf = static_cast<float>(y) * invStep;
      const int gy = std::min(gh - 2, static_cast<int>(gyf));
      const float fy = gyf - static_cast<float>(gy);
      const std::uint8_t* kinds = cellKind.data() + static_cast<std::size_t>(gy) * cw;
      for (int gx = 0; gx * step < W; ++gx) {
        const int x0 = gx * step;
        const int x1 = std::min(W, x0 + step);
        const int cgx = std::min(cw - 1, gx);
        const std::uint8_t kind = kinds[cgx];
        if (kind == kClear) {
          std::memset(row + static_cast<std::size_t>(x0) * 4u, 0,
                      static_cast<std::size_t>(x1 - x0) * 4u);
          continue;
        }
        if (kind == kKeep) {
          if (rgba) {
            std::memcpy(row + static_cast<std::size_t>(x0) * 4u,
                        src + (static_cast<std::size_t>(y) * W + x0) * 4u,
                        static_cast<std::size_t>(x1 - x0) * 4u);
          } else {
            for (int x = x0; x < x1; ++x) {
              fetch(x, y, row + static_cast<std::size_t>(x) * 4u);
            }
          }
          continue;
        }
        for (int x = x0; x < x1; ++x) {
          const float fx = static_cast<float>(x) * invStep - static_cast<float>(cgx);
          const std::size_t a = static_cast<std::size_t>(gy) * gw + cgx;
          const float d0 = field[a] + (field[a + 1] - field[a]) * fx;
          const float d1 = field[a + gw] + (field[a + gw + 1] - field[a + gw]) * fx;
          const float d = d0 + (d1 - d0) * fy;
          std::uint8_t* px = row + static_cast<std::size_t>(x) * 4u;
          if (d > outsideCut) {
            fetch(x, y, px);   // untouched old picture
            continue;
          }
          if (d < -insideCut) {
            px[0] = px[1] = px[2] = px[3] = 0;
            continue;
          }
          const float h0 = hueField[a] + (hueField[a + 1] - hueField[a]) * fx;
          const float h1 = hueField[a + gw] + (hueField[a + gw + 1] - hueField[a + gw]) * fx;
          float hu = h0 + (h1 - h0) * fy;
          hu -= std::floor(hu);
          const float* wc = wheel + std::min(255, static_cast<int>(hu * 256.0f)) * 3;
          const float* pr = profile + static_cast<std::size_t>(std::clamp(
            static_cast<int>((d + insideCut) * profileScale + 0.5f), 0, kProfileN - 1)) * 4;
          const float core = pr[0];
          const float hot = pr[1];
          const float rimR = wc[0] + (255.0f - wc[0]) * hot;
          const float rimG = wc[1] + (255.0f - wc[1]) * hot;
          const float rimB = wc[2] + (255.0f - wc[2]) * hot;
          if (d >= 0.0f) {
            // Still the old picture: the rim laid over it, and its glow added
            // as light.
            std::uint8_t s[4];
            fetch(x, y, s);
            const float glow = pr[2];
            const float r = s[0] + (rimR - s[0]) * core + rimR * glow * 0.6f;
            const float g = s[1] + (rimG - s[1]) * core + rimG * glow * 0.6f;
            const float b = s[2] + (rimB - s[2]) * core + rimB * glow * 0.6f;
            px[0] = static_cast<std::uint8_t>(std::min(255.0f, r));
            px[1] = static_cast<std::uint8_t>(std::min(255.0f, g));
            px[2] = static_cast<std::uint8_t>(std::min(255.0f, b));
            px[3] = 255;
            continue;
          }
          // Through the hole: space, then the rim's light over it, both with
          // their own alpha so the incoming picture shows through what is left.
          const float space = pr[3];
          const float light = pr[2];
          const float alpha = light + space * (1.0f - light);
          if (alpha <= 0.002f) {
            px[0] = px[1] = px[2] = px[3] = 0;
            continue;
          }
          const float under = space * (1.0f - light);
          const float inv = 1.0f / alpha;
          px[0] = static_cast<std::uint8_t>(std::min(255.0f, (rimR * light + navyR * under) * inv));
          px[1] = static_cast<std::uint8_t>(std::min(255.0f, (rimG * light + navyG * under) * inv));
          px[2] = static_cast<std::uint8_t>(std::min(255.0f, (rimB * light + navyB * under) * inv));
          px[3] = static_cast<std::uint8_t>(std::clamp(alpha * 255.0f, 0.0f, 255.0f));
        }
      }
    }
  });
}

// ---------------------------------------------------------------------------
// THREE MORE WAYS OUT OF A CUE, all built the way the Portal is: one pass over
// the OUTGOING frame, producing an RGBA picture whose alpha says how much of
// the old cue still shows. The incoming cue is already live on the output
// underneath, so nothing here has to know about it.
//
// Every one of them obeys the same three rules, and each rule is there because
// breaking it is a fault an operator sees in front of an audience:
//
//   1. AT p=1 NOTHING OF THE OUTGOING PICTURE IS LEFT. Not a shard, not a
//      wisp, not one stubborn pixel. A transition that ends on an island of
//      the old cue is a transition that has to be cut out of the show.
//   2. DETERMINISTIC in (progress, elapsed, seed). Two outputs showing one
//      deck must draw the same frame, or the same transition runs twice in
//      front of two screens and they disagree.
//   3. NV12 IS CONVERTED, NOT TURNED AWAY. A video cue's held frame is very
//      often NV12, so refusing it would make each of these a plain dissolve on
//      exactly the cues they are most likely to be used on.
//
// tools/check_transitions.py holds all three rules to every style.
// ---------------------------------------------------------------------------

namespace {

// The outgoing frame as something that can be read a pixel at a time in RGBA,
// whichever way it arrived. Portal grew its own copy of this before there was
// more than one caller; this is the shared one, and Portal is deliberately left
// alone rather than rewritten under a shipped transition.
struct OutgoingPicture {
  std::shared_ptr<const std::vector<std::uint8_t>> converted;   // outgoingRgba's, kept
  const std::uint8_t* rgba = nullptr;
  int w = 0;
  int h = 0;
  bool ok = false;

  void fetch(int x, int y, std::uint8_t* o) const {
    x = x < 0 ? 0 : (x >= w ? w - 1 : x);
    y = y < 0 ? 0 : (y >= h ? h - 1 : y);
    std::memcpy(o, rgba + (static_cast<std::size_t>(y) * w + x) * 4u, 4);
  }
};

OutgoingPicture openOutgoing(const DecodedFrame& f) {
  OutgoingPicture p;
  p.w = f.width;
  p.h = f.height;
  const std::size_t n = static_cast<std::size_t>(std::max(0, p.w)) *
                        static_cast<std::size_t>(std::max(0, p.h));
  if (p.w <= 0 || p.h <= 0) return p;
  if (f.format == FramePixelFormat::RGBA32 && f.pixels.size() >= n * 4u) {
    p.rgba = f.pixels.data();
    p.ok = true;
  } else if (f.format == FramePixelFormat::NV12 || f.format == FramePixelFormat::P010) {
    // NV12, or an HDR stream's P010 (PQ to SDR): SDL converts it, once per
    // frame (outgoingRgba).
    p.converted = outgoingRgba(f);
    p.ok = p.converted != nullptr;
    if (p.ok) p.rgba = p.converted->data();
  }
  return p;
}

// Smoothstep between two edges.
inline double tSmooth(double a, double b, double x) {
  const double k = std::clamp((x - a) / (b - a), 0.0, 1.0);
  return k * k * (3.0 - 2.0 * k);
}

// Value noise on a lattice, bilinear, and its two-octave sum. Cheap, smooth,
// and stable in the seed -- which is what rule 2 needs.
inline float tLattice(std::uint64_t seed, int xi, int yi) {
  std::uint64_t h = seed ^ (static_cast<std::uint64_t>(xi) * 0x9E3779B97F4A7C15ull) ^
                    (static_cast<std::uint64_t>(yi) * 0xC2B2AE3D27D4EB4Full);
  h ^= h >> 33; h *= 0xFF51AFD7ED558CCDull;
  h ^= h >> 33; h *= 0xC4CEB9FE1A85EC53ull;
  h ^= h >> 33;
  return static_cast<float>((h >> 11) & 0x1FFFFF) / 2097151.0f;
}

inline float tNoise(std::uint64_t seed, float x, float y) {
  const int xi = static_cast<int>(std::floor(x));
  const int yi = static_cast<int>(std::floor(y));
  const float fx = x - xi;
  const float fy = y - yi;
  const float ux = fx * fx * (3.0f - 2.0f * fx);
  const float uy = fy * fy * (3.0f - 2.0f * fy);
  const float a = tLattice(seed, xi, yi);
  const float b = tLattice(seed, xi + 1, yi);
  const float c = tLattice(seed, xi, yi + 1);
  const float d = tLattice(seed, xi + 1, yi + 1);
  return (a + (b - a) * ux) + ((c + (d - c) * ux) - (a + (b - a) * ux)) * uy;
}

inline float tFbm(std::uint64_t seed, float x, float y) {
  return 0.62f * tNoise(seed, x, y) +
         0.26f * tNoise(seed ^ 0xA5A5ull, x * 2.03f, y * 2.11f) +
         0.12f * tNoise(seed ^ 0x5A5Aull, x * 4.07f, y * 4.13f);
}

// Shatter: one set of numbers per shard (see buildShatterTransition).
struct ShatterShard { double gone, ox, oy, ca, sa, ccx, ccy; };
struct ShatterPrep {
  int shard = 0, shardsX = 0, shardsY = 0;
  double glintDen = 1.0;   // the glint fades over this many pixels from a shard's edge
  std::vector<ShatterShard> shards;
};

void prepareShatter(int W, int H, double progress, double elapsedSeconds, std::uint64_t seed, ShatterPrep& prep) {
  const double p = std::clamp(progress, 0.0, 1.0);
  const double t = std::max(0.0, elapsedSeconds);
  const double unit = static_cast<double>(std::min(W, H));

  // SHARDS SIZED TO THE PICTURE, not to a pixel count: the same break at
  // 720p and at 4K. Around fourteen across the short side reads as broken
  // glass; far more looks like sand and far fewer like a sliding puzzle.
  const int shard = std::max(8, static_cast<int>(unit / 14.0));
  const double fly = unit * 0.85;
  const std::uint64_t salt = portalHash(seed ^ 0x5A17E12ull);

  // ONE SET OF SHARD NUMBERS PER SHARD, NOT PER PIXEL. Everything below up to
  // the rotation depends only on which shard a pixel is in, and it was all
  // evaluated inside the pixel loop: a hash, four random draws, a sqrt and
  // three trig pairs for each of ~8 million pixels at 4K, for ~600 shards.
  // A 2-second Shatter cost 18-20 ms a frame and dropped frames at 60 Hz
  // (found 2026-11-08 measuring Ghastly's sister builders). Same expressions,
  // computed once per shard, so the pixels are identical.
  const int shardsX = (W + shard - 1) / shard;
  const int shardsY = (H + shard - 1) / shard;
  prep.shard = shard;
  prep.shardsX = shardsX;
  prep.shardsY = shardsY;
  prep.glintDen = std::max(1.0, unit * 0.010);
  prep.shards.assign(static_cast<std::size_t>(shardsX) * shardsY, ShatterShard{});
  for (int gy = 0; gy < shardsY; ++gy) {
    for (int gx = 0; gx < shardsX; ++gx) {
      ShatterShard& sh = prep.shards[static_cast<std::size_t>(gy) * shardsX + gx];
      const std::uint64_t h = portalHash(salt +
        static_cast<std::uint64_t>(gx) * 73856093ull +
        static_cast<std::uint64_t>(gy) * 19349663ull);
      // WHEN THIS SHARD GOES. Waves, not a single sheet: the start is spread
      // over the first two thirds and every shard is gone by 0.92.
      const double start = 0.58 * portalRand(h, 1);
      sh.gone = tSmooth(start, std::min(0.92, start + 0.40), p);
      if (sh.gone >= 1.0) continue;
      // Its own line out of the frame, biased away from the centre so the
      // pane opens outward instead of milling about.
      const double ang = portalRand(h, 2) * 6.283185307179586;
      const double awayX = (gx * shard + shard * 0.5) - W * 0.5;
      const double awayY = (gy * shard + shard * 0.5) - H * 0.5;
      const double awayLen = std::sqrt(awayX * awayX + awayY * awayY) + 1e-6;
      const double dirX = 0.45 * std::cos(ang) + 0.55 * (awayX / awayLen);
      const double dirY = 0.45 * std::sin(ang) + 0.55 * (awayY / awayLen);
      // Gravity, because a dropped pane falls. Quadratic in the shard's own
      // travel rather than in p, so late shards fall from where they broke.
      const double travel = sh.gone * sh.gone;
      sh.ox = dirX * fly * travel;
      sh.oy = dirY * fly * travel + unit * 0.35 * travel * travel;
      // BOTH TERMS SCALE WITH `gone`, including the wobble. The wobble used
      // to be added ungated, so at progress 0 every shard was already turned
      // a little: --transition-dump measured meanAlpha 0.9998 and 42 pixels
      // already gone on the first frame, which on an output is the picture
      // twitching the instant the take lands. The first frame of a transition
      // has to be the last frame of the cue, exactly.
      const double spin = sh.gone * ((portalRand(h, 3) - 0.5) * 2.2 +
                                     0.05 * std::sin(t * 1.7 + portalRand(h, 4) * 6.283));
      sh.ccx = gx * shard + shard * 0.5;
      sh.ccy = gy * shard + shard * 0.5;
      sh.ca = std::cos(spin);
      sh.sa = std::sin(spin);
    }
  }
}

// Clouds: the noise field on a coarse lattice (see buildCloudsTransition).
struct CloudsPrep {
  int step = 0, gw = 0, gh = 0;
  float cut = 0, band = 0;
  std::vector<float> field;
};

void prepareClouds(int W, int H, double progress, double elapsedSeconds, std::uint64_t seed, CloudsPrep& prep) {
  const double p = std::clamp(progress, 0.0, 1.0);
  const float t = static_cast<float>(std::max(0.0, elapsedSeconds));
  const double unit = static_cast<double>(std::min(W, H));

  // THE FIELD IS COMPUTED SMALL and read back bilinearly, the way the grain
  // and wavefront effects do it: cloud is a smear, and a smear does not need
  // to be evaluated per pixel at 4K. A quarter-scale lattice is visually
  // identical here and a quarter of the arithmetic.
  const int step = unit >= 1400.0 ? 4 : (unit >= 480.0 ? 2 : 1);
  const int gw = W / step + 2;
  const int gh = H / step + 2;
  prep.step = step;
  prep.gw = gw;
  prep.gh = gh;
  const float scale = static_cast<float>(3.4 / unit) * static_cast<float>(step);
  const std::uint64_t salt = portalHash(seed ^ 0xC10D5ull);
  prep.field.assign(static_cast<std::size_t>(gw) * gh, 0.0f);
  float* field = prep.field.data();
  deckboy::effects::detail::parallelRows(gh, gw * 4, [&](int y0, int y1) {
    for (int gy = y0; gy < y1; ++gy) {
      for (int gx = 0; gx < gw; ++gx) {
        const float nx = gx * scale;
        const float ny = gy * scale - t * 0.22f;     // the weather comes up
        field[static_cast<std::size_t>(gy) * gw + gx] =
          tFbm(salt, nx + 0.13f * t, ny);
      }
    }
  });

  // The threshold sweeps past the whole range of the field with a margin at
  // each end, so p=0 opens nothing and p=1 opens everything -- rule 1 by
  // construction rather than by hoping the noise never peaks.
  prep.cut = static_cast<float>(-0.12 + 1.24 * p);
  prep.band = 0.16f;                 // how soft the cloud edge is
}

// Ghastly: the wisp line, one per column, and the frame's constants (see
// buildGhastlyTransition).
struct GhastlyPrep {
  float drain = 0, lift = 0, thin = 0, wispSoft = 0;
  std::vector<float> columnLine;
};

void prepareGhastly(int W, int H, double progress, double elapsedSeconds, std::uint64_t seed, GhastlyPrep& prep) {
  const double p = std::clamp(progress, 0.0, 1.0);
  const float t = static_cast<float>(std::max(0.0, elapsedSeconds));
  const double unit = static_cast<double>(std::min(W, H));
  const std::uint64_t salt = portalHash(seed ^ 0x6405Full);

  prep.drain = static_cast<float>(tSmooth(0.0, 0.72, p));   // colour out
  prep.lift = static_cast<float>(unit * 0.55 * p * p);      // smear up
  // The wisp line rises past the top with margin, so by p=1 every row is
  // inside it -- rule 1 without relying on the noise.
  // WHERE THE WISP LINE STARTS AND ENDS, IN PIXELS, DERIVED.
  //
  // It has to begin far enough below the frame that no column's wobble and no
  // part of the soft edge reaches the bottom row, and end far enough above it
  // that none of either is left on the top row. Written as fractions of H
  // (1.22 down to -0.12) it was neither: check_transitions measured
  // fromOutgoing=0.0031 at progress 0, which is the bottom row already
  // slightly see-through before the transition had begun. Deriving both ends
  // from the two widths that actually intrude also keeps it right when the
  // frame is portrait, where `unit` is the WIDTH and a fraction of H means
  // something different.
  const float wispSoft = static_cast<float>(unit * 0.16);
  const float wispWob = static_cast<float>(unit * 0.34);
  prep.wispSoft = wispSoft;
  const float lineAtStart = static_cast<float>(H) + wispSoft + wispWob;
  const float lineAtEnd = -(wispSoft + wispWob);
  const float wispLine = lineAtStart + (lineAtEnd - lineAtStart) * static_cast<float>(p);
  // TWO FREQUENCIES, or it is not a wisp.
  //
  // At one low frequency this was a single smooth wave rolling up the frame --
  // fog, not a ghost. The slow term still does the big shape; the fast one, at
  // roughly forty cycles across the picture, is what makes neighbouring columns
  // reach different heights and read as separate tendrils.
  const float wispSlow = static_cast<float>(7.0 / unit);
  const float wispFast = static_cast<float>(41.0 / unit);

  // ONE WISP LINE PER COLUMN, NOT PER PIXEL. The wobble depends on x and t
  // only, and it was evaluated inside the row loop: two fBm calls for every
  // pixel, ~16 million a 4K frame for 7680 distinct values. That made a
  // 2-second Ghastly take 18-22 ms a frame and drop frames at 60 Hz (James,
  // 2026-11-08, TAKE ALL with a Lower Third on deck 2). Same expression,
  // computed once per column, so the pixels are identical.
  prep.columnLine.assign(static_cast<std::size_t>(W), 0.0f);
  float* columnLine = prep.columnLine.data();
  deckboy::effects::detail::parallelRows(W, 1, [&](int x0, int x1) {
    for (int x = x0; x < x1; ++x) {
      const float slow = tFbm(salt, x * wispSlow, t * 0.6f) - 0.5f;
      const float fast = tFbm(salt ^ 0x77ull, x * wispFast, t * 1.9f) - 0.5f;
      const float wob = slow * 0.62f + fast * 0.38f;
      columnLine[static_cast<std::size_t>(x)] = wispLine + wob * wispWob;
    }
  });
  // Constant for the whole frame.
  prep.thin = static_cast<float>(1.0 - tSmooth(0.35, 1.0, p) * 0.55);
}

}  // namespace

// ---------------------------------------------------------------------------
// buildShatterTransition - the outgoing picture as a dropped pane.
//
// The SHATTER effect breaks a picture up and keeps every pixel: shards slide
// and turn and sample from where they used to be, and the frame stays opaque
// because an effect has nowhere to go. A transition does: the shards have to
// LEAVE, so each one flies off on its own line, turning as it goes, and takes
// its alpha down with it.
//
// Shards go in waves rather than all at once -- a pane does not leave the frame
// as one sheet -- and the wave a shard belongs to comes from its own hash, so
// the same shard leaves at the same moment every time the transition runs.
//
// The last wave finishes at p=0.92 rather than 1.0. Rule 1 is not "arrive at
// zero", it is "be at zero before the end": the alpha curve of the slowest
// shard has to have bottomed out with frames to spare, or the final frame of a
// short transition still has glass in it.
// ---------------------------------------------------------------------------
void MediaEngine::buildShatterTransition(const DecodedFrame& outgoing,
                                         std::vector<std::uint8_t>& dst,
                                         double progress, double elapsedSeconds,
                                         std::uint64_t seed) {
  const OutgoingPicture pic = openOutgoing(outgoing);
  if (!pic.ok) { dst.clear(); return; }
  const int W = pic.w;
  const int H = pic.h;
  dst.resize(static_cast<std::size_t>(W) * H * 4u);

  ShatterPrep prep;
  prepareShatter(W, H, progress, elapsedSeconds, seed, prep);
  const int shard = prep.shard;
  const int shardsX = prep.shardsX;
  const std::vector<ShatterShard>& shards = prep.shards;

  // The glint's falloff by whole pixels from the shard's edge: the same
  // expression the pixel loop used, so the result is identical.
  std::vector<double> glintFalloff(static_cast<std::size_t>(shard));
  for (int e = 0; e < shard; ++e) {
    glintFalloff[static_cast<std::size_t>(e)] =
      std::clamp(1.0 - static_cast<double>(e) / prep.glintDen, 0.0, 1.0);
  }
  // std::lround, inline. It was a library call twice per pixel. The fraction
  // v - trunc(v) is exact in double, so this rounds half away from zero exactly
  // as lround does, for every value a shard can reach.
  const auto roundHalfAway = [](double v) {
    const long long whole = static_cast<long long>(v);
    const double frac = v - static_cast<double>(whole);
    return static_cast<int>(whole + (frac >= 0.5 ? 1 : (frac <= -0.5 ? -1 : 0)));
  };

  deckboy::effects::detail::parallelRows(H, W * 6, [&](int y0, int y1) {
    for (int y = y0; y < y1; ++y) {
      std::uint8_t* row = dst.data() + static_cast<std::size_t>(y) * W * 4u;
      const int gy = y / shard;
      const ShatterShard* shardRow = shards.data() + static_cast<std::size_t>(gy) * shardsX;
      const int edgeY = std::min(y - gy * shard, (gy + 1) * shard - 1 - y);
      // ONE SHARD'S RUN OF THIS ROW AT A TIME, so what is constant across the
      // shard is read once per run rather than once per pixel.
      for (int gx = 0; gx < shardsX; ++gx) {
        const int xa = gx * shard;
        const int xb = std::min(W, xa + shard);
        std::uint8_t* run = row + static_cast<std::size_t>(xa) * 4u;
        const ShatterShard& sh = shardRow[gx];
        const double gone = sh.gone;
        if (gone >= 1.0) {
          std::memset(run, 0, static_cast<std::size_t>(xb - xa) * 4u);
          continue;
        }
        if (gone <= 0.0) {
          // Not broken yet: no offset, no spin (cos 1, sin 0, exactly) and no
          // glint, so every pixel samples itself, opaque. The same bytes the
          // general case below writes for it, without the arithmetic.
          for (int x = xa; x < xb; ++x) {
            std::uint8_t* px = row + static_cast<std::size_t>(x) * 4u;
            pic.fetch(x, y, px);
            px[3] = 255;
          }
          continue;
        }
        const double ox = sh.ox;
        const double oy = sh.oy;
        const double ccx = sh.ccx;
        const double ccy = sh.ccy;
        const double ry = y - ccy;
        const double ca = sh.ca;
        const double sa = sh.sa;
        const double glintScale = 0.55 * gone;
        const std::uint8_t alpha =
          static_cast<std::uint8_t>(std::clamp((1.0 - gone) * 255.0, 0.0, 255.0));
        for (int x = xa; x < xb; ++x) {
          std::uint8_t* px = row + static_cast<std::size_t>(x) * 4u;
          const double rx = x - ccx;
          // Sample from where this pixel WOULD have been before the shard
          // moved, which is what makes the seams show a piece of somewhere else.
          const int sx = roundHalfAway(ccx + rx * ca - ry * sa - ox);
          const int sy = roundHalfAway(ccy + rx * sa + ry * ca - oy);
          if (sx < 0 || sx >= W || sy < 0 || sy >= H) {
            px[0] = px[1] = px[2] = px[3] = 0;
            continue;
          }
          std::uint8_t s[4];
          pic.fetch(sx, sy, s);
          // A glint along the break: the leading edge of a turning shard
          // catches the light, which is what makes glass look like glass
          // rather than like a grid of moving squares. The distance to the
          // shard's edge is a whole number of pixels, so the falloff is read
          // from a table.
          const int edge = std::min(edgeY, std::min(x - xa, (gx + 1) * shard - 1 - x));
          const double glint = glintFalloff[static_cast<std::size_t>(edge)] * glintScale;
          px[0] = static_cast<std::uint8_t>(std::min(255.0, s[0] + (255.0 - s[0]) * glint));
          px[1] = static_cast<std::uint8_t>(std::min(255.0, s[1] + (255.0 - s[1]) * glint));
          px[2] = static_cast<std::uint8_t>(std::min(255.0, s[2] + (255.0 - s[2]) * glint));
          px[3] = alpha;
        }
      }
    }
  });
}

// ---------------------------------------------------------------------------
// buildCloudsTransition - the cue goes behind weather.
//
// A two-octave noise field rises through the frame and eats the outgoing
// picture where it is thickest. The threshold falls with progress, so the holes
// open where the cloud is densest and spread from there: nothing about it is a
// circle or an edge, which is the entire point of having it next to the iris
// and the wipes.
//
// The field DRIFTS with elapsed time as well as opening with progress, so a
// long transition billows instead of sitting still while a threshold slides
// over it. Both terms are in the signature, so it stays deterministic.
//
// Where the cloud is thinning the picture behind it is lifted towards white
// before it goes -- the bright fringe of a cloud edge with light behind it.
// Without that the effect reads as a dissolve through a noise mask.
// ---------------------------------------------------------------------------
void MediaEngine::buildCloudsTransition(const DecodedFrame& outgoing,
                                        std::vector<std::uint8_t>& dst,
                                        double progress, double elapsedSeconds,
                                        std::uint64_t seed) {
  const OutgoingPicture pic = openOutgoing(outgoing);
  if (!pic.ok) { dst.clear(); return; }
  const int W = pic.w;
  const int H = pic.h;
  dst.resize(static_cast<std::size_t>(W) * H * 4u);

  CloudsPrep prep;
  prepareClouds(W, H, progress, elapsedSeconds, seed, prep);
  const int step = prep.step;
  const int gw = prep.gw;
  const int gh = prep.gh;
  const float* field = prep.field.data();
  const float cut = prep.cut;
  const float band = prep.band;
  const float invStep = 1.0f / static_cast<float>(step);

  // ── WHICH CELLS NEED SHADING (as the Portal does it) ──────────────────
  //
  // Bilinear interpolation stays inside the range of its four corners, so a
  // lattice cell whose corners are all well clear of the cloud's soft edge is
  // either untouched picture (open 0: the pixel is the source, opaque) or
  // gone (open 1: transparent). Only cells ON the edge are shaded per pixel.
  // The margin keeps a cell within rounding of the edge on the per-pixel
  // path, so the result is identical to shading every pixel -- which cost
  // 11-12 ms a 4K frame (2026-11-08, measured with DECKBOY_TRANSITION_BENCH).
  enum : std::uint8_t { kKeep = 0, kClear = 1, kShade = 2 };
  const int cw = gw - 1;
  const int ch = gh - 1;
  const float keepAbove = cut + band * 0.5f + 1e-3f;
  const float clearBelow = cut - band * 0.5f - 1e-3f;
  std::vector<std::uint8_t> cellKind(static_cast<std::size_t>(cw) * ch, kShade);
  deckboy::effects::detail::parallelRows(ch, cw * 2, [&](int y0, int y1) {
    for (int gy = y0; gy < y1; ++gy) {
      for (int gx = 0; gx < cw; ++gx) {
        const std::size_t a = static_cast<std::size_t>(gy) * gw + gx;
        const float c0 = field[a];
        const float c1 = field[a + 1];
        const float c2 = field[a + gw];
        const float c3 = field[a + gw + 1];
        const float lo = std::min(std::min(c0, c1), std::min(c2, c3));
        const float hi = std::max(std::max(c0, c1), std::max(c2, c3));
        cellKind[static_cast<std::size_t>(gy) * cw + gx] =
          lo > keepAbove ? kKeep : (hi < clearBelow ? kClear : kShade);
      }
    }
  });

  deckboy::effects::detail::parallelRows(H, W * 4, [&](int y0, int y1) {
    for (int y = y0; y < y1; ++y) {
      const float fy = y * invStep;
      const int gy = static_cast<int>(fy);
      const float wy = fy - gy;
      std::uint8_t* row = dst.data() + static_cast<std::size_t>(y) * W * 4u;
      const std::uint8_t* kinds = cellKind.data() + static_cast<std::size_t>(gy) * cw;
      for (int x = 0; x < W; ++x) {
        const float fx = x * invStep;
        const int gx = static_cast<int>(fx);
        const std::uint8_t kind = kinds[std::min(cw - 1, gx)];
        if (kind == kClear) {
          // The rest of this cell along the row, in one go.
          const int x1 = std::min(W, (gx + 1) * step);
          std::memset(row + static_cast<std::size_t>(x) * 4u, 0,
                      static_cast<std::size_t>(x1 - x) * 4u);
          x = x1 - 1;
          continue;
        }
        if (kind == kKeep) {
          const int x1 = std::min(W, (gx + 1) * step);
          for (; x < x1; ++x) {
            std::uint8_t* px = row + static_cast<std::size_t>(x) * 4u;
            pic.fetch(x, y, px);
            px[3] = 255;
          }
          x = x1 - 1;
          continue;
        }
        const float wx = fx - gx;
        const std::size_t at = static_cast<std::size_t>(gy) * gw + gx;
        const float a = field[at];
        const float b = field[at + 1];
        const float c = field[at + gw];
        const float d = field[at + gw + 1];
        const float top = a + (b - a) * wx;
        const float bot = c + (d - c) * wx;
        const float density = top + (bot - top) * wy;

        // How much of the old picture is still here. 1 outside the cloud,
        // 0 well inside it, soft across `band`.
        const float open = std::clamp((cut - density) / band + 0.5f, 0.0f, 1.0f);
        const float keep = 1.0f - open;
        std::uint8_t* px = row + static_cast<std::size_t>(x) * 4u;
        if (keep <= 0.0f) {
          px[0] = px[1] = px[2] = px[3] = 0;
          continue;
        }
        std::uint8_t s[4];
        pic.fetch(x, y, s);
        // The bright fringe: strongest where the cloud is halfway through this
        // pixel, gone where it has not arrived and where it has finished.
        const float fringe = 4.0f * open * (1.0f - open) * 0.55f;
        px[0] = static_cast<std::uint8_t>(std::min(255.0f, s[0] + (255.0f - s[0]) * fringe));
        px[1] = static_cast<std::uint8_t>(std::min(255.0f, s[1] + (255.0f - s[1]) * fringe));
        px[2] = static_cast<std::uint8_t>(std::min(255.0f, s[2] + (255.0f - s[2]) * fringe));
        px[3] = static_cast<std::uint8_t>(std::clamp(keep * 255.0f, 0.0f, 255.0f));
      }
    }
  });
}

// ---------------------------------------------------------------------------
// buildGhastlyTransition - the cue gives up the ghost.
//
// Three things happen at once, and none of them is a fade:
//
//   * the colour drains out, towards a cold blue-grey rather than towards
//     grey, because a ghost is not a black-and-white photograph;
//   * the picture SMEARS UPWARD, each pixel sampling from further below itself
//     as the transition runs, so the image stretches away instead of thinning;
//   * wisps -- narrow vertical noise columns -- eat it from the bottom, rising
//     faster than the smear, and carry a pale edge where they bite.
//
// The smear samples from below, so the bottom rows run out of picture. They are
// the first to go transparent, which is what puts the ghost's feet in the fog
// and stops it looking like the frame is being scrolled.
// ---------------------------------------------------------------------------
void MediaEngine::buildGhastlyTransition(const DecodedFrame& outgoing,
                                         std::vector<std::uint8_t>& dst,
                                         double progress, double elapsedSeconds,
                                         std::uint64_t seed) {
  const OutgoingPicture pic = openOutgoing(outgoing);
  if (!pic.ok) { dst.clear(); return; }
  const int W = pic.w;
  const int H = pic.h;
  dst.resize(static_cast<std::size_t>(W) * H * 4u);

  GhastlyPrep prep;
  prepareGhastly(W, H, progress, elapsedSeconds, seed, prep);
  const float drain = prep.drain;
  const float lift = prep.lift;
  const float wispSoft = prep.wispSoft;
  const float thin = prep.thin;
  const float* columnLine = prep.columnLine.data();

  deckboy::effects::detail::parallelRows(H, W * 5, [&](int y0, int y1) {
    for (int y = y0; y < y1; ++y) {
      std::uint8_t* row = dst.data() + static_cast<std::size_t>(y) * W * 4u;
      // Where this row samples from. It depends on the row alone, so it is
      // rounded once here rather than once per pixel.
      const int sy = static_cast<int>(std::lround(y + lift));
      for (int x = 0; x < W; ++x) {
        std::uint8_t* px = row + static_cast<std::size_t>(x) * 4u;
        // A per-column wobble so the wisps are columns of different heights
        // rather than one ragged line (computed above, once per column).
        const float line = columnLine[static_cast<std::size_t>(x)];
        // HOW FAR THIS ROW IS ABOVE THE WISP LINE. y grows downward, so a row
        // above the line has (line - y) positive, and keep runs 0 at the line
        // to 1 a soft distance above it.
        //
        // This was written as a clamp and then inverted, which produced exactly
        // the opposite: keep was 0 wherever the picture should have been whole.
        // --transition-dump caught it in one line -- meanAlpha 0 at progress 0,
        // so the cue vanished the instant the take landed, and 0.20 at progress
        // 1, so it never finished either. Neither is visible in a screenshot of
        // a running transition.
        float keep = std::clamp((line - static_cast<float>(y)) / wispSoft, 0.0f, 1.0f);
        // Anything at or below the line has gone.
        if (keep <= 0.0f) {
          px[0] = px[1] = px[2] = px[3] = 0;
          continue;
        }
        if (sy >= H) {
          px[0] = px[1] = px[2] = px[3] = 0;
          continue;
        }
        std::uint8_t s[4];
        pic.fetch(x, sy, s);
        // Drain towards a cold blue-grey, not towards grey.
        const float luma = 0.299f * s[0] + 0.587f * s[1] + 0.114f * s[2];
        const float cr = luma * 0.82f;
        const float cg = luma * 0.90f;
        const float cb = std::min(255.0f, luma * 1.12f + 10.0f);
        float r = s[0] + (cr - s[0]) * drain;
        float g = s[1] + (cg - s[1]) * drain;
        float b = s[2] + (cb - s[2]) * drain;
        // The pale bite at the wisp edge.
        const float bite = 4.0f * keep * (1.0f - keep) * 0.5f;
        r += (235.0f - r) * bite;
        g += (240.0f - g) * bite;
        b += (255.0f - b) * bite;
        px[0] = static_cast<std::uint8_t>(std::clamp(r, 0.0f, 255.0f));
        px[1] = static_cast<std::uint8_t>(std::clamp(g, 0.0f, 255.0f));
        px[2] = static_cast<std::uint8_t>(std::clamp(b, 0.0f, 255.0f));
        // The ghost thins overall as well as being eaten from below.
        px[3] = static_cast<std::uint8_t>(std::clamp(keep * thin * 255.0f, 0.0f, 255.0f));
      }
    }
  });
}

// ---------------------------------------------------------------------------
// planGpuTransition - the four builders' small inputs, packed for transMain
// (engine/gpu_effects.hlsl), which reads `aux` as one flat array of floats.
// ---------------------------------------------------------------------------
bool MediaEngine::planGpuTransition(TransitionStyle style, int width, int height,
                                    double progress, double elapsedSeconds,
                                    std::uint64_t seed, deckboy::gpu::TransitionPlan& plan) {
  using Plan = deckboy::gpu::TransitionPlan;
  if (width < 2 || height < 2) return false;
  plan = Plan{};
  plan.width = width;
  plan.height = height;
  switch (style) {
    case TransitionStyle::Portal: {
      PortalPrep prep;
      preparePortal(width, height, progress, elapsedSeconds, seed, prep);
      plan.style = Plan::Portal;
      plan.i[0] = prep.step;
      plan.i[1] = prep.gw;
      plan.i[2] = prep.gh;
      plan.f[0] = prep.outsideCut;
      plan.f[1] = prep.insideCut;
      plan.f[2] = prep.profileScale;
      plan.aux = std::move(prep.aux);
      return true;
    }
    case TransitionStyle::Shatter: {
      ShatterPrep prep;
      prepareShatter(width, height, progress, elapsedSeconds, seed, prep);
      plan.style = Plan::Shatter;
      plan.i[0] = prep.shard;
      plan.i[1] = prep.shardsX;
      plan.f[0] = static_cast<float>(prep.glintDen);
      // Eight floats a shard: gone, ox, oy, cos, sin, centre x, centre y, 0.
      plan.aux.resize(prep.shards.size() * 8u, 0.0f);
      for (std::size_t k = 0; k < prep.shards.size(); ++k) {
        const ShatterShard& sh = prep.shards[k];
        float* o = plan.aux.data() + k * 8u;
        o[0] = static_cast<float>(sh.gone);
        o[1] = static_cast<float>(sh.ox);
        o[2] = static_cast<float>(sh.oy);
        o[3] = static_cast<float>(sh.ca);
        o[4] = static_cast<float>(sh.sa);
        o[5] = static_cast<float>(sh.ccx);
        o[6] = static_cast<float>(sh.ccy);
      }
      return true;
    }
    case TransitionStyle::Clouds: {
      CloudsPrep prep;
      prepareClouds(width, height, progress, elapsedSeconds, seed, prep);
      plan.style = Plan::Clouds;
      plan.i[0] = prep.step;
      plan.i[1] = prep.gw;
      plan.i[2] = prep.gh;
      plan.f[0] = prep.cut;
      plan.f[1] = prep.band;
      plan.aux = std::move(prep.field);
      return true;
    }
    case TransitionStyle::Ghastly: {
      GhastlyPrep prep;
      prepareGhastly(width, height, progress, elapsedSeconds, seed, prep);
      plan.style = Plan::Ghastly;
      plan.f[0] = prep.lift;
      plan.f[1] = prep.drain;
      plan.f[2] = prep.thin;
      plan.f[3] = prep.wispSoft;
      plan.aux = std::move(prep.columnLine);
      return true;
    }
    default:
      return false;
  }
}

std::shared_ptr<const std::vector<std::uint8_t>> MediaEngine::outgoingRgbaPixels(const DecodedFrame& frame) {
  return outgoingRgba(frame);
}

