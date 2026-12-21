// ============================================================================
// media_engine_patterns.ipp — the static test patterns.
//
// SMPTE bars, panel map, moire, dark detail, uniformity, banding, safe areas,
// boresight, PLUGE, greyscale, convergence, multiburst, window, crosshatch,
// checkerboard, the Pocket test card and the test bars: drawn on the CPU
// straight into a DecodedFrame.
//
// Part of media_engine.cpp — included by it at the place this code used to
// stand, so it is the same translation unit. Do NOT compile it separately.
// ============================================================================

// ── Static pattern builders ─────────────────────────────────────────────────
// These static methods generate procedural test patterns directly into
// DecodedFrame pixel buffers. They're CPU-rendered — no GPU shaders or
// ffmpeg involved. Used by buildPatternFrame() and rebuildPatternFrame().

// Write a single RGBA pixel at (x, y) into a DecodedFrame's pixel buffer.
// Bounds-checked to silently ignore out-of-range coordinates (safe for
// procedural drawing where shapes may extend past frame edges).
void MediaEngine::writePixel(DecodedFrame& frame, int x, int y, SDL_Color color) {
  if (x < 0 || y < 0 || x >= frame.width || y >= frame.height) {
    return;
  }
  size_t offset = static_cast<size_t>(y * frame.width + x) * 4u;
  frame.pixels[offset + 0] = color.r;
  frame.pixels[offset + 1] = color.g;
  frame.pixels[offset + 2] = color.b;
  frame.pixels[offset + 3] = color.a;
}

// Fill a rectangular region with a solid color. Clamps to frame bounds so
// callers don't need to worry about edge clipping. Used extensively by all
// pattern builders to draw bars, blocks, and filled shapes.
//
// One row is written pixel by pixel and the rest are copies of it: the
// per-pixel, per-byte version was most of a Fireside frame (its wall is the
// whole raster, filled twice).
void MediaEngine::fillPixelRect(DecodedFrame& frame, int x, int y, int w, int h, SDL_Color color) {
  const int x0 = std::max(0, x), x1 = std::min(frame.width, x + w);
  const int y0 = std::max(0, y), y1 = std::min(frame.height, y + h);
  if (x0 >= x1 || y0 >= y1 ||
      frame.pixels.size() < static_cast<std::size_t>(frame.width) * frame.height * 4u) {
    return;
  }
  const std::uint8_t px[4] = {color.r, color.g, color.b, color.a};
  const std::size_t stride = static_cast<std::size_t>(frame.width) * 4u;
  const std::size_t bytes = static_cast<std::size_t>(x1 - x0) * 4u;
  std::uint8_t* first = frame.pixels.data() + static_cast<std::size_t>(y0) * stride +
                        static_cast<std::size_t>(x0) * 4u;
  for (std::size_t i = 0; i < bytes; i += 4) {
    std::memcpy(first + i, px, 4);
  }
  for (int py = y0 + 1; py < y1; ++py) {
    std::memcpy(first + static_cast<std::size_t>(py - y0) * stride, first, bytes);
  }
}

// ---------------------------------------------------------------------------
// buildSmpte75Bars — Generate SMPTE 75% color bar test pattern.
//
// Layout (standard broadcast test pattern):
//   Top 2/3:    7 vertical bars at 75% intensity
//               (gray, yellow, cyan, green, magenta, red, blue)
//   Middle 1/12: complementary/reversed bar strips for alignment checking
//   Bottom 1/4:  4 strips (black, white, near-black, super-black) for
//                monitor setup — used to calibrate brightness/contrast
//
// Small colored rectangles at the bottom of each top bar act as label markers
// (contrasting color so they're visible against the bar).
// ---------------------------------------------------------------------------
void MediaEngine::buildSmpte75Bars(DecodedFrame& frame) {
  int W = frame.width, H = frame.height;
  struct Bar { Uint8 r, g, b; };
  // SMPTE 75% bars: each channel is either 0 or 191 (75% of 255)
  constexpr std::array<Bar, 7> bars {{
    {191,191,191},  // gray
    {191,191,  0},  // yellow
    {  0,191,191},  // cyan
    {  0,191,  0},  // green
    {191,  0,191},  // magenta
    {191,  0,  0},  // red
    {  0,  0,191},  // blue
  }};
  int topH   = H * 2 / 3;    // top section: main color bars
  int midH   = H / 12;       // middle section: complementary strips
  int botH   = H - topH - midH;  // bottom section: grayscale setup
  int barW   = W / 7;
  // Draw 7 main color bars (last bar extends to fill remaining width)
  for (int i = 0; i < 7; ++i) {
    SDL_Color c {bars[i].r, bars[i].g, bars[i].b, 255};
    fillPixelRect(frame, i * barW, 0, barW + (i == 6 ? W - 6 * barW : 0), topH, c);
  }
  // Middle strips: complementary pattern for color alignment verification
  constexpr std::array<Bar, 7> midBars {{
    {  0,191,191},  // cyan
    {  0,  0,  0},  // black
    {191,  0,191},  // magenta
    {  0,  0,  0},  // black
    {191,191,191},  // gray
    {  0,  0,  0},  // black
    {  0,  0,191},  // blue
  }};
  for (int i = 0; i < 7; ++i) {
    SDL_Color c {midBars[i].r, midBars[i].g, midBars[i].b, 255};
    fillPixelRect(frame, i * barW, topH, barW + (i == 6 ? W - 6 * barW : 0), midH, c);
  }
  // Bottom: grayscale strips for brightness/contrast calibration
  int botBarW = W / 4;
  fillPixelRect(frame, 0,          topH + midH, botBarW, botH, {  0,  0,  0, 255});  // black
  fillPixelRect(frame, botBarW,    topH + midH, botBarW, botH, {255,255,255, 255});  // white
  fillPixelRect(frame, botBarW*2,  topH + midH, botBarW, botH, { 10, 10, 10, 255});  // near-black
  fillPixelRect(frame, botBarW*3,  topH + midH, W - botBarW*3, botH, { 4,  4,  4, 255});  // super-black
  // Label markers at the bottom of each top bar (contrasting color)
  for (int i = 0; i < 7; ++i) {
    SDL_Color label {bars[i].r > 100 ? Uint8(0) : Uint8(230),
                     bars[i].g > 100 ? Uint8(0) : Uint8(230),
                     bars[i].b > 100 ? Uint8(0) : Uint8(230), 255};
    fillPixelRect(frame, i * barW + 2, topH - 14, barW - 4, 10, label);
  }
}

// ---------------------------------------------------------------------------
// ENGINEERING PATTERNS
//
// Deckboy's own LED page generates these in a browser. The app could draw
// three of them. A site that advertises twelve charts the product does not
// have is the "CI green isn't shipped" mistake pointed the other way, so this
// is the same set, drawn at the output raster instead of downloaded as a PNG
// somebody then has to import at the wrong size.
//
// All of them are pure functions of the frame. None animates: a reference
// level that moves is not a reference.
// ---------------------------------------------------------------------------

// A 3x5 bitmap font. This existed twice already -- as a lambda inside
// buildTestClock and another inside buildFrameCount, each knowing a different
// handful of characters. Two definitions of one thing is the bug CLAUDE.md
// warns about; a third would have been careless.
namespace {

const std::uint8_t* patternGlyphRows(char c) {
  // Each row is three bits, MSB left. Digits first because that is what a
  // panel map is mostly made of.
  static const std::uint8_t digits[10][5] = {
    {7,5,5,5,7}, {2,6,2,2,7}, {7,1,7,4,7}, {7,1,3,1,7}, {5,5,7,1,1},
    {7,4,7,1,7}, {7,4,7,5,7}, {7,1,1,1,1}, {7,5,7,5,7}, {7,5,7,1,7},
  };
  static const std::uint8_t letters[26][5] = {
    {7,5,7,5,5}, {6,5,6,5,6}, {7,4,4,4,7}, {6,5,5,5,6}, {7,4,6,4,7},
    {7,4,6,4,4}, {7,4,5,5,7}, {5,5,7,5,5}, {7,2,2,2,7}, {1,1,1,5,7},
    {5,5,6,5,5}, {4,4,4,4,7}, {5,7,7,5,5}, {7,5,5,5,5}, {7,5,5,5,7},
    {7,5,7,4,4}, {7,5,5,7,3}, {7,5,6,5,5}, {7,4,7,1,7}, {7,2,2,2,2},
    {5,5,5,5,7}, {5,5,5,5,2}, {5,5,7,7,5}, {5,5,2,5,5}, {5,5,2,2,2},
    {7,1,2,4,7},
  };
  static const std::uint8_t colon[5]   = {0,2,0,2,0};
  static const std::uint8_t dot[5]     = {0,0,0,0,2};
  static const std::uint8_t dash[5]    = {0,0,7,0,0};
  static const std::uint8_t slash[5]   = {1,1,2,4,4};
  static const std::uint8_t percent[5] = {5,1,2,4,5};
  static const std::uint8_t plus[5]    = {0,2,7,2,0};
  static const std::uint8_t blank[5]   = {0,0,0,0,0};
  if (c >= '0' && c <= '9') return digits[c - '0'];
  if (c >= 'A' && c <= 'Z') return letters[c - 'A'];
  if (c >= 'a' && c <= 'z') return letters[c - 'a'];
  if (c == ':') return colon;
  if (c == '.') return dot;
  if (c == '-') return dash;
  if (c == '/') return slash;
  if (c == '%') return percent;
  if (c == '+') return plus;
  // For the source card's "IS IT ON, AND NOT IN USE BY ANOTHER APP?".
  static const std::uint8_t comma[5] = {0, 0, 0, 2, 4};
  static const std::uint8_t question[5] = {7, 1, 3, 0, 2};
  if (c == ',') return comma;
  if (c == '?') return question;
  return blank;
}

}  // namespace

int MediaEngine::patternGlyphWidth(std::size_t chars, int scale) {
  if (chars == 0) {
    return 0;
  }
  return static_cast<int>(chars) * 4 * scale - scale;
}

void MediaEngine::drawPatternGlyphs(DecodedFrame& frame, int x, int y,
                                    const std::string& text, int scale,
                                    SDL_Color color) {
  int cx = x;
  for (char c : text) {
    const std::uint8_t* rows = patternGlyphRows(c);
    for (int ry = 0; ry < 5; ++ry) {
      for (int rx = 0; rx < 3; ++rx) {
        if (rows[ry] & (4 >> rx)) {
          fillPixelRect(frame, cx + rx * scale, y + ry * scale, scale, scale, color);
        }
      }
    }
    cx += 4 * scale;
  }
}

