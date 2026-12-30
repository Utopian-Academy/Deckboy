// SPDX-License-Identifier: GPL-3.0-or-later
// Exact block-grid boundary witness, SDL-free. Compile with -I native.
#include "engine/sutekh_tunneller.hpp"
#include <array>
#include <cstdint>
#include <iostream>
#include <limits>

using deckboy::sutekh::blockSampleCoordinate;
static_assert(blockSampleCoordinate(9, 540, 360, 7) == 3);
static_assert(blockSampleCoordinate(10, 540, 360, 7) == 10);
static_assert(blockSampleCoordinate(11, 540, 360, 7) == 10);
static_assert(blockSampleCoordinate(30, 540, 360, 7) == 17);
static_assert(blockSampleCoordinate(31, 540, 360, 7) == 24);
static_assert(blockSampleCoordinate(32, 540, 360, 7) == 24);

int main() {
  // 360->540 with a 7-cell block is the actual Ming Mecca red on FXC.
  // Exercise both sides of every boundary, different desk/program ratios,
  // odd raster sizes, and the maximum supported dimensions and block sizes.
  constexpr std::array<std::array<int, 2>, 16> scales {{
    {640, 360}, {960, 640}, {540, 360}, {360, 240},
    {1080, 360}, {1920, 640}, {2160, 540}, {3840, 960},
    {4320, 540}, {7680, 960}, {7680, 7680}, {7679, 7679},
    {359, 240}, {641, 427}, {1081, 360}, {1919, 540}
  }};
  std::uint64_t cases = 0, boundaries = 0;
  for (const auto& scale : scales) {
    const int out = scale[0], in = scale[1];
    for (int block = 1; block <= 16; ++block) {
      for (int x = 0; x < out; ++x) {
        const std::uint64_t n = (2ull * static_cast<unsigned>(x) + 1ull) * in;
        const std::uint64_t d = 2ull * out * block;
        const int expected = std::min(in - 1,
            static_cast<int>(std::floor(static_cast<double>(n) / d) * block + block / 2));
        if (n > std::numeric_limits<std::uint32_t>::max() ||
            d > std::numeric_limits<std::uint32_t>::max()) return 1;
        // Model the exact 32-bit unsigned products/division in both shaders.
        const std::uint32_t q = static_cast<std::uint32_t>(n) / static_cast<std::uint32_t>(d);
        const int gpu = std::min(in - 1, static_cast<int>(q) * block + block / 2);
        if (blockSampleCoordinate(x, out, in, block) != expected ||
            gpu != expected) {
          std::cerr << "grid mismatch " << x << ' ' << out << ' ' << in << ' ' << block << '\n';
          return 1;
        }
        ++cases;
        if (n % d == 0) ++boundaries;
      }
    }
  }
  // Directly exercise every failing exact-boundary row and its neighbours.
  for (int y = 10; y < 540; y += 21) {
    const int centre = ((2 * y + 1) / 21) * 7 + 3;
    const int nextCentre = std::min(359, centre);
    if (blockSampleCoordinate(y, 540, 360, 7) != nextCentre ||
        blockSampleCoordinate(y - 1, 540, 360, 7) != std::min(359, centre - 7) ||
        blockSampleCoordinate(y + 1, 540, 360, 7) != nextCentre) return 1;
  }
  std::cout << "Sutekh rational block grid: " << cases << " samples, "
            << boundaries << " exact boundaries; CPU and 32-bit GPU arithmetic match\n";
}
