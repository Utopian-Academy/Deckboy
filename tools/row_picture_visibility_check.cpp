#include "core/row_picture_visibility.hpp"

#include <climits>
#include <iostream>

namespace {
struct Rect { int x, y, w, h; };
int failures = 0;
unsigned cases = 0;
void check(bool actual, bool expected, const char* label) {
  ++cases;
  if (actual == expected) return;
  ++failures;
  if (failures <= 20) std::cerr << label << ": got " << actual << ", expected " << expected << '\n';
}
bool brutePixels(const Rect& thumb, const Rect& clip) {
  for (int y = thumb.y; y < thumb.y + thumb.h; ++y) {
    for (int x = thumb.x; x < thumb.x + thumb.w; ++x) {
      if (x >= clip.x && x < clip.x + clip.w && y >= clip.y && y < clip.y + clip.h) return true;
    }
  }
  return false;
}
}

int main() {
  using deckboy::core::rowPictureShouldDraw;
  const Rect clip {100, 240, 400, 620}, thumb {110, 245, 68, 38};
  check(rowPictureShouldDraw(true, thumb, &clip), true, "full visible");
  check(rowPictureShouldDraw(false, thumb, &clip), false, "disabled");
  check(rowPictureShouldDraw(true, Rect {110, 202, 68, 38}, &clip), false, "touch top");
  check(rowPictureShouldDraw(true, Rect {110, 203, 68, 38}, &clip), true, "one pixel at top");
  check(rowPictureShouldDraw(true, Rect {110, 859, 68, 38}, &clip), true, "one pixel at bottom");
  check(rowPictureShouldDraw(true, Rect {110, 860, 68, 38}, &clip), false, "below clip");
  check(rowPictureShouldDraw(true, Rect {32, 245, 68, 38}, &clip), false, "touch left");
  check(rowPictureShouldDraw(true, Rect {33, 245, 68, 38}, &clip), true, "one pixel at left");
  check(rowPictureShouldDraw(true, Rect {499, 245, 68, 38}, &clip), true, "one pixel at right");
  check(rowPictureShouldDraw(true, Rect {500, 245, 68, 38}, &clip), false, "right");
  const Rect empty {100, 240, 400, 0};
  check(rowPictureShouldDraw(true, thumb, &empty), false, "empty clip");
  check(rowPictureShouldDraw(true, Rect {0, 0, 8, 38}, static_cast<const Rect*>(nullptr)), false, "original minimum width");
  check(rowPictureShouldDraw(true, Rect {0, 0, 68, 6}, static_cast<const Rect*>(nullptr)), false, "original minimum height");
  check(rowPictureShouldDraw(true, Rect {110, 1100, 68, 38}, static_cast<const Rect*>(nullptr)), true, "flying-pass no playlist clip");
  const Rect extreme {INT_MAX - 5, INT_MIN, 15, 15};
  check(rowPictureShouldDraw(true, Rect {INT_MAX - 4, INT_MIN + 2, 12, 12}, &extreme), true, "overflow-safe");
  // Exhaustive small rectangles against a discrete pixel oracle, including
  // negative coordinate, empty clip, tiny image, every partially visible edge.
  for (int tx = -4; tx <= 4; ++tx) for (int ty = -4; ty <= 4; ++ty)
    for (int tw = 7; tw <= 11; ++tw) for (int th = 5; th <= 9; ++th)
      for (int cx = -3; cx <= 3; ++cx) for (int cy = -3; cy <= 3; ++cy) {
        const Rect t {tx, ty, tw, th}, c {cx, cy, 3, 4};
        check(rowPictureShouldDraw(true, t, &c),
              tw > 8 && th > 6 && brutePixels(t, c), "exhaustive pixel oracle");
      }
  // Synthetic 40-row list: every row is visited, picture jobs only for the
  // visible thumbnails. Scrolling brings new rows into eligibility.
  auto count = [&](int scroll) {
    int visible = 0;
    for (int row = 0; row < 40; ++row)
      if (rowPictureShouldDraw(true, Rect {110, 245 + row * 88 - scroll, 68, 38}, &clip))
        ++visible;
    return visible;
  };
  check(count(0) == 7, true, "40 rows at top");
  check(count(880) == 7, true, "40 rows at mid-list");
  check(count(10000) == 0, true, "all offscreen");
  std::cout << (failures ? "FAIL " : "PASS ") << cases << " row-picture visibility cases; " << failures << " failures\n";
  return failures ? 1 : 0;
}