// ---------------------------------------------------------------------------
// buildPanelMap -- every tile numbered, with its own pixel origin inside it
// and a corner marker that differs in each corner of the wall.
//
// This is the pattern that turns "something is wrong up there" into "row 3,
// column 7". A swapped tile shows the wrong number, a rotated one shows the
// marker on the wrong side, and a dead receiver card shows nothing at all.
//
// The tile size is the operator's, not a guess: a wall of 168x168 panels
// mapped as 128x128 puts every label in the wrong place, which is worse than
// no map.
// ---------------------------------------------------------------------------
// ANIMATED, ON ASK (James, 2026-11-04: "the led test pattern should be
// animated and beautiful too, at least optionally"): the same map over a slow
// colour wave that flows across the wall, with each tile lit in turn in
// reading order -- R1C1, R1C2... -- so a tile cabled out of sequence shows as
// the light jumping. Labels, origins, corners and header are drawn exactly as
// on the plain map, over a wash kept dark enough to read them.
void MediaEngine::buildPanelMap(DecodedFrame& frame, int panelW, int panelH, double t) {
  const int W = frame.width;
  const int H = frame.height;
  panelW = std::clamp(panelW, 8, std::max(8, W));
  panelH = std::clamp(panelH, 8, std::max(8, H));
  fillPixelRect(frame, 0, 0, W, H, {0, 0, 0, 255});

  const int cols = (W + panelW - 1) / panelW;
  const int rows = (H + panelH - 1) / panelH;
  // Alternating tile wash, so the grid reads even where a label does not fit.
  for (int r = 0; r < rows; ++r) {
    for (int c = 0; c < cols; ++c) {
      const int x = c * panelW;
      const int y = r * panelH;
      const int w = std::min(panelW, W - x);
      const int h = std::min(panelH, H - y);
      const bool alt = ((r + c) & 1) != 0;
      if (t < 0.0) {
        fillPixelRect(frame, x, y, w, h, alt ? SDL_Color {16, 16, 22, 255}
                                             : SDL_Color {28, 28, 36, 255});
        // Tile edges, one pixel, so a seam is visible at 1:1 and nowhere else.
        fillPixelRect(frame, x, y, w, 1, {90, 90, 110, 255});
        fillPixelRect(frame, x, y, 1, h, {90, 90, 110, 255});
      } else {
        // The wave: a hue that drifts along a diagonal across the wall, at a
        // depth that keeps white labels readable, the checker kept as a lift.
        const double phase = c * 0.045 + r * 0.07 - t * 0.06;
        const double hue = (phase - std::floor(phase)) * 6.0;
        auto channel = [&](double offset) {
          double k = std::fmod(hue + offset, 6.0);
          const double v = std::clamp(std::min(k, 4.0 - k), 0.0, 1.0);
          return v;
        };
        const double depth = alt ? 70.0 : 92.0;
        // Reading order: one tile at a time, about four a second, round
        // and round the wall.
        const int lit = static_cast<int>(std::floor(t * 4.0)) % std::max(1, cols * rows);
        const bool hot = r * cols + c == lit;
        const double lift = hot ? 1.0 : 0.0;
        const SDL_Color wash {
          static_cast<Uint8>(std::clamp(18.0 + depth * channel(5.0) + lift * 90.0, 0.0, 255.0)),
          static_cast<Uint8>(std::clamp(18.0 + depth * channel(3.0) + lift * 90.0, 0.0, 255.0)),
          static_cast<Uint8>(std::clamp(18.0 + depth * channel(1.0) + lift * 90.0, 0.0, 255.0)), 255};
        fillPixelRect(frame, x, y, w, h, wash);
        // Edges that breathe, brighter on the tile being lit.
        const double breath = 0.5 + 0.5 * std::sin(t * 2.4 + (r + c) * 0.5);
        const Uint8 e = static_cast<Uint8>(std::clamp(110.0 + 100.0 * breath + lift * 45.0, 0.0, 255.0));
        fillPixelRect(frame, x, y, w, 1, {e, e, static_cast<Uint8>(std::min(255, e + 20)), 255});
        fillPixelRect(frame, x, y, 1, h, {e, e, static_cast<Uint8>(std::min(255, e + 20)), 255});
        if (hot) {
          const int b = std::max(2, std::min(w, h) / 24);
          fillPixelRect(frame, x, y, w, b, {255, 255, 255, 255});
          fillPixelRect(frame, x, y + h - b, w, b, {255, 255, 255, 255});
          fillPixelRect(frame, x, y, b, h, {255, 255, 255, 255});
          fillPixelRect(frame, x + w - b, y, b, h, {255, 255, 255, 255});
        }
      }

      // R<row>C<col> as large as the tile allows, then the pixel origin under
      // it. The origin is what catches a panel cabled into the wrong port:
      // the number can look plausible while the coordinates do not.
      char label[32];
      std::snprintf(label, sizeof(label), "R%dC%d", r + 1, c + 1);
      const std::string text(label);
      int scale = std::max(1, std::min((h - 6) / 7,
                                       (w - 6) / (4 * static_cast<int>(text.size()))));
      const int tw = patternGlyphWidth(text.size(), scale);
      // A WALL IS RARELY A WHOLE NUMBER OF PANELS TALL, so the bottom row is
      // often a sliver. Clamped inside the tile: centring blindly drew a short
      // tile's label on the tile ABOVE it, which is the one thing a panel map
      // must never do.
      const int labelY = y + std::max(1, std::min(h - 5 * scale - 1,
                                                  h / 2 - 5 * scale));
      drawPatternGlyphs(frame, x + (w - tw) / 2, labelY, text, scale,
                        {235, 235, 245, 255});

      char origin[40];
      std::snprintf(origin, sizeof(origin), "%d.%d", x, y);
      const std::string otext(origin);
      const int oscale = std::max(1, scale / 2);
      const int ow = patternGlyphWidth(otext.size(), oscale);
      const int originY = labelY + 6 * scale;
      if (ow < w - 4 && originY + 5 * oscale < y + h) {
        drawPatternGlyphs(frame, x + (w - ow) / 2, originY, otext, oscale,
                          {120, 190, 255, 255});
      }
    }
  }

  // Corner markers, each a different shape AND colour, so a wall rotated 180
  // degrees is obvious from the back of the room rather than from the numbers.
  // HOLLOW, and small. Solid blocks the size of a tile hid the very numbers
  // the map is for -- the top-right one covered R1C15 completely.
  const int m = std::max(8, std::min(W, H) / 24);
  const int mt = std::max(2, m / 6);
  fillPixelRect(frame, 0, 0, m, mt, {255, 60, 60, 255});             // TL: bar
  fillPixelRect(frame, 0, 0, mt, m, {255, 60, 60, 255});
  fillPixelRect(frame, W - m, 0, m, mt, {60, 220, 90, 255});         // TR: box
  fillPixelRect(frame, W - m, 0, mt, m, {60, 220, 90, 255});
  fillPixelRect(frame, W - mt, 0, mt, m, {60, 220, 90, 255});
  fillPixelRect(frame, W - m, m - mt, m, mt, {60, 220, 90, 255});
  for (int i = 0; i < m; i += 2) {                                   // BL: wedge
    fillPixelRect(frame, 0, H - 1 - i, m - i, 1, {90, 140, 255, 255});
  }
  for (int i = 0; i < m; i += std::max(2, m / 6)) {                  // BR: rings
    fillPixelRect(frame, W - m + i, H - m + i, m - 2 * i, 1, {255, 210, 60, 255});
    fillPixelRect(frame, W - m + i, H - 1 - i, m - 2 * i, 1, {255, 210, 60, 255});
    fillPixelRect(frame, W - m + i, H - m + i, 1, m - 2 * i, {255, 210, 60, 255});
    fillPixelRect(frame, W - 1 - i, H - m + i, 1, m - 2 * i, {255, 210, 60, 255});
  }

  // What the wall claims to be, spelled out. A map with no header is a map
  // somebody will photograph and then not be able to identify.
  char header[96];
  std::snprintf(header, sizeof(header), "%dX%d  %dX%d TILE  %dC %dR",
                W, H, panelW, panelH, cols, rows);
  const std::string htext(header);
  // ALONG THE BOTTOM EDGE, not the top: centred at the top it sat squarely on
  // the first row of tiles and hid R1's labels -- the map's own header
  // destroying the map.
  //
  // SIZED TO THE SLIVER. A wall is rarely a whole number of panels tall, so
  // the last row is usually a part-tile with no room for a label of its own;
  // a header that fits in exactly that strip costs nothing. Sized by height
  // alone it was 126px tall on a 1080 raster and swallowed row 8 as well.
  const int sliverH = H - (rows - 1) * panelH;
  const int budget = (sliverH >= 18 && sliverH < panelH) ? sliverH : panelH / 3;
  const int hscale = std::max(1, std::min(budget / 9,
                       W / (4 * static_cast<int>(htext.size()) + 8)));
  const int hw = patternGlyphWidth(htext.size(), hscale);
  const int plateH = 9 * hscale;
  const int hy = H - plateH + 2 * hscale;
  fillPixelRect(frame, (W - hw) / 2 - 4 * hscale, H - plateH,
                hw + 8 * hscale, plateH, {0, 0, 0, 255});
  drawPatternGlyphs(frame, (W - hw) / 2, hy, htext, hscale,
                    {255, 255, 255, 255});
}

// ---------------------------------------------------------------------------
// buildMoire -- one-pixel checkerboard, plus one-pixel horizontal and vertical
// line fields.
//
// This one only means anything at 1:1. If it looks soft or swims, something in
// the chain is scaling -- which is the fact it exists to establish, before any
// argument about the camera.
// ---------------------------------------------------------------------------
void MediaEngine::buildMoire(DecodedFrame& frame) {
  const int W = frame.width;
  const int H = frame.height;
  const int bandH = std::max(1, H / 3);
  for (int y = 0; y < H; ++y) {
    const int band = std::min(2, y / std::max(1, bandH));
    for (int x = 0; x < W; ++x) {
      bool on = false;
      if (band == 0) {
        on = ((x + y) & 1) != 0;        // checker
      } else if (band == 1) {
        on = (y & 1) != 0;              // horizontal lines
      } else {
        on = (x & 1) != 0;              // vertical lines
      }
      writePixel(frame, x, y, on ? SDL_Color {255, 255, 255, 255}
                                 : SDL_Color {0, 0, 0, 255});
    }
  }
  // Band labels on a plate, since three fields of one-pixel detail are hard to
  // tell apart in a photograph of the wall.
  const int scale = std::max(1, std::min(H / 90, W / 200));
  const char* names[3] = {"CHECKER 1PX", "H LINES 1PX", "V LINES 1PX"};
  for (int band = 0; band < 3; ++band) {
    const std::string t(names[band]);
    const int tw = patternGlyphWidth(t.size(), scale);
    const int ty = band * bandH + bandH / 2 - 3 * scale;
    fillPixelRect(frame, 6 * scale, ty - 2 * scale, tw + 6 * scale, 9 * scale,
                  {0, 0, 0, 255});
    drawPatternGlyphs(frame, 9 * scale, ty, t, scale, {255, 120, 60, 255});
  }
}

// ---------------------------------------------------------------------------
// buildDarkDetail -- steps from black to 12%, which is where LED walls
// actually struggle.
//
// Crushed blacks, a grey floor that is not black, and tiles that disagree with
// each other down here long before they disagree in the light. A 0-100%
// staircase hides all of it in one step.
// ---------------------------------------------------------------------------
void MediaEngine::buildDarkDetail(DecodedFrame& frame) {
  const int W = frame.width;
  const int H = frame.height;
  constexpr int kSteps = 13;                 // 0% .. 12% in 1% steps
  const int stepW = std::max(1, W / kSteps);
  fillPixelRect(frame, 0, 0, W, H, {0, 0, 0, 255});
  const int scale = std::max(1, std::min(H / 40, W / 140));
  for (int i = 0; i < kSteps; ++i) {
    const int x = i * stepW;
    const int w = (i == kSteps - 1) ? (W - x) : stepW;
    const Uint8 v = static_cast<Uint8>(std::lround(255.0 * i / 100.0));
    fillPixelRect(frame, x, 0, w, H - 12 * scale, {v, v, v, 255});
    char label[8];
    std::snprintf(label, sizeof(label), "%d%%", i);
    const std::string t(label);
    const int tw = patternGlyphWidth(t.size(), scale);
    drawPatternGlyphs(frame, x + (w - tw) / 2, H - 9 * scale, t, scale,
                      {200, 200, 200, 255});
  }
}

// ---------------------------------------------------------------------------
// buildUniformity -- flat fields at 25/50/75/100 and full R, G, B.
//
// Flat colour is unforgiving. A panel from a different LED batch shows up at
// once, and so does a dead pixel, neither of which a busy picture reveals.
// ---------------------------------------------------------------------------
void MediaEngine::buildUniformity(DecodedFrame& frame) {
  const int W = frame.width;
  const int H = frame.height;
  const SDL_Color fields[7] = {
    { 64,  64,  64, 255}, {128, 128, 128, 255}, {191, 191, 191, 255},
    {255, 255, 255, 255}, {255,   0,   0, 255}, {  0, 255,   0, 255},
    {  0,   0, 255, 255},
  };
  const char* names[7] = {"25%", "50%", "75%", "100%", "RED", "GREEN", "BLUE"};
  const int cellW = std::max(1, W / 4);
  const int cellH = std::max(1, H / 2);
  const int scale = std::max(1, std::min(cellH / 14, cellW / 40));
  for (int i = 0; i < 7; ++i) {
    const int cx = (i % 4) * cellW;
    const int cy = (i / 4) * cellH;
    const int w = (i % 4 == 3) ? (W - cx) : cellW;
    const int h = (i / 4 == 1) ? (H - cy) : cellH;
    fillPixelRect(frame, cx, cy, w, h, fields[i]);
    // Ink chosen against the field it sits on, or the label vanishes on white
    // and on the 25% patch alike.
    const bool bright = fields[i].r + fields[i].g + fields[i].b > 300;
    const std::string t(names[i]);
    const int tw = patternGlyphWidth(t.size(), scale);
    drawPatternGlyphs(frame, cx + (w - tw) / 2, cy + h - 10 * scale, t, scale,
                      bright ? SDL_Color {0, 0, 0, 255}
                             : SDL_Color {235, 235, 235, 255});
  }
  // The eighth cell is black, which is a reference too.
  fillPixelRect(frame, 3 * cellW, cellH, W - 3 * cellW, H - cellH, {0, 0, 0, 255});
  const std::string t("BLACK");
  const int tw = patternGlyphWidth(t.size(), scale);
  drawPatternGlyphs(frame, 3 * cellW + (W - 3 * cellW - tw) / 2, H - 10 * scale,
                    t, scale, {120, 120, 120, 255});
}

// ---------------------------------------------------------------------------
// buildBandingRamps -- horizontal ramps per channel and in grey.
//
// For finding the bit depth you are REALLY getting after processing. A 10-bit
// chain that has been quietly truncated to 8 shows its steps here and nowhere
// else in a show.
// ---------------------------------------------------------------------------
void MediaEngine::buildBandingRamps(DecodedFrame& frame) {
  const int W = frame.width;
  const int H = frame.height;
  const int bandH = std::max(1, H / 4);
  for (int y = 0; y < H; ++y) {
    const int band = std::min(3, y / bandH);
    for (int x = 0; x < W; ++x) {
      // Rounded, not truncated: a truncating ramp has a step at the top end
      // that belongs to the arithmetic rather than to the display.
      const Uint8 v = static_cast<Uint8>(std::lround(255.0 * x / std::max(1, W - 1)));
      SDL_Color c {0, 0, 0, 255};
      if (band == 0)      c = {v, v, v, 255};
      else if (band == 1) c = {v, 0, 0, 255};
      else if (band == 2) c = {0, v, 0, 255};
      else                c = {0, 0, v, 255};
      writePixel(frame, x, y, c);
    }
  }
  const int scale = std::max(1, std::min(bandH / 10, W / 120));
  const char* names[4] = {"GREY", "RED", "GREEN", "BLUE"};
  for (int band = 0; band < 4; ++band) {
    const std::string t(names[band]);
    const int tw = patternGlyphWidth(t.size(), scale);
    const int ty = band * bandH + 3 * scale;
    fillPixelRect(frame, 4 * scale, ty - 2 * scale, tw + 6 * scale, 9 * scale,
                  {0, 0, 0, 255});
    drawPatternGlyphs(frame, 7 * scale, ty, t, scale, {255, 255, 255, 255});
  }
}

// ---------------------------------------------------------------------------
// buildSafeAreas -- centre cross, thirds, and 90% / 80% boxes.
//
// So content can be framed against the wall's REAL aspect rather than a guess.
// The percentages are of the raster, which on an LED wall is the only frame
// that exists -- there is no overscan to allow for and pretending otherwise
// wastes the top and bottom of a wall somebody paid for.
// ---------------------------------------------------------------------------
void MediaEngine::buildSafeAreas(DecodedFrame& frame) {
  const int W = frame.width;
  const int H = frame.height;
  fillPixelRect(frame, 0, 0, W, H, {14, 14, 18, 255});
  const int t = std::max(1, std::min(W, H) / 400 + 1);

  auto box = [&](double frac, SDL_Color c) {
    const int ix = static_cast<int>(std::lround(W * (1.0 - frac) / 2.0));
    const int iy = static_cast<int>(std::lround(H * (1.0 - frac) / 2.0));
    const int bw = W - ix * 2;
    const int bh = H - iy * 2;
    fillPixelRect(frame, ix, iy, bw, t, c);
    fillPixelRect(frame, ix, iy + bh - t, bw, t, c);
    fillPixelRect(frame, ix, iy, t, bh, c);
    fillPixelRect(frame, ix + bw - t, iy, t, bh, c);
  };
  box(0.90, {80, 200, 110, 255});
  box(0.80, {240, 190, 70, 255});

  // Thirds, for framing rather than for safety.
  for (int i = 1; i <= 2; ++i) {
    fillPixelRect(frame, W * i / 3, 0, t, H, {70, 70, 90, 255});
    fillPixelRect(frame, 0, H * i / 3, W, t, {70, 70, 90, 255});
  }
  // Centre cross last, over everything, because it is the reference.
  fillPixelRect(frame, W / 2 - t, 0, t * 2, H, {230, 60, 60, 255});
  fillPixelRect(frame, 0, H / 2 - t, W, t * 2, {230, 60, 60, 255});

  const int scale = std::max(1, std::min(H / 50, W / 90));
  // EACH LABEL INSIDE THE BOX IT NAMES, on its own corner. Both were placed at
  // the top-left of their own box, and at 90% versus 80% those two corners are
  // close enough that the words sat on top of one another -- which is the
  // failure this pattern exists to help people avoid.
  drawPatternGlyphs(frame, W / 2 - W * 45 / 100 + 3 * scale,
                    H / 2 - H * 45 / 100 + 3 * scale, "90%", scale,
                    {80, 200, 110, 255});
  drawPatternGlyphs(frame, W / 2 + W * 40 / 100 - patternGlyphWidth(3, scale) - 3 * scale,
                    H / 2 + H * 40 / 100 - 8 * scale, "80%", scale,
                    {240, 190, 70, 255});
  char dims[40];
  std::snprintf(dims, sizeof(dims), "%dX%d", W, H);
  const std::string dt(dims);
  drawPatternGlyphs(frame, (W - patternGlyphWidth(dt.size(), scale)) / 2,
                    H / 2 + 4 * scale, dt, scale, {200, 200, 210, 255});
}

// ---------------------------------------------------------------------------
// buildBoresight -- the alignment chart: centre cross, concentric rings, and
// markers at each corner and edge midpoint.
//
// For lining a projector or a camera up on the middle of the screen when the
// content has not been built yet.
// ---------------------------------------------------------------------------
void MediaEngine::buildBoresight(DecodedFrame& frame) {
  const int W = frame.width;
  const int H = frame.height;
  fillPixelRect(frame, 0, 0, W, H, {0, 0, 0, 255});
  const int cx = W / 2;
  const int cy = H / 2;
  const int t = std::max(1, std::min(W, H) / 500 + 1);

  // Rings every 1/8 of the short half-side. Drawn by scanning rows rather than
  // by stepping an angle: an angular walk leaves gaps in the near-horizontal
  // parts of a large circle, which reads as a broken pattern.
  const int maxR = std::min(W, H) / 2;
  const int ringStep = std::max(4, maxR / 8);
  for (int y = 0; y < H; ++y) {
    const double dy = static_cast<double>(y - cy);
    for (int x = 0; x < W; ++x) {
      const double dx = static_cast<double>(x - cx);
      const double r = std::sqrt(dx * dx + dy * dy);
      const double m = std::fmod(r, static_cast<double>(ringStep));
      if (m < t && r <= maxR) {
        writePixel(frame, x, y, {90, 170, 255, 255});
      }
    }
  }
  // Cross and diagonals.
  fillPixelRect(frame, cx - t, 0, t * 2, H, {255, 255, 255, 255});
  fillPixelRect(frame, 0, cy - t, W, t * 2, {255, 255, 255, 255});
  for (int i = 0; i < std::min(W, H); ++i) {
    const int dx = (i - std::min(W, H) / 2);
    writePixel(frame, cx + dx, cy + dx, {70, 70, 80, 255});
    writePixel(frame, cx + dx, cy - dx, {70, 70, 80, 255});
  }
  // Centre bullseye, so the exact middle is a point and not an intersection of
  // two lines that a lens can blur into a smudge.
  for (int r = 0; r < std::max(3, maxR / 40); ++r) {
    fillPixelRect(frame, cx - r, cy - r, r * 2 + 1, r * 2 + 1,
                  {255, 60, 60, 255});
  }
  // Edge and corner markers.
  const int m = std::max(6, std::min(W, H) / 20);
  const SDL_Color mk {255, 210, 60, 255};
  fillPixelRect(frame, 0, 0, m, t * 2, mk);
  fillPixelRect(frame, 0, 0, t * 2, m, mk);
  fillPixelRect(frame, W - m, 0, m, t * 2, mk);
  fillPixelRect(frame, W - t * 2, 0, t * 2, m, mk);
  fillPixelRect(frame, 0, H - t * 2, m, t * 2, mk);
  fillPixelRect(frame, 0, H - m, t * 2, m, mk);
  fillPixelRect(frame, W - m, H - t * 2, m, t * 2, mk);
  fillPixelRect(frame, W - t * 2, H - m, t * 2, m, mk);
  fillPixelRect(frame, cx - m / 2, 0, m, t * 2, mk);
  fillPixelRect(frame, cx - m / 2, H - t * 2, m, t * 2, mk);
  fillPixelRect(frame, 0, cy - m / 2, t * 2, m, mk);
  fillPixelRect(frame, W - t * 2, cy - m / 2, t * 2, m, mk);
}

// ---------------------------------------------------------------------------
// buildPluge -- black level. Bars just below, at, and just above black.
//
// Set brightness so the below-black bar is invisible and the above-black one
// is only just visible. Everything else about a wall's picture is downstream
// of getting this right, which is why it is its own chart and not a strip.
// ---------------------------------------------------------------------------
void MediaEngine::buildPluge(DecodedFrame& frame) {
  const int W = frame.width;
  const int H = frame.height;
  fillPixelRect(frame, 0, 0, W, H, {16, 16, 16, 255});
  // -2%, 0, +2%, +4% around a 16-code black, in 8-bit terms.
  const int levels[4] = {12, 16, 21, 26};
  const char* names[4] = {"-2%", "BLACK", "+2%", "+4%"};
  const int barW = std::max(1, W / 6);
  const int barH = std::max(1, H * 3 / 5);
  const int y0 = (H - barH) / 2;
  const int scale = std::max(1, std::min(H / 40, W / 110));
  for (int i = 0; i < 4; ++i) {
    const int x = W / 2 - barW * 2 + i * barW;
    const Uint8 v = static_cast<Uint8>(levels[i]);
    fillPixelRect(frame, x, y0, barW, barH, {v, v, v, 255});
    const std::string t(names[i]);
    const int tw = patternGlyphWidth(t.size(), scale);
    drawPatternGlyphs(frame, x + (barW - tw) / 2, y0 + barH + 4 * scale, t,
                      scale, {170, 170, 170, 255});
  }
  // A 100% white patch for the other end of the range, so peak and floor are
  // set from one chart.
  fillPixelRect(frame, W / 2 + barW * 2, y0, barW, barH, {255, 255, 255, 255});
  const std::string wt("100%");
  drawPatternGlyphs(frame, W / 2 + barW * 2 +
                      (barW - patternGlyphWidth(wt.size(), scale)) / 2,
                    y0 + barH + 4 * scale, wt, scale, {170, 170, 170, 255});
}

// ---------------------------------------------------------------------------
// buildGreyscaleSteps -- an 11-step staircase, 0 to 100 in tens.
//
// Gamma and grey tracking. A wall that goes green in the mids or loses the top
// two steps shows it here in a second.
// ---------------------------------------------------------------------------
void MediaEngine::buildGreyscaleSteps(DecodedFrame& frame) {
  const int W = frame.width;
  const int H = frame.height;
  constexpr int kSteps = 11;
  const int stepW = std::max(1, W / kSteps);
  const int scale = std::max(1, std::min(H / 30, W / 130));
  for (int i = 0; i < kSteps; ++i) {
    const int x = i * stepW;
    const int w = (i == kSteps - 1) ? (W - x) : stepW;
    const Uint8 v = static_cast<Uint8>(std::lround(255.0 * i / (kSteps - 1)));
    fillPixelRect(frame, x, 0, w, H, {v, v, v, 255});
    char label[8];
    std::snprintf(label, sizeof(label), "%d", i * 10);
    const std::string t(label);
    const int tw = patternGlyphWidth(t.size(), scale);
    drawPatternGlyphs(frame, x + (w - tw) / 2, H - 10 * scale, t, scale,
                      v > 128 ? SDL_Color {0, 0, 0, 255}
                              : SDL_Color {230, 230, 230, 255});
  }
}

// ---------------------------------------------------------------------------
// buildConvergence -- a fine white grid on black, one pixel wide.
//
// Distinct from crosshatch, which is a 64px geometry grid with a safe area on
// it. This is tight and plain: it is for looking at colour fringing on an
// edge, so anything else in the frame is a distraction.
// ---------------------------------------------------------------------------
void MediaEngine::buildConvergence(DecodedFrame& frame) {
  const int W = frame.width;
  const int H = frame.height;
  fillPixelRect(frame, 0, 0, W, H, {0, 0, 0, 255});
  const int step = std::max(8, std::min(W, H) / 36);
  // Anchored to the centre so the middle lines land on the exact centre at any
  // raster -- the same fix buildCrosshatch needed.
  for (int x = ((W / 2) % step); x < W; x += step) {
    fillPixelRect(frame, x, 0, 1, H, {255, 255, 255, 255});
  }
  for (int y = ((H / 2) % step); y < H; y += step) {
    fillPixelRect(frame, 0, y, W, 1, {255, 255, 255, 255});
  }
  // Pure R, G and B crosses along the top and bottom: fringing is a colour
  // fault, and a white grid alone does not say WHICH channel is off.
  const int m = std::max(10, std::min(W, H) / 10);
  const SDL_Color rgb[3] = {{255, 0, 0, 255}, {0, 255, 0, 255}, {0, 0, 255, 255}};
  const int px[3] = {m, W / 2, W - m};
  for (int i = 0; i < 3; ++i) {
    fillPixelRect(frame, px[i] - m / 2, m - 1, m, 2, rgb[i]);
    fillPixelRect(frame, px[i] - 1, m - m / 2, 2, m, rgb[i]);
    fillPixelRect(frame, px[i] - m / 2, H - m - 1, m, 2, rgb[i]);
    fillPixelRect(frame, px[i] - 1, H - m - m / 2, 2, m, rgb[i]);
  }
}

// ---------------------------------------------------------------------------
// buildMultiburst -- vertical bar packets at rising frequencies.
//
// Bandwidth and scaling. The finest packet going grey means detail is being
// lost somewhere between here and the panel, and WHICH packet fails says
// roughly where.
// ---------------------------------------------------------------------------
void MediaEngine::buildMultiburst(DecodedFrame& frame) {
  const int W = frame.width;
  const int H = frame.height;
  fillPixelRect(frame, 0, 0, W, H, {128, 128, 128, 255});
  // Bar half-periods in pixels. 1 is the Nyquist case and the one that
  // actually catches a scaler.
  const int periods[6] = {16, 8, 4, 3, 2, 1};
  const int packW = std::max(1, W / 6);
  const int packH = std::max(1, H * 3 / 4);
  const int y0 = (H - packH) / 2;
  const int scale = std::max(1, std::min(H / 34, W / 130));
  for (int p = 0; p < 6; ++p) {
    const int x0 = p * packW;
    const int w = (p == 5) ? (W - x0) : packW;
    for (int x = x0; x < x0 + w; ++x) {
      const bool on = ((x - x0) / periods[p]) % 2 == 0;
      fillPixelRect(frame, x, y0, 1, packH,
                    on ? SDL_Color {255, 255, 255, 255}
                       : SDL_Color {0, 0, 0, 255});
    }
    char label[16];
    std::snprintf(label, sizeof(label), "%dPX", periods[p]);
    const std::string t(label);
    const int tw = patternGlyphWidth(t.size(), scale);
    drawPatternGlyphs(frame, x0 + (w - tw) / 2, y0 + packH + 4 * scale, t,
                      scale, {20, 20, 20, 255});
  }
}

// ---------------------------------------------------------------------------
// buildWindowPattern -- a white window of a given area on black.
//
// For peak brightness at a realistic average picture level. A wall that hits
// its rated nits on a 10% window and nowhere near it on a full field is
// behaving normally, and this is how that gets measured rather than argued
// about.
// ---------------------------------------------------------------------------
void MediaEngine::buildWindowPattern(DecodedFrame& frame, int percent) {
  const int W = frame.width;
  const int H = frame.height;
  percent = std::clamp(percent, 1, 100);
  fillPixelRect(frame, 0, 0, W, H, {0, 0, 0, 255});
  // A window of `percent` AREA, keeping the raster's aspect so the shape does
  // not change as the size does.
  const double side = std::sqrt(percent / 100.0);
  const int ww = std::max(1, static_cast<int>(std::lround(W * side)));
  const int wh = std::max(1, static_cast<int>(std::lround(H * side)));
  fillPixelRect(frame, (W - ww) / 2, (H - wh) / 2, ww, wh,
                {255, 255, 255, 255});
  char label[16];
  std::snprintf(label, sizeof(label), "%d%% WINDOW", percent);
  const std::string t(label);
  const int scale = std::max(1, std::min(H / 40, W / 130));
  const int tw = patternGlyphWidth(t.size(), scale);
  drawPatternGlyphs(frame, (W - tw) / 2, H - 12 * scale, t, scale,
                    {150, 150, 150, 255});
}

// ---------------------------------------------------------------------------
// buildCrosshatch — Generate a crosshatch grid test pattern.
//
// White grid lines on black background at 64px intervals, plus:
//   - Red crosshair at the exact center (for alignment)
//   - Green safe-area rectangle at 10% inset (title-safe zone guide)
//
// phaseX/phaseY shift the grid for the -motion animated variant.
// ---------------------------------------------------------------------------
void MediaEngine::buildCrosshatch(DecodedFrame& frame, int phaseX, int phaseY) {
  int W = frame.width;
  int H = frame.height;
  constexpr int kStep = 64;  // grid spacing in pixels
  // Wrap phase to grid period to prevent drift accumulation
  int shiftX = ((phaseX % kStep) + kStep) % kStep;
  int shiftY = ((phaseY % kStep) + kStep) % kStep;
  // Black background
  fillPixelRect(frame, 0, 0, W, H, {0, 0, 0, 255});
  // Grid anchored to the CENTER so lines coincide with the red crosshair at
  // every raster (the old 0,0-anchored grid only lined up when W/2 and H/2
  // happened to be multiples of the step — at 1920x1080 the horizontal
  // center line floated 28px off the grid).
  int firstX = ((W / 2 - 1 - shiftX) % kStep + kStep) % kStep - kStep;
  for (int x = firstX; x < W; x += kStep) {
    fillPixelRect(frame, x, 0, 2, H, {255, 255, 255, 255});
  }
  int firstY = ((H / 2 - 1 - shiftY) % kStep + kStep) % kStep - kStep;
  for (int y = firstY; y < H; y += kStep) {
    fillPixelRect(frame, 0, y, W, 2, {255, 255, 255, 255});
  }
  // Red center crosshair (alignment reference)
  fillPixelRect(frame, W / 2 - 1, 0,     2, H, {220,  40,  40, 255});
  fillPixelRect(frame, 0,     H / 2 - 1, W, 2, {220,  40,  40, 255});
  // Green safe-area rectangle at 10% inset (broadcast title-safe zone)
  int sx = W / 10;
  int sy = H / 10;
  fillPixelRect(frame, sx, sy, W - sx * 2, 2, {60, 180, 60, 200});
  fillPixelRect(frame, sx, sy, 2, H - sy * 2, {60, 180, 60, 200});
  fillPixelRect(frame, W - sx - 2, sy, 2, H - sy * 2, {60, 180, 60, 200});
  fillPixelRect(frame, sx, H - sy - 2, W - sx * 2, 2, {60, 180, 60, 200});
}

// ---------------------------------------------------------------------------
// buildCheckerboard — Generate a black-and-white checkerboard test pattern.
//
// 64px cells in a standard checkerboard layout. phaseX/phaseY scroll the
// pattern for the -motion animated variant. cellOffsetX/Y track which
// cell-parity we're in so the checkerboard pattern remains consistent
// as it scrolls (otherwise the phase shift would flip black/white cells).
// ---------------------------------------------------------------------------
void MediaEngine::buildCheckerboard(DecodedFrame& frame, int phaseX, int phaseY) {
  int W = frame.width;
  int H = frame.height;
  constexpr int cell = 64;
  int shiftX = ((phaseX % cell) + cell) % cell;
  int shiftY = ((phaseY % cell) + cell) % cell;
  // Track cell-level offset so parity is maintained during scrolling
  int cellOffsetX = (phaseX - shiftX) / cell;
  int cellOffsetY = (phaseY - shiftY) / cell;
  for (int row = 0;; ++row) {
    int y = row * cell - shiftY;
    if (y >= H) {
      break;
    }
    int y0 = std::max(0, y);
    int y1 = std::min(H, y + cell);
    if (y1 <= y0) {
      continue;
    }
    for (int col = 0;; ++col) {
      int x = col * cell - shiftX;
      if (x >= W) {
        break;
      }
      int x0 = std::max(0, x);
      int x1 = std::min(W, x + cell);
      if (x1 <= x0) {
        continue;
      }
      bool white = ((row + col + cellOffsetX + cellOffsetY) % 2) == 0;
      SDL_Color c = white ? SDL_Color{255, 255, 255, 255}
                          : SDL_Color{0, 0, 0, 255};
      fillPixelRect(frame, x0, y0, x1 - x0, y1 - y0, c);
    }
  }
}

// ---------------------------------------------------------------------------
// buildPocketTest — Generate animated pixel-art island scene.
//
// This is the signature "pocket test" pattern — a charming animated beach
// scene rendered entirely in code with pixel-art aesthetics. It cycles
// through 4 time-of-day scenes (14 seconds each):
//   Scene 0: Day      — bright blue sky, yellow sun, full color
//   Scene 1: Sunset   — orange/pink sky, warm lighting
//   Scene 2: Night    — dark blue sky, moon with craters, twinkling stars
//   Scene 3: Storm    — grey-teal sky, lightning bolts, rain streaks
//
// Scene elements (all drawn with rect/disc primitives):
//   - Sky gradient with sun/moon and clouds
//   - Ocean with animated wave crests
//   - Island with vegetation
//   - Beach with sand texture and surf line
//   - Palm trees with animated sway
//   - Brick platforms and pipes (retro game homage)
//   - Animated characters: hero, crab, turtle, dinosaur, parrot, fish, puff friend
//   - Collectible coins
//   - Rainbow bar strip at the bottom (audio visualizer homage)
//   - Stars and lightning (night/storm scenes)
//
// The time parameter t drives all animation (position, phase, scene selection).
// forcedScene overrides the auto-cycling scene index (for pocket-day, etc.).
// All coordinates are proportional to frame dimensions for resolution independence.
// ---------------------------------------------------------------------------
void MediaEngine::buildPocketTest(DecodedFrame& frame, double t, int forcedScene) {
  const int W = frame.width;
  const int H = frame.height;

  // Local drawing helpers — capture W, H, and frame by reference.
  // These avoid the overhead of calling the class-level writePixel/fillPixelRect
  // methods (which do member lookups) for the tight inner loops of the scene.

  // Single pixel write with bounds check
  auto put = [&](int x, int y, const SDL_Color& color) {
    if (x < 0 || y < 0 || x >= W || y >= H) {
      return;
    }
    size_t idx = (static_cast<size_t>(y) * static_cast<size_t>(W) + static_cast<size_t>(x)) * 4u;
    frame.pixels[idx + 0] = color.r;
    frame.pixels[idx + 1] = color.g;
    frame.pixels[idx + 2] = color.b;
    frame.pixels[idx + 3] = color.a;
  };

  // Filled rectangle with bounds clamping
  auto rect = [&](int x, int y, int w, int h, const SDL_Color& color) {
    if (w <= 0 || h <= 0) {
      return;
    }
    int x0 = std::max(0, x);
    int y0 = std::max(0, y);
    int x1 = std::min(W, x + w);
    int y1 = std::min(H, y + h);
    for (int yy = y0; yy < y1; ++yy) {
      for (int xx = x0; xx < x1; ++xx) {
        put(xx, yy, color);
      }
    }
  };

  // Linear color interpolation (for sky/ocean/sand gradients)
  auto lerpColor = [&](const SDL_Color& a, const SDL_Color& b, double v) -> SDL_Color {
    double tClamped = std::clamp(v, 0.0, 1.0);
    auto mix = [&](Uint8 aa, Uint8 bb) -> Uint8 {
      return static_cast<Uint8>(std::round(static_cast<double>(aa) * (1.0 - tClamped) + static_cast<double>(bb) * tClamped));
    };
    return SDL_Color {mix(a.r, b.r), mix(a.g, b.g), mix(a.b, b.b), 255};
  };

  // Filled circle (for sun, moon, coins, character bodies)
  auto disc = [&](int cx, int cy, int radius, const SDL_Color& color) {
    int r2 = radius * radius;
    for (int dy = -radius; dy <= radius; ++dy) {
      for (int dx = -radius; dx <= radius; ++dx) {
        if (dx * dx + dy * dy <= r2) {
          put(cx + dx, cy + dy, color);
        }
      }
    }
  };

  // Scene layout: proportional vertical zones
  const int oceanTop = H * 52 / 100;   // sky ends / ocean starts at 52%
  const int beachTop = H * 83 / 100;   // ocean ends / beach starts at 83%

  // Scene selection: cycles 0→1→2→3 every 14 seconds, or forced for pocket-day/sunset/night/storm
  int scene = forcedScene;
  if (scene < 0 || scene > 3) {
    scene = static_cast<int>(std::floor(t / 14.0)) % 4;
    if (scene < 0) {
      scene += 4;
    }
  }

  // Scene 0 (Day) color palette — defaults, overridden per-scene below
  SDL_Color skyTop {60, 170, 225, 255};
  SDL_Color skyBottom {190, 245, 255, 255};
  SDL_Color oceanNear {15, 95, 170, 255};
  SDL_Color oceanFar {25, 130, 195, 255};
  SDL_Color sandTop {248, 226, 154, 255};
  SDL_Color sandBottom {226, 186, 108, 255};
  SDL_Color sunCore {255, 241, 150, 255};
  SDL_Color sunGlow {255, 226, 120, 120};
  SDL_Color cloudMain {245, 255, 255, 255};
  SDL_Color cloudShadow {205, 235, 245, 255};
  bool drawMoon = false;

  // Scene 1 (Sunset): warm orange/pink palette
  if (scene == 1) {
    skyTop = SDL_Color {246, 134, 98, 255};
    skyBottom = SDL_Color {255, 205, 142, 255};
    oceanNear = SDL_Color {40, 82, 156, 255};
    oceanFar = SDL_Color {76, 122, 198, 255};
    sandTop = SDL_Color {255, 214, 144, 255};
    sandBottom = SDL_Color {234, 172, 108, 255};
    sunCore = SDL_Color {255, 216, 114, 255};
    sunGlow = SDL_Color {255, 145, 92, 140};
    cloudMain = SDL_Color {255, 235, 224, 255};
    cloudShadow = SDL_Color {236, 193, 183, 255};
  // Scene 2 (Night): deep blue palette, moon with craters, stars
  } else if (scene == 2) {
    skyTop = SDL_Color {24, 38, 102, 255};
    skyBottom = SDL_Color {92, 136, 206, 255};
    oceanNear = SDL_Color {10, 50, 110, 255};
    oceanFar = SDL_Color {25, 76, 150, 255};
    sandTop = SDL_Color {164, 148, 115, 255};
    sandBottom = SDL_Color {132, 114, 90, 255};
    sunCore = SDL_Color {235, 242, 255, 255};
    sunGlow = SDL_Color {170, 198, 255, 120};
    cloudMain = SDL_Color {170, 188, 240, 255};
    cloudShadow = SDL_Color {120, 136, 188, 255};
    drawMoon = true;
  // Scene 3 (Storm): grey-teal palette, extra clouds, rain + lightning
  } else if (scene == 3) {
    skyTop = SDL_Color {34, 78, 108, 255};
    skyBottom = SDL_Color {102, 166, 180, 255};
    oceanNear = SDL_Color {22, 86, 124, 255};
    oceanFar = SDL_Color {38, 122, 156, 255};
    sandTop = SDL_Color {198, 184, 142, 255};
    sandBottom = SDL_Color {164, 142, 108, 255};
    sunCore = SDL_Color {230, 236, 245, 255};
    sunGlow = SDL_Color {184, 206, 238, 124};
    cloudMain = SDL_Color {186, 216, 224, 255};
    cloudShadow = SDL_Color {140, 168, 176, 255};
    drawMoon = true;
  }

  // ── Draw sky gradient (top → ocean boundary) ──
  for (int y = 0; y < oceanTop; ++y) {
    double v = oceanTop > 1 ? static_cast<double>(y) / static_cast<double>(oceanTop - 1) : 0.0;
    rect(0, y, W, 1, lerpColor(skyTop, skyBottom, v));
  }

  // ── Stars (night and storm scenes only) ──
  if (scene >= 2) {
    int starCount = std::max(18, W / 54);
    for (int i = 0; i < starCount; ++i) {
      int sx = (i * 73 + 19) % std::max(1, W);
      int sy = 4 + ((i * 47 + 13) % std::max(8, oceanTop - 10));
      double twinkle = 0.5 + 0.5 * std::sin(t * 2.8 + static_cast<double>(i) * 0.71);
      Uint8 a = static_cast<Uint8>(120 + twinkle * 120.0);
      rect(sx, sy, 1, 1, SDL_Color {236, 242, 255, a});
      if ((i % 3) == 0) {
        rect(sx - 1, sy, 3, 1, SDL_Color {210, 226, 255, static_cast<Uint8>(a / 2)});
      }
    }
  }

  // ── Sun / moon (gently bobs with sine/cosine oscillation) ──
  int sunX = static_cast<int>(W * 0.78 + std::sin(t * 0.14) * (W * 0.04));
  int sunY = static_cast<int>(H * 0.17 + std::cos(t * 0.11) * (H * 0.03));
  int sunR = std::max(12, H / 16);
  disc(sunX, sunY, sunR + 6, sunGlow);
  disc(sunX, sunY, sunR, sunCore);
  if (drawMoon) {
    disc(sunX + sunR / 3, sunY - sunR / 4, std::max(5, sunR / 2), skyTop);
    disc(sunX - sunR / 3, sunY + sunR / 5, std::max(2, sunR / 8), SDL_Color {210, 216, 226, 200});
    disc(sunX, sunY - sunR / 6, std::max(2, sunR / 10), SDL_Color {190, 202, 214, 200});
  }

  // ── Clouds (3 overlapping discs + shadow strip, scrolling horizontally) ──
  auto drawCloud = [&](int x, int y, int scale) {
    rect(x + scale, y + scale * 2, scale * 9, scale * 2, cloudShadow);
    disc(x + scale * 2, y + scale * 2, scale * 2, cloudMain);
    disc(x + scale * 5, y + scale * 2, scale * 3, cloudMain);
    disc(x + scale * 8, y + scale * 2, scale * 2, cloudMain);
    rect(x + scale * 2, y + scale * 2, scale * 6, scale * 2, cloudMain);
  };

  int cloudCount = scene == 3 ? 6 : (scene >= 2 ? 3 : 4);
  for (int i = 0; i < cloudCount; ++i) {
    int cx = ((i * 280) - static_cast<int>(t * (16.0 + i * 3.0))) % (W + 260) - 180;
    int cy = H / 10 + i * (H / 18);
    drawCloud(cx, cy, std::max(2, H / 120));
  }

  // ── Ocean gradient (far → near, with animated wave crests) ──
  for (int y = oceanTop; y < beachTop; ++y) {
    double v = beachTop > oceanTop + 1
      ? static_cast<double>(y - oceanTop) / static_cast<double>(beachTop - oceanTop - 1)
      : 0.0;
    rect(0, y, W, 1, lerpColor(oceanFar, oceanNear, v));
  }

  for (int x = -8; x < W + 8; x += 6) {
    double waveA = std::sin(static_cast<double>(x) * 0.035 + t * 1.8);
    double waveB = std::sin(static_cast<double>(x) * 0.018 + t * 1.1 + 1.8);
    int y = oceanTop + 14 + static_cast<int>((waveA + waveB) * 4.0);
    rect(x, y, 4, 2, SDL_Color {184, 244, 255, 190});
  }

  // ── Island (parabolic silhouette with vegetation highlights) ──
  int islandCenter = W / 2 + static_cast<int>(std::sin(t * 0.09) * (W * 0.03));
  int islandHalfW = std::max(40, W / 5);
  int islandBaseY = beachTop - 4;
  SDL_Color islandDark {36, 92, 64, 255};
  SDL_Color islandLight {62, 135, 88, 255};
  for (int dx = -islandHalfW; dx <= islandHalfW; ++dx) {
    double u = std::abs(static_cast<double>(dx)) / static_cast<double>(islandHalfW);
    int height = std::max(2, static_cast<int>((1.0 - u * u) * (H * 0.11)));
    rect(islandCenter + dx, islandBaseY - height, 1, height, islandDark);
    if (height > 5 && dx % 3 == 0) {
      rect(islandCenter + dx, islandBaseY - height, 1, 2, islandLight);
    }
  }

  // ── Beach (sand gradient with animated surf line) ──
  for (int y = beachTop; y < H; ++y) {
    double v = H > beachTop + 1
      ? static_cast<double>(y - beachTop) / static_cast<double>(H - beachTop - 1)
      : 0.0;
    SDL_Color sand = lerpColor(sandTop, sandBottom, v);
    rect(0, y, W, 1, sand);
  }
  for (int x = 0; x < W; x += 5) {
    int y = beachTop + 2 + static_cast<int>(std::sin(static_cast<double>(x) * 0.09 + t * 0.8) * 2.0);
    rect(x, y, 3, 1, SDL_Color {255, 240, 186, 170});
  }

  // ── Palm trees (curved trunk + frond cluster, swaying in the wind) ──
  auto drawPalm = [&](int baseX, int baseY, int trunkH, double sway, bool backLayer) {
    SDL_Color trunkA = backLayer ? SDL_Color{96, 72, 44, 255} : SDL_Color{116, 84, 52, 255};
    SDL_Color trunkB = backLayer ? SDL_Color{130, 95, 58, 255} : SDL_Color{148, 108, 65, 255};
    SDL_Color leafA = backLayer ? SDL_Color{38, 118, 70, 255} : SDL_Color{46, 146, 82, 255};
    SDL_Color leafB = backLayer ? SDL_Color{64, 154, 90, 255} : SDL_Color{82, 176, 108, 255};

    int x = baseX;
    for (int i = 0; i < trunkH; ++i) {
      double bend = std::sin(static_cast<double>(i) * 0.18 + sway) * 0.7;
      x = baseX + static_cast<int>(bend * (1.0 + static_cast<double>(i) / static_cast<double>(trunkH)));
      rect(x - 1, baseY - i, 3, 1, (i % 3 == 0) ? trunkB : trunkA);
    }

    int crownX = x;
    int crownY = baseY - trunkH;
    for (int frond = 0; frond < 6; ++frond) {
      double angle = (-1.25 + frond * 0.48) + std::sin(t * 0.9 + frond) * 0.08;
      int len = std::max(12, H / 14) + (frond % 2 == 0 ? 2 : -1);
      for (int step = 0; step < len; ++step) {
        double s = static_cast<double>(step) / static_cast<double>(len);
        int fx = crownX + static_cast<int>(std::cos(angle) * step);
        int fy = crownY + static_cast<int>(std::sin(angle) * step + s * s * 3.0);
        rect(fx, fy, 2, 1, (step % 2 == 0) ? leafA : leafB);
      }
    }
  };

  // Place 4 palm trees: 2 background (smaller) on the island, 2 foreground (larger) on the beach
  drawPalm(W / 2 - W / 7, beachTop + 3, std::max(26, H / 7), t * 0.8 + 0.6, true);
  drawPalm(W / 2 + W / 8, beachTop + 3, std::max(24, H / 8), t * 0.85 + 1.8, true);
  drawPalm(W / 4, H - std::max(16, H / 8), std::max(28, H / 6), t * 0.9 + 0.2, false);
  drawPalm(W * 3 / 4, H - std::max(18, H / 8), std::max(30, H / 6), t * 0.95 + 2.1, false);

  // ── Retro game elements: brick platforms and pipes ──
  int blockSize = std::max(5, H / 34);
  // Brick platform: row of textured blocks (glow in sunset scene)
  auto drawBrickPlatform = [&](int x, int y, int blocks, bool glowing) {
    SDL_Color a = glowing ? SDL_Color {232, 188, 92, 255} : SDL_Color {176, 108, 66, 255};
    SDL_Color b = glowing ? SDL_Color {255, 228, 136, 255} : SDL_Color {214, 140, 84, 255};
    SDL_Color stroke = glowing ? SDL_Color {132, 82, 42, 255} : SDL_Color {104, 62, 36, 255};
    for (int i = 0; i < blocks; ++i) {
      int bx = x + i * blockSize;
      rect(bx, y, blockSize - 1, blockSize - 1, ((i + static_cast<int>(t * 2.0)) & 1) ? a : b);
      rect(bx, y + blockSize / 2, blockSize - 1, 1, stroke);
      rect(bx + blockSize / 2, y, 1, blockSize - 1, stroke);
    }
  };

  // Pipe: vertical tube with lip cap (green = enemy, blue = friendly)
  auto drawPipe = [&](int x, int baseY, int height, bool enemyPipe) {
    int pipeW = std::max(16, blockSize * 3);
    SDL_Color body = enemyPipe ? SDL_Color {80, 188, 98, 255} : SDL_Color {70, 168, 208, 255};
    SDL_Color lip = enemyPipe ? SDL_Color {122, 236, 128, 255} : SDL_Color {118, 218, 252, 255};
    SDL_Color dark = enemyPipe ? SDL_Color {38, 110, 56, 255} : SDL_Color {30, 108, 142, 255};
    rect(x, baseY - height, pipeW, height, body);
    rect(x + pipeW / 2 - 1, baseY - height, 2, height, lip);
    rect(x - 3, baseY - height - 4, pipeW + 6, 5, lip);
    rect(x + 1, baseY - height - 2, pipeW - 2, 1, dark);
  };

  int platformY = beachTop - std::max(20, H / 9);
  drawBrickPlatform(W / 8, platformY, 6, scene == 1);
  drawBrickPlatform(W / 2 + W / 16, platformY - blockSize * 2, 5, scene == 1);
  drawPipe(W / 3, beachTop + std::max(8, H / 40), std::max(18, H / 11), true);
  drawPipe(W * 3 / 5, beachTop + std::max(9, H / 38), std::max(15, H / 12), false);

  // ── Animated characters ──
  // Crab: red body with animated claws (up/down), walks across the beach
  auto drawCrab = [&](int x, int y, bool clawsUp) {
    SDL_Color shellA {214, 78, 68, 255};
    SDL_Color shellB {242, 118, 98, 255};
    disc(x, y, std::max(4, H / 55), shellA);
    rect(x - 4, y - 1, 8, 3, shellB);
    rect(x - 6, y + 2, 2, 2, shellA);
    rect(x + 4, y + 2, 2, 2, shellA);
    rect(x - 5, y + 4, 2, 1, SDL_Color {84, 42, 30, 255});
    rect(x + 3, y + 4, 2, 1, SDL_Color {84, 42, 30, 255});
    if (clawsUp) {
      rect(x - 8, y - 5, 2, 4, shellA);
      rect(x + 6, y - 5, 2, 4, shellA);
    } else {
      rect(x - 9, y - 2, 3, 2, shellA);
      rect(x + 6, y - 2, 3, 2, shellA);
    }
    rect(x - 2, y - 5, 1, 2, SDL_Color {255, 255, 255, 255});
    rect(x + 1, y - 5, 1, 2, SDL_Color {255, 255, 255, 255});
    rect(x - 2, y - 4, 1, 1, SDL_Color {0, 0, 0, 255});
    rect(x + 1, y - 4, 1, 1, SDL_Color {0, 0, 0, 255});
  };

  // Fish: simple body + tail + eye, jumps out of the ocean periodically
  auto drawFish = [&](int x, int y, bool facingRight, SDL_Color body) {
    auto toneDown = [](Uint8 v) -> Uint8 {
      return static_cast<Uint8>(std::max(0, static_cast<int>(v) - 30));
    };
    SDL_Color fin {toneDown(body.r), toneDown(body.g), toneDown(body.b), 255};
    rect(x - 4, y - 2, 8, 4, body);
    rect(x - 2, y - 3, 4, 1, body);
    rect(x - 1, y + 2, 2, 1, body);
    if (facingRight) {
      rect(x - 6, y - 1, 2, 2, fin);
      rect(x + 3, y - 1, 2, 2, fin);
      rect(x + 2, y - 1, 1, 1, SDL_Color {255, 255, 255, 255});
    } else {
      rect(x + 4, y - 1, 2, 2, fin);
      rect(x - 5, y - 1, 2, 2, fin);
      rect(x - 3, y - 1, 1, 1, SDL_Color {255, 255, 255, 255});
    }
  };

  // Parrot: green body + orange beak, animated wing flap, flies across sky
  auto drawParrot = [&](int x, int y, bool wingUp) {
    SDL_Color body {70, 214, 120, 255};
    SDL_Color beak {246, 182, 78, 255};
    rect(x - 4, y - 3, 8, 6, body);
    rect(x + 3, y - 1, 3, 2, beak);
    rect(x - 2, y - 1, 1, 1, SDL_Color {0, 0, 0, 255});
    if (wingUp) {
      rect(x - 7, y - 6, 3, 4, SDL_Color {52, 166, 98, 255});
      rect(x + 1, y - 6, 3, 4, SDL_Color {52, 166, 98, 255});
    } else {
      rect(x - 7, y + 0, 3, 4, SDL_Color {52, 166, 98, 255});
      rect(x + 1, y + 0, 3, 4, SDL_Color {52, 166, 98, 255});
    }
    rect(x - 1, y + 3, 1, 2, SDL_Color {170, 102, 54, 255});
    rect(x + 1, y + 3, 1, 2, SDL_Color {170, 102, 54, 255});
  };

  // Turtle: green shell with dark pattern, animated leg movement
  auto drawTurtle = [&](int x, int y, bool stepA) {
    SDL_Color shell {66, 172, 80, 255};
    SDL_Color shellDark {36, 116, 58, 255};
    SDL_Color skin {176, 214, 122, 255};
    rect(x - 7, y - 4, 14, 8, shell);
    rect(x - 5, y - 2, 10, 4, shellDark);
    rect(x + 7, y - 2, 3, 3, skin);
    rect(x + 8, y - 1, 1, 1, SDL_Color {0, 0, 0, 255});
    rect(x - 6, y + 4, 3, 2, skin);
    rect(x + 2, y + 4, 3, 2, skin);
    rect(x - 6 + (stepA ? 0 : 1), y + 6, 3, 1, SDL_Color {88, 72, 46, 255});
    rect(x + 2 + (stepA ? 1 : 0), y + 6, 3, 1, SDL_Color {88, 72, 46, 255});
  };

  // Dinosaur: green body + belly + tail, occasional blink animation
  auto drawDino = [&](int x, int y, bool blink) {
    SDL_Color body {102, 198, 98, 255};
    SDL_Color belly {186, 236, 154, 255};
    rect(x - 8, y - 8, 16, 10, body);
    rect(x - 4, y - 3, 8, 5, belly);
    rect(x + 6, y - 11, 8, 7, body);
    rect(x + 10, y - 9, 1, 1, blink ? SDL_Color {80, 110, 80, 255} : SDL_Color {0, 0, 0, 255});
    rect(x - 9, y + 2, 4, 4, body);
    rect(x + 1, y + 2, 4, 4, body);
    rect(x - 8, y + 6, 3, 1, SDL_Color {88, 72, 46, 255});
    rect(x + 1, y + 6, 3, 1, SDL_Color {88, 72, 46, 255});
    rect(x - 12, y - 5, 4, 2, body);
  };

  // Puff friend: pink bouncing companion that follows the hero
  auto drawPuffFriend = [&](int x, int y) {
    disc(x, y, std::max(5, H / 62), SDL_Color {255, 152, 198, 255});
    rect(x - 3, y + 4, 2, 2, SDL_Color {220, 76, 126, 255});
    rect(x + 1, y + 4, 2, 2, SDL_Color {220, 76, 126, 255});
    rect(x - 2, y - 1, 1, 1, SDL_Color {20, 20, 20, 255});
    rect(x + 1, y - 1, 1, 1, SDL_Color {20, 20, 20, 255});
    rect(x - 1, y + 1, 2, 1, SDL_Color {224, 82, 122, 255});
  };

  // Collectible coin: golden disc with cross highlight, scrolls across sky
  auto drawCoin = [&](int cx, int cy, int radius) {
    disc(cx, cy, radius, SDL_Color {255, 206, 62, 255});
    disc(cx, cy, std::max(1, radius - 2), SDL_Color {255, 236, 132, 255});
    rect(cx - 1, cy - radius + 2, 2, radius * 2 - 3, SDL_Color {244, 180, 46, 255});
    rect(cx - radius + 2, cy - 1, radius * 2 - 3, 2, SDL_Color {255, 248, 188, 255});
  };

  // ── Place animated elements ──

  // 5 coins bouncing above the beach
  for (int i = 0; i < 5; ++i) {
    int cx = ((i * (W / 4) + static_cast<int>(t * 34.0)) % (W + 60)) - 30;
    int cy = beachTop - 18 + static_cast<int>(std::sin(t * 2.4 + i * 1.3) * 6.0);
    drawCoin(cx, cy, std::max(4, H / 48));
  }

  // ── Hero character (walking sprite with hat, shirt, shorts, boots) ──
  int heroX = static_cast<int>(std::fmod(t * 26.0, static_cast<double>(W + 24))) - 12;
  int heroY = beachTop - std::max(16, H / 12);
  int step = (static_cast<int>(t * 8.0) & 1);
  SDL_Color skin {255, 224, 189, 255};
  SDL_Color hat {212, 62, 68, 255};
  SDL_Color shirt {46, 124, 222, 255};
  SDL_Color shorts {34, 78, 138, 255};
  SDL_Color boots {88, 60, 34, 255};
  rect(heroX + 3, heroY + 0, 6, 2, hat);
  rect(heroX + 2, heroY + 2, 8, 2, hat);
  rect(heroX + 3, heroY + 4, 6, 3, skin);
  rect(heroX + 2, heroY + 7, 8, 4, shirt);
  rect(heroX + 3, heroY + 11, 6, 3, shorts);
  rect(heroX + 1, heroY + 8, 2, 4, skin);
  rect(heroX + 9, heroY + 8, 2, 4, skin);
  rect(heroX + 3, heroY + 14, 2, 3, shorts);
  rect(heroX + 7, heroY + 14, 2, 3, shorts);
  rect(heroX + 2 + step, heroY + 17, 3, 2, boots);
  rect(heroX + 6 - step, heroY + 17, 3, 2, boots);

  // Crab: walks right-to-left across the beach
  int crabX = (static_cast<int>(t * 24.0) % (W + 80)) - 40;
  drawCrab(crabX, beachTop + std::max(8, H / 40), (static_cast<int>(t * 4.0) & 1) != 0);

  // Turtle: walks left-to-right (opposite direction to crab)
  int turtleX = W - ((static_cast<int>(t * 18.0) + 20) % (W + 90)) + 24;
  drawTurtle(turtleX, beachTop + std::max(5, H / 52), (static_cast<int>(t * 6.0) & 1) != 0);

  // Dinosaur: walks slowly across the platform area
  int dinoX = ((static_cast<int>(t * 11.0) + W / 3) % (W + 120)) - 60;
  drawDino(dinoX, beachTop - std::max(18, H / 11), (static_cast<int>(t * 2.4) % 5) == 0);

  // Puff friend: bounces alongside the hero with slight offset
  int puffX = heroX + 28 + static_cast<int>(std::sin(t * 1.7) * 10.0);
  int puffY = heroY + 6 + static_cast<int>(std::fabs(std::sin(t * 3.4)) * 4.0);
  drawPuffFriend(puffX, puffY);

  // Parrot: flies across the sky with wing flapping
  int parrotX = W - ((static_cast<int>(t * 34.0) + 60) % (W + 120));
  int parrotY = std::max(12, H / 9) + static_cast<int>(std::sin(t * 2.1) * (H / 28.0));
  drawParrot(parrotX, parrotY, (static_cast<int>(t * 8.0) & 1) == 0);

  // 4 fish: jump out of the ocean periodically (sine-driven arc)
  for (int i = 0; i < 4; ++i) {
    int fishX = ((i * (W / 4) + static_cast<int>(t * 28.0)) % (W + 80)) - 40;
    double jump = std::sin(t * 2.5 + static_cast<double>(i) * 1.2);
    if (jump > -0.2) {
      int fishY = oceanTop + 20 - static_cast<int>(std::max(0.0, jump) * 16.0);
      SDL_Color fishColor = (i % 2 == 0) ? SDL_Color {255, 178, 88, 255} : SDL_Color {96, 230, 220, 255};
      drawFish(fishX, fishY, (i % 2) == 0, fishColor);
    }
  }

  // ── Storm effects (scene 3 only): rain streaks + occasional lightning bolt ──
  if (scene == 3) {
    for (int i = 0; i < W; i += 14) {
      int rx = (i + static_cast<int>(t * 220.0)) % std::max(1, W);
      int ry = oceanTop / 2 + (i % 24);
      rect(rx, ry, 1, std::max(8, H / 28), SDL_Color {178, 222, 244, 140});
    }
    if (std::sin(t * 3.2) > 0.93) {
      int boltX = W / 3 + static_cast<int>(std::sin(t * 4.4) * (W / 10.0));
      rect(boltX, 0, 3, oceanTop + 24, SDL_Color {242, 248, 255, 170});
      rect(boltX + 3, oceanTop / 3, 2, oceanTop / 3, SDL_Color {242, 248, 255, 140});
    }
  }

  // ── Bottom rainbow strip (audio visualizer homage with pulsing bars) ──
  int stripH = std::max(16, H / 14);
  int stripY = H - stripH;
  rect(0, stripY, W, stripH, SDL_Color {12, 30, 56, 230});  // dark background

  // 8 rainbow-colored bars with a sine-wave pulse animation
  const std::array<SDL_Color, 8> bars {{
    SDL_Color{232, 78, 72, 255},
    SDL_Color{246, 160, 70, 255},
    SDL_Color{252, 226, 96, 255},
    SDL_Color{104, 202, 108, 255},
    SDL_Color{78, 198, 212, 255},
    SDL_Color{70, 144, 244, 255},
    SDL_Color{152, 116, 232, 255},
    SDL_Color{244, 244, 244, 255},
  }};
  int barW = std::max(10, (W - 24) / static_cast<int>(bars.size()));
  for (int i = 0; i < static_cast<int>(bars.size()); ++i) {
    rect(8 + i * barW, stripY + 4, barW - 2, stripH - 8, bars[i]);
    int pulseY = stripY + stripH / 2 + static_cast<int>(std::sin(t * 3.0 + i * 0.7) * (stripH / 4));
    rect(8 + i * barW + 2, pulseY, barW - 6, 1, SDL_Color {255, 255, 255, 255});
  }

}

// ---------------------------------------------------------------------------
// buildPocketTestCard — The Pocket Test, PM5544 edition v2 (v0.78.8).
//
// Performance architecture (the v0.78.7 card pegged a core):
//   - The STATIC layer (grid, bars, grayscale, ramp, PLUGE/detail patches,
//     border, corner marks, center crosshair) is rendered once per raster
//     size into a process-wide cache and memcpy'd each rebuild.
//   - The island scene renders at a fixed internal 640x360 raster (it's
//     chunky pixel art — nearest sampling into the porthole is on-brand),
//     so scene cost is constant regardless of output raster.
//   - Only the dynamics draw per rebuild: diagonal sweep, the bouncing
//     porthole ball, the shimmer patch, and the ID box.
//   - Rebuild cadence is locked to the selected display's refresh rate
//     (rebuildPatternFrame), so motion is as smooth as the output itself.
//
// The ball: the scene behaves as the full background BEHIND the card, and
// the ball is a slow DVD-style bouncing porthole revealing whatever it
// floats over — sky up top, beach and characters at the bottom. It doubles
// as a burn-in rover and a smooth-motion object; the A/V sync beacon rides
// at its 12 o'clock.
// ---------------------------------------------------------------------------
void MediaEngine::buildPocketTestCard(DecodedFrame& frame, double t) {
  constexpr double kSceneSeconds = 14.0;
  constexpr double kBlendSeconds = 1.4;
  constexpr int kSceneW = 640;
  constexpr int kSceneH = 360;
  double cycle = std::fmod(std::max(0.0, t), kSceneSeconds * 4.0);
  int scene = static_cast<int>(cycle / kSceneSeconds) % 4;
  double inScene = cycle - scene * kSceneSeconds;

  // Static layer, cached PER RASTER SIZE and shared process-wide.
  //
  // This was a single cache entry, which meant it only worked while exactly one
  // raster asked for it. Deckboy runs at least two pattern engines — the
  // programme output and the cue-preview runtime — and when their rasters
  // differ the single entry was invalidated on EVERY call: a full-raster
  // reallocation (33 MB at 4K) plus a complete redraw of the static card, twice
  // per displayed frame. That churned tens of gigabytes of committed memory per
  // minute, exhausted the system commit limit, and dragged the whole machine
  // into paging — reported as "pocket-test is laggy" and "my computer is slow".
  // No other pattern has this cache, which is why only this one misbehaved.
  //
  // A tiny keyed cache fixes it: each distinct raster keeps its own card, so
  // both engines hit rather than evict. Bounded, because the set of live
  // rasters is small (outputs + preview) and must never grow without limit.
  {
    struct CachedCard {
      int width = 0;
      int height = 0;
      std::vector<std::uint8_t> pixels;
    };
    constexpr std::size_t kMaxCachedCards = 4;
    static std::mutex cacheMutex;
    static std::vector<CachedCard> cardCaches;

    std::lock_guard<std::mutex> lock(cacheMutex);
    CachedCard* hit = nullptr;
    for (auto& entry : cardCaches) {
      if (entry.width == frame.width && entry.height == frame.height) {
        hit = &entry;
        break;
      }
    }
    if (hit == nullptr) {
      if (cardCaches.size() >= kMaxCachedCards) {
        // Evict oldest; rasters change rarely, so simple FIFO is enough.
        cardCaches.erase(cardCaches.begin());
      }
      cardCaches.push_back(CachedCard {});
      hit = &cardCaches.back();
      hit->width = frame.width;
      hit->height = frame.height;
      // Build the static layer once, into a scratch frame that borrows the
      // cache's buffer, then keep it.
      DecodedFrame scratch;
      scratch.width = frame.width;
      scratch.height = frame.height;
      scratch.pixels.assign(frame.pixels.size(), 255);
      drawPocketTestCardStatic(scratch);
      hit->pixels = std::move(scratch.pixels);
    }
    // Same size on both sides, so this reuses the destination's capacity.
    frame.pixels = hit->pixels;
  }

  // The living scene at its fixed internal raster (with the crossfade).
  DecodedFrame sceneFrame;
  sceneFrame.width = kSceneW;
  sceneFrame.height = kSceneH;
  sceneFrame.pixels.assign(static_cast<size_t>(kSceneW) * kSceneH * 4u, 255);
  buildPocketTest(sceneFrame, t, scene);
  if (inScene > kSceneSeconds - kBlendSeconds) {
    double alpha = (inScene - (kSceneSeconds - kBlendSeconds)) / kBlendSeconds;
    DecodedFrame next;
    next.width = kSceneW;
    next.height = kSceneH;
    next.pixels.assign(sceneFrame.pixels.size(), 255);
    buildPocketTest(next, t, (scene + 1) % 4);
    const int mix = static_cast<int>(std::lround(alpha * 256.0));
    for (std::size_t i = 0; i + 3 < sceneFrame.pixels.size(); i += 4) {
      sceneFrame.pixels[i + 0] = static_cast<Uint8>((sceneFrame.pixels[i + 0] * (256 - mix) + next.pixels[i + 0] * mix) >> 8);
      sceneFrame.pixels[i + 1] = static_cast<Uint8>((sceneFrame.pixels[i + 1] * (256 - mix) + next.pixels[i + 1] * mix) >> 8);
      sceneFrame.pixels[i + 2] = static_cast<Uint8>((sceneFrame.pixels[i + 2] * (256 - mix) + next.pixels[i + 2] * mix) >> 8);
    }
    if (alpha > 0.5) {
      scene = (scene + 1) % 4;
    }
  }

  drawPocketTestCard(frame, sceneFrame, t, scene);
}

// ---------------------------------------------------------------------------
// drawPocketTestCardStatic — The cacheable layer. Every element is a real
// output check: 1px checker border + corner marks (pixel mapping, crop),
// grid field (geometry), 75% bars (color), grayscale staircase (levels),
// ramp (banding), PLUGE 0/2/4% + 100/98/96% (crush/clip), 1px checker +
// stripe patches (fine detail), center crosshair (alignment).
// ---------------------------------------------------------------------------
void MediaEngine::drawPocketTestCardStatic(DecodedFrame& frame) {
  const int W = frame.width;
  const int H = frame.height;
  const int u = std::max(1, H / 240);

  auto put = [&](int x, int y, const SDL_Color& color) {
    if (x < 0 || y < 0 || x >= W || y >= H) {
      return;
    }
    size_t idx = (static_cast<size_t>(y) * static_cast<size_t>(W) + static_cast<size_t>(x)) * 4u;
    frame.pixels[idx + 0] = color.r;
    frame.pixels[idx + 1] = color.g;
    frame.pixels[idx + 2] = color.b;
    frame.pixels[idx + 3] = color.a;
  };
  auto rect = [&](int x, int y, int w, int h, const SDL_Color& color) {
    int x0 = std::max(0, x);
    int y0 = std::max(0, y);
    int x1 = std::min(W, x + w);
    int y1 = std::min(H, y + h);
    for (int yy = y0; yy < y1; ++yy) {
      for (int xx = x0; xx < x1; ++xx) {
        put(xx, yy, color);
      }
    }
  };
  const SDL_Color white {255, 255, 255, 255};
  const SDL_Color black {0, 0, 0, 255};

  // Grid field, anchored to frame center.
  {
    int cell = std::max(16, (H * 8 / 100) & ~1);
    rect(0, 0, W, H, SDL_Color {104, 104, 104, 255});
    for (int x = W / 2 % cell; x < W; x += cell) {
      rect(x, 0, 1, H, white);
    }
    for (int y = H / 2 % cell; y < H; y += cell) {
      rect(0, y, W, 1, white);
    }
  }

  const int inset = 8;
  const int barsY = H * 4 / 100;
  const int barsH = H * 10 / 100;
  const int stepsY = barsY + barsH + 2;
  const int stepsH = H * 7 / 100;
  const int rampY = H * 745 / 1000;
  const int rampH = H * 6 / 100;
  const int patchY = rampY + rampH + 2;
  const int patchH = H * 7 / 100;
  const int innerW = W - inset * 2;

  auto inkFrame = [&](int x, int y, int w, int h) {
    rect(x - 1, y - 1, w + 2, 1, black);
    rect(x - 1, y + h, w + 2, 1, black);
    rect(x - 1, y, 1, h, black);
    rect(x + w, y, 1, h, black);
  };

  // Color bars: 100% white, 75% set, black.
  {
    const std::array<SDL_Color, 8> bars {{
      {255, 255, 255, 255}, {191, 191, 0, 255}, {0, 191, 191, 255}, {0, 191, 0, 255},
      {191, 0, 191, 255}, {191, 0, 0, 255}, {0, 0, 191, 255}, {0, 0, 0, 255},
    }};
    int bw = innerW / static_cast<int>(bars.size());
    for (int i = 0; i < static_cast<int>(bars.size()); ++i) {
      int x0 = inset + i * bw;
      int x1 = (i + 1 == static_cast<int>(bars.size())) ? inset + innerW : x0 + bw;
      rect(x0, barsY, x1 - x0, barsH, bars[i]);
    }
    inkFrame(inset, barsY, innerW, barsH);
  }

  // Grayscale staircase 0..100%.
  {
    int sw = innerW / 11;
    for (int i = 0; i < 11; ++i) {
      Uint8 v = static_cast<Uint8>(std::lround(i * 255.0 / 10.0));
      int x0 = inset + i * sw;
      int x1 = (i == 10) ? inset + innerW : x0 + sw;
      rect(x0, stepsY, x1 - x0, stepsH, SDL_Color {v, v, v, 255});
    }
    inkFrame(inset, stepsY, innerW, stepsH);
  }

  // Continuous ramp (banding).
  {
    for (int x = 0; x < innerW; ++x) {
      Uint8 v = static_cast<Uint8>(std::lround(x * 255.0 / std::max(1, innerW - 1)));
      rect(inset + x, rampY, 1, rampH, SDL_Color {v, v, v, 255});
    }
    inkFrame(inset, rampY, innerW, rampH);
  }

  // Patch row: PLUGE black | PLUGE white | 1px checker | 1px stripes
  // (slot 5 belongs to the dynamic shimmer).
  {
    int pw = innerW / 5;
    auto patchX = [&](int i) { return inset + i * pw; };
    rect(patchX(0), patchY, pw - 1, patchH, black);
    int ph = std::max(2, patchH / 2);
    int py = patchY + (patchH - ph) / 2;
    int pq = std::max(3, (pw - 16) / 3);
    rect(patchX(0) + 4, py, pq, ph, SDL_Color {5, 5, 5, 255});
    rect(patchX(0) + 8 + pq, py, pq, ph, SDL_Color {10, 10, 10, 255});
    rect(patchX(1), patchY, pw - 1, patchH, white);
    rect(patchX(1) + 4, py, pq, ph, SDL_Color {250, 250, 250, 255});
    rect(patchX(1) + 8 + pq, py, pq, ph, SDL_Color {245, 245, 245, 255});
    for (int y = 0; y < patchH; ++y) {
      for (int x = 0; x < pw - 1; ++x) {
        Uint8 v = (((x + y) & 1) != 0) ? 255 : 0;
        put(patchX(2) + x, patchY + y, SDL_Color {v, v, v, 255});
      }
      Uint8 s = ((y & 1) != 0) ? 255 : 0;
      rect(patchX(3), patchY + y, pw - 1, 1, SDL_Color {s, s, s, 255});
    }
    for (int i = 0; i < 4; ++i) {
      inkFrame(patchX(i), patchY, pw - 1, patchH);
    }
  }

  // Center crosshair (alignment) — frame center; the ball roams free.
  {
    int cx = W / 2;
    int cy = H / 2;
    rect(cx - 8 * u, cy - 1, 16 * u + 1, 3, black);
    rect(cx - 1, cy - 8 * u, 3, 16 * u + 1, black);
    rect(cx - 8 * u, cy, 16 * u + 1, 1, white);
    rect(cx, cy - 8 * u, 1, 16 * u + 1, white);
  }

  // Pixel-mapping border + corner marks.
  for (int x = 0; x < W; ++x) {
    Uint8 v = (x & 1) ? 255 : 0;
    put(x, 0, SDL_Color {v, v, v, 255});
    put(x, H - 1, SDL_Color {v, v, v, 255});
  }
  for (int y = 0; y < H; ++y) {
    Uint8 v = (y & 1) ? 255 : 0;
    put(0, y, SDL_Color {v, v, v, 255});
    put(W - 1, y, SDL_Color {v, v, v, 255});
  }
  rect(1, 1, W - 2, 1, black);
  rect(1, H - 2, W - 2, 1, black);
  rect(1, 1, 1, H - 2, black);
  rect(W - 2, 1, 1, H - 2, black);
  {
    int arm = 8 * u;
    int th = u;
    auto corner = [&](int x, int y, int dx, int dy) {
      rect(std::min(x, x + dx * arm), y - (dy < 0 ? th - 1 : 0), arm + 1, th, white);
      rect(x - (dx < 0 ? th - 1 : 0), std::min(y, y + dy * arm), th, arm + 1, white);
    };
    corner(3, 3, 1, 1);
    corner(W - 4, 3, -1, 1);
    corner(3, H - 4, 1, -1);
    corner(W - 4, H - 4, -1, -1);
  }
}

// ---------------------------------------------------------------------------
// drawPocketTestCard — The dynamic layer, drawn over the cached static card
// each rebuild: diagonal sweep (judder), the bouncing porthole ball with the
// scene behind it + sync beacon, the cadence shimmer patch, and the ID box.
// ---------------------------------------------------------------------------
void MediaEngine::drawPocketTestCard(DecodedFrame& frame, const DecodedFrame& sceneFrame,
                                     double t, int scene) {
  const int W = frame.width;
  const int H = frame.height;
  const int u = std::max(1, H / 240);

  auto put = [&](int x, int y, const SDL_Color& color) {
    if (x < 0 || y < 0 || x >= W || y >= H) {
      return;
    }
    size_t idx = (static_cast<size_t>(y) * static_cast<size_t>(W) + static_cast<size_t>(x)) * 4u;
    frame.pixels[idx + 0] = color.r;
    frame.pixels[idx + 1] = color.g;
    frame.pixels[idx + 2] = color.b;
    frame.pixels[idx + 3] = color.a;
  };
  auto rect = [&](int x, int y, int w, int h, const SDL_Color& color) {
    int x0 = std::max(0, x);
    int y0 = std::max(0, y);
    int x1 = std::min(W, x + w);
    int y1 = std::min(H, y + h);
    for (int yy = y0; yy < y1; ++yy) {
      for (int xx = x0; xx < x1; ++xx) {
        put(xx, yy, color);
      }
    }
  };
  const SDL_Color white {255, 255, 255, 255};
  const SDL_Color black {0, 0, 0, 255};
  const SDL_Color gbCream {252, 252, 252, 255};
  const SDL_Color gbInk {64, 64, 72, 255};
  const SDL_Color gbTextShadow {200, 204, 208, 255};
  const SDL_Color gbRed {216, 72, 64, 255};

  const int inset = 8;
  const int barsY = H * 4 / 100;
  const int barsH = H * 10 / 100;
  const int stepsY = barsY + barsH + 2;
  const int stepsH = H * 7 / 100;
  const int rampY = H * 745 / 1000;
  const int rampH = H * 6 / 100;
  const int patchY = rampY + rampH + 2;
  const int patchH = H * 7 / 100;
  const int innerW = W - inset * 2;

  // ── Diagonal sweep (12 s per pass) across the grid field ──
  {
    int bandY0 = stepsY + stepsH + 2;
    int bandY1 = rampY - 2;
    int span = W + (bandY1 - bandY0);
    double progress = std::fmod(std::max(0.0, t) / 12.0, 1.0);
    int c = static_cast<int>(std::floor(progress * span));
    for (int y = bandY0; y < bandY1; ++y) {
      int x = (c - (y - bandY0)) % span;
      if (x < 0) x += span;
      rect(x - 1, y, 2 * u, 1, white);
      rect(x - 1 + 2 * u, y, u, 1, black);
    }
  }

  // ── Cadence shimmer patch (~30 Hz phase-inverting 1px checker) ──
  {
    int pw = innerW / 5;
    int x0 = inset + 4 * pw;
    int flickPhase = static_cast<int>(static_cast<long long>(std::floor(t * 30.0)) & 1);
    int w = innerW - 4 * pw;
    for (int y = 0; y < patchH; ++y) {
      for (int x = 0; x < w; ++x) {
        Uint8 v = (((x + y) & 1) == flickPhase) ? 255 : 0;
        put(x0 + x, patchY + y, SDL_Color {v, v, v, 255});
      }
    }
    rect(x0 - 1, patchY - 1, w + 2, 1, black);
    rect(x0 - 1, patchY + patchH, w + 2, 1, black);
    rect(x0 - 1, patchY, 1, patchH, black);
    rect(x0 + w, patchY, 1, patchH, black);
  }

  // ── The ball: a slow DVD-style bouncing porthole. The scene is the full
  // background BEHIND the card; the ball reveals whatever it floats over.
  // Constant-velocity edges-bounce = smooth-motion object + burn-in rover.
  {
    int r = H * 22 / 100;
    int ringW = 3 * u;
    auto bounce = [](double tt, double speed, double lo, double hi) {
      double range = hi - lo;
      if (range <= 1.0) {
        return lo;
      }
      double x = std::fmod(tt * speed / range, 2.0);
      if (x < 0) x += 2.0;
      return lo + (x < 1.0 ? x : 2.0 - x) * range;
    };
    int margin = ringW + 4;
    int cx = static_cast<int>(std::lround(bounce(t, H * 0.055, r + margin, W - r - margin)));
    int cy = static_cast<int>(std::lround(bounce(t, H * 0.043, r + margin, H - r - margin)));

    for (int dy = -(r + ringW + 1); dy <= r + ringW + 1; ++dy) {
      int y = cy + dy;
      if (y < 0 || y >= H) continue;
      auto halfAt = [&](int radius) {
        return (std::abs(dy) > radius)
          ? -1
          : static_cast<int>(std::floor(std::sqrt(static_cast<double>(radius) * radius - static_cast<double>(dy) * dy)));
      };
      int hOuterEdge = halfAt(r + ringW + 1);
      int hOuter = halfAt(r + ringW);
      int hInner = halfAt(r);
      int hInnerEdge = halfAt(r - 1);
      if (hOuterEdge >= 0) {
        rect(cx - hOuterEdge, y, hOuterEdge * 2 + 1, 1, black);
      }
      if (hOuter >= 0) {
        rect(cx - hOuter, y, hOuter * 2 + 1, 1, white);
      }
      if (hInnerEdge >= 0) {
        rect(cx - hInnerEdge, y, hInnerEdge * 2 + 1, 1, black);
      }
      if (hInner >= 0) {
        // Reveal the scene "behind" the card: nearest-sample the internal
        // scene raster at this frame position.
        int srcY = std::clamp(y * sceneFrame.height / H, 0, sceneFrame.height - 1);
        const std::uint8_t* srcRow =
          sceneFrame.pixels.data() + static_cast<size_t>(srcY) * sceneFrame.width * 4u;
        std::uint8_t* dstRow =
          frame.pixels.data() + (static_cast<size_t>(y) * W + (cx - hInner)) * 4u;
        for (int x = cx - hInner; x <= cx + hInner; ++x, dstRow += 4) {
          int srcX = std::clamp(x * sceneFrame.width / W, 0, sceneFrame.width - 1);
          const std::uint8_t* s = srcRow + static_cast<size_t>(srcX) * 4u;
          dstRow[0] = s[0];
          dstRow[1] = s[1];
          dstRow[2] = s[2];
          dstRow[3] = 255;
        }
      }
    }

    // Sync beacon rides at the ball's 12 o'clock: lit for exactly the 80 ms
    // window in which the 1 kHz pop plays.
    bool pop = std::fmod(std::max(0.0, t), 1.0) < 0.08;
    int by = cy - r - ringW / 2;
    for (int dy = -(4 * u); dy <= 4 * u; ++dy) {
      int half = static_cast<int>(std::floor(std::sqrt(std::max(0.0, static_cast<double>(4 * u) * (4 * u) - static_cast<double>(dy) * dy))));
      rect(cx - half, by + dy, half * 2 + 1, 1, black);
    }
    for (int dy = -(3 * u); dy <= 3 * u; ++dy) {
      int half = static_cast<int>(std::floor(std::sqrt(std::max(0.0, static_cast<double>(3 * u) * (3 * u) - static_cast<double>(dy) * dy))));
      rect(cx - half, by + dy, half * 2 + 1, 1, pop ? white : SDL_Color {70, 70, 70, 255});
    }
  }

  // ── ID box (Emerald chrome): version, raster, clock, scene ──
  {
    auto glyphRows = [](char c) -> const std::uint8_t* {
      static const std::uint8_t digits[10][5] = {
        {7,5,5,5,7}, {2,6,2,2,7}, {7,1,7,4,7}, {7,1,3,1,7}, {5,5,7,1,1},
        {7,4,7,1,7}, {7,4,7,5,7}, {7,1,1,2,2}, {7,5,7,5,7}, {7,5,7,1,7},
      };
      static const std::uint8_t letters[26][5] = {
        {2,5,7,5,5}, {6,5,6,5,6}, {3,4,4,4,3}, {6,5,5,5,6}, {7,4,6,4,7},
        {7,4,6,4,4}, {3,4,5,5,3}, {5,5,7,5,5}, {7,2,2,2,7}, {1,1,1,5,2},
        {5,6,4,6,5}, {4,4,4,4,7}, {5,7,7,5,5}, {6,5,5,5,5}, {2,5,5,5,2},
        {6,5,6,4,4}, {2,5,5,6,3}, {6,5,6,6,5}, {3,4,2,1,6}, {7,2,2,2,2},
        {5,5,5,5,7}, {5,5,5,5,2}, {5,5,7,7,5}, {5,5,2,5,5}, {5,5,2,2,2},
        {7,1,2,4,7},
      };
      static const std::uint8_t colon[5] = {0,2,0,2,0};
      static const std::uint8_t dot[5]   = {0,0,0,0,2};
      static const std::uint8_t dash[5]  = {0,0,7,0,0};
      static const std::uint8_t blank[5] = {0,0,0,0,0};
      if (c >= '0' && c <= '9') return digits[c - '0'];
      if (c >= 'A' && c <= 'Z') return letters[c - 'A'];
      if (c >= 'a' && c <= 'z') return letters[c - 'a'];
      if (c == ':') return colon;
      if (c == '.') return dot;
      if (c == '-') return dash;
      return blank;
    };
    auto drawText = [&](int x, int y, int scale, const std::string& s, const SDL_Color& color) {
      int cx = x;
      for (char c : s) {
        const std::uint8_t* rows = glyphRows(c);
        for (int ry = 0; ry < 5; ++ry) {
          for (int rx = 0; rx < 3; ++rx) {
            if (rows[ry] & (4 >> rx)) {
              rect(cx + rx * scale + scale, y + ry * scale + scale, scale, scale, gbTextShadow);
              rect(cx + rx * scale, y + ry * scale, scale, scale, color);
            }
          }
        }
        cx += 4 * scale;
      }
    };
    auto gbBox = [&](int x, int y, int w, int h) {
      const int b = u;
      const SDL_Color bandLight {168, 224, 216, 255};
      const SDL_Color bandDeep {88, 168, 160, 255};
      rect(x + b, y + b, w - 2 * b, h - 2 * b, gbCream);
      rect(x + 2 * b, y, w - 4 * b, b, gbInk);
      rect(x + 2 * b, y + h - b, w - 4 * b, b, gbInk);
      rect(x, y + 2 * b, b, h - 4 * b, gbInk);
      rect(x + w - b, y + 2 * b, b, h - 4 * b, gbInk);
      rect(x + b, y + b, b, b, gbInk);
      rect(x + w - 2 * b, y + b, b, b, gbInk);
      rect(x + b, y + h - 2 * b, b, b, gbInk);
      rect(x + w - 2 * b, y + h - 2 * b, b, b, gbInk);
      rect(x + 2 * b, y + b, w - 4 * b, b, bandLight);
      rect(x + b, y + 2 * b, b, h - 4 * b, bandLight);
      rect(x + 2 * b, y + h - 2 * b, w - 4 * b, b, bandDeep);
      rect(x + w - 2 * b, y + 2 * b, b, h - 4 * b, bandDeep);
    };

    static const char* kSceneNames[4] = {"DAY", "SUNSET", "NIGHT", "STORM"};
    int scale = u;
    int pd = 2 * u + 3;
    int totalSeconds = static_cast<int>(t);
    int tenths = static_cast<int>(t * 10.0) % 10;
    char clock[24];
    std::snprintf(clock, sizeof(clock), "%02d:%02d.%d", (totalSeconds / 60) % 100, totalSeconds % 60, tenths);
    std::string line = std::string("DECKBOY ") + deckboy::core::version::kVersionTag +
                       "  " + std::to_string(W) + "X" + std::to_string(H) +
                       "  " + clock + "  " + kSceneNames[std::clamp(scene, 0, 3)];
    int boxW = static_cast<int>(line.size()) * 4 * scale - scale + pd * 2 + 6 * scale;
    int boxH = 5 * scale + pd * 2 + 2;
    int boxX = (W - boxW) / 2;
    int boxY = H * 89 / 100;
    gbBox(boxX, boxY, boxW, boxH);
    drawText(boxX + pd, boxY + pd, scale, line, gbInk);
    if ((static_cast<long long>(std::floor(t * 2.0)) & 1) == 0) {
      int ax = boxX + boxW - pd - 5 * scale;
      int ay = boxY + boxH - pd - 3 * scale + 2;
      for (int row = 0; row < 3; ++row) {
        rect(ax + row * scale, ay + row * scale, (5 - 2 * row) * scale, scale, gbRed);
      }
    }
  }
}

// ---------------------------------------------------------------------------
// buildTestBars — testsrc2-homage motion diagnostics ("Test Bars").
//
// The owner took a shine to ffmpeg's testsrc2 during decoder testing, so this is
// the Deckboy edition: six saturated bars for color checks, a bouncing
// rainbow diagonal for motion/tearing, a dissolving checker patch for
// deinterlace/scaler artefacts, a sliding grey reference block for judder,
// and a running clock + frame counter for latency / dropped-frame checks.
// Always animated (patternTypeIsAnimated) — motion is the whole point.
// ---------------------------------------------------------------------------
void MediaEngine::buildTestBars(DecodedFrame& frame, double t) {
  const int W = frame.width;
  const int H = frame.height;
  if (W <= 0 || H <= 0) {
    return;
  }
  t = std::max(0.0, t);
  auto rect = [&](int x, int y, int w, int h, SDL_Color c) {
    fillPixelRect(frame, x, y, w, h, c);
  };

  // ── 1. Saturated vertical bars (full frame background) ──
  static const SDL_Color kBars[6] = {
    {255, 0, 0, 255}, {0, 255, 0, 255}, {255, 255, 0, 255},
    {0, 0, 255, 255}, {255, 0, 255, 255}, {0, 255, 255, 255},
  };
  for (int i = 0; i < 6; ++i) {
    int x0 = W * i / 6;
    int x1 = W * (i + 1) / 6;
    rect(x0, 0, x1 - x0, H, kBars[i]);
  }

  // ── 2. Dissolving checker patch (scaler/deinterlace artefact magnet) ──
  {
    int px0 = W * 62 / 100, py0 = H * 60 / 100;
    int px1 = W * 92 / 100, py1 = H * 86 / 100;
    int cell = std::max(4, W / 120);
    int tick = static_cast<int>(t * 2.0);           // reseed twice a second
    int drift = static_cast<int>(t * cell) % (2 * cell);
    for (int y = py0; y < py1; y += cell) {
      for (int x = px0; x < px1; x += cell) {
        int cxI = (x - px0 + drift) / cell;
        int cyI = (y - py0 + drift) / cell;
        std::uint32_t h32 = static_cast<std::uint32_t>(cxI) * 73856093u
                          ^ static_cast<std::uint32_t>(cyI) * 19349663u
                          ^ static_cast<std::uint32_t>(tick) * 83492791u;
        bool checker = ((cxI + cyI) & 1) != 0;
        bool dissolve = (h32 & 7u) == 0u;            // ~12% of cells flip per tick
        bool lit = checker != dissolve;
        SDL_Color c = lit ? SDL_Color {230, 230, 230, 255} : SDL_Color {26, 26, 26, 255};
        int cw = std::min(cell, px1 - x);
        int ch = std::min(cell, py1 - y);
        rect(x, y, cw, ch, c);
      }
    }
  }

  // ── 3. Sliding grey reference block (judder check) ──
  {
    int side = std::max(12, H / 5);
    double slide = 0.5 + 0.5 * std::sin(t * kTau / 9.0);
    int gx = static_cast<int>((W * 0.08) + slide * (W * 0.35));
    int gy = H * 58 / 100;
    rect(gx, gy, side, side, {128, 128, 128, 255});
    rect(gx + side / 4, gy + side / 4, side / 2, side / 2, {96, 96, 96, 255});
  }

  // ── 4. Bouncing rainbow diagonal (motion / tearing / latency line) ──
  {
    double amp = H * 0.42;
    double midY = H * 0.5;
    int thickness = std::max(2, H / 240);
    double y0 = midY + amp * std::sin(t * kTau / 7.3);
    double y1 = midY + amp * std::sin(t * kTau / 5.1 + 1.7);
    auto hsvToRgb = [](double h) {
      double r = std::clamp(std::abs(std::fmod(h * 6.0 + 0.0, 6.0) - 3.0) - 1.0, 0.0, 1.0);
      double g = std::clamp(std::abs(std::fmod(h * 6.0 + 4.0, 6.0) - 3.0) - 1.0, 0.0, 1.0);
      double b = std::clamp(std::abs(std::fmod(h * 6.0 + 2.0, 6.0) - 3.0) - 1.0, 0.0, 1.0);
      return SDL_Color {static_cast<Uint8>(r * 255), static_cast<Uint8>(g * 255),
                        static_cast<Uint8>(b * 255), 255};
    };
    for (int x = 0; x < W; ++x) {
      double frac = static_cast<double>(x) / std::max(1, W - 1);
      int y = static_cast<int>(y0 + (y1 - y0) * frac);
      SDL_Color c = hsvToRgb(std::fmod(frac + t * 0.08, 1.0));
      rect(x, y - thickness / 2, 1, thickness, c);
    }
  }

  // ── 5. Clock + frame counter box (latency / drop diagnostics) ──
  {
    auto glyphRows = [](char c) -> const std::uint8_t* {
      static const std::uint8_t digits[10][5] = {
        {7,5,5,5,7}, {2,6,2,2,7}, {7,1,7,4,7}, {7,1,3,1,7}, {5,5,7,1,1},
        {7,4,7,1,7}, {7,4,7,5,7}, {7,1,1,2,2}, {7,5,7,5,7}, {7,5,7,1,7},
      };
      static const std::uint8_t colon[5] = {0,2,0,2,0};
      static const std::uint8_t dot[5]   = {0,0,0,0,2};
      static const std::uint8_t letterF[5] = {7,4,6,4,4};
      static const std::uint8_t letterT[5] = {7,2,2,2,2};
      static const std::uint8_t blank[5] = {0,0,0,0,0};
      if (c >= '0' && c <= '9') return digits[c - '0'];
      if (c == ':') return colon;
      if (c == '.') return dot;
      if (c == 'F') return letterF;
      if (c == 'T') return letterT;
      return blank;
    };
    int scale = std::max(1, H / 240);
    auto drawText = [&](int x, int y, const std::string& s, SDL_Color color) {
      int cx = x;
      for (char c : s) {
        const std::uint8_t* rows = glyphRows(c);
        for (int ry = 0; ry < 5; ++ry) {
          for (int rx = 0; rx < 3; ++rx) {
            if (rows[ry] & (4 >> rx)) {
              rect(cx + rx * scale, y + ry * scale, scale, scale, color);
            }
          }
        }
        cx += 4 * scale;
      }
    };
    int totalSeconds = static_cast<int>(t);
    int millis = static_cast<int>(t * 1000.0) % 1000;
    long long frameNo = static_cast<long long>(t * 30.0);   // nominal 30 fps counter
    char clockLine[32];
    std::snprintf(clockLine, sizeof(clockLine), "T %02d:%02d:%02d.%03d",
                  (totalSeconds / 3600) % 100, (totalSeconds / 60) % 60,
                  totalSeconds % 60, millis);
    char frameLine[24];
    std::snprintf(frameLine, sizeof(frameLine), "F %06lld", frameNo);
    int pad = 3 * scale;
    int lineW = 14 * 4 * scale;
    int boxW = lineW + pad * 2;
    int boxH = (5 + 2 + 5) * scale + pad * 2;
    rect(8, 8, boxW, boxH, {58, 12, 12, 255});
    drawText(8 + pad, 8 + pad, clockLine, {255, 214, 92, 255});
    drawText(8 + pad, 8 + pad + 7 * scale, frameLine, {255, 214, 92, 255});
  }
}

