// Object audio's gains (core/object_audio.hpp): the power always adds up to
// one, the nearest speaker is loudest, a sound on a speaker is mostly in it,
// the spread evens it out, and the layout puts the first pair in front.
#include "core/object_audio.hpp"

#include <cmath>
#include <cstdio>

namespace oa = deckboy::objectaudio;

static int failures = 0;

static void check(bool ok, const char* what) {
  std::printf("  %-64s %s\n", what, ok ? "ok" : "FAIL");
  if (!ok) ++failures;
}

static double power(const std::vector<float>& g) {
  double p = 0.0;
  for (float v : g) p += static_cast<double>(v) * v;
  return p;
}

int main() {
  std::printf("check: object audio\n");
  const std::vector<oa::Point> quad {{-1, 1}, {1, 1}, {1, -1}, {-1, -1}};

  bool unit = true;
  for (float x = -1.0f; x <= 1.0f; x += 0.25f) {
    for (float y = -1.0f; y <= 1.0f; y += 0.25f) {
      for (float s : {0.0f, 0.5f, 1.0f}) {
        if (std::abs(power(oa::gains(quad, {x, y}, s)) - 1.0) > 1e-4) unit = false;
      }
    }
  }
  check(unit, "the power adds up to one everywhere in the room");

  const auto centre = oa::gains(quad, {0, 0});
  check(std::abs(centre[0] - 0.5f) < 1e-4 && std::abs(centre[3] - 0.5f) < 1e-4,
        "in the middle of a square, every speaker at half (-6 dB)");

  const auto onFrontLeft = oa::gains(quad, {-1, 1});
  check(onFrontLeft[0] > 0.95f, "on a speaker, that speaker carries nearly all of it");
  check(onFrontLeft[2] < onFrontLeft[1] && onFrontLeft[2] < onFrontLeft[3],
        "and the far corner least");

  const auto front = oa::gains(quad, {0, 1});
  check(std::abs(front[0] - front[1]) < 1e-5 && front[0] > 2.0f * front[2],
        "front centre: the front pair equal, the back quiet");

  const auto wide = oa::gains(quad, {-1, 1}, 1.0f);
  check(wide[0] < onFrontLeft[0] && wide[2] > onFrontLeft[2], "the spread evens it out");

  // A room twice as wide as it is deep: a sound in the middle of the front is
  // nearer the back pair than the side walls' speakers would make it in a square.
  const std::vector<oa::Point> sides {{-1, 0}, {1, 0}, {0, 1}, {0, -1}};
  const auto squareRoom = oa::gains(sides, {0, 0}, 0.0f, 10.0f, 10.0f);
  const auto wideRoom = oa::gains(sides, {0, 0}, 0.0f, 20.0f, 10.0f);
  check(std::abs(squareRoom[0] - squareRoom[2]) < 1e-5 && wideRoom[0] < wideRoom[2] * 0.6f,
        "in a wide room the side walls' speakers are further away, and quieter");
  check(std::abs(power(wideRoom) - 1.0) < 1e-4, "and the power still adds up to one");
  const auto big = oa::gains(quad, {0.3f, 0.2f}, 0.4f, 40.0f, 40.0f);
  const auto small = oa::gains(quad, {0.3f, 0.2f}, 0.4f, 4.0f, 4.0f);
  bool same = true;
  for (std::size_t i = 0; i < big.size(); ++i) same = same && std::abs(big[i] - small[i]) < 1e-5;
  check(same, "a room's size alone, the same shape, changes nothing");

  const std::vector<oa::Point> one {{0.3f, -0.2f}};
  check(std::abs(oa::gains(one, {0.9f, 0.9f})[0] - 1.0f) < 1e-5, "one speaker plays all of it");
  check(oa::gains({}, {0, 0}).empty(), "no speakers, no gains");

  const auto nan = oa::gains(quad, {0, 0}, std::nanf(""));
  check(std::abs(power(nan) - 1.0) < 1e-4, "a spread that is not a number counts as none");

  check(oa::sidePoint({0, 0}, 0, 0.5f).x == -0.5f && oa::sidePoint({0, 0}, 1, 0.5f).x == 0.5f,
        "a stereo cue's sides stand the spread apart");
  check(oa::sidePoint({0.9f, 0}, 1, 0.5f).x == 1.0f, "and never outside the room");
  check(std::abs(oa::sideScale(0.0f) - 0.7071f) < 1e-4 && oa::sideScale(1.0f) == 1.0f,
        "together the sides go in at -3 dB each; apart, at full");

  const auto onePair = oa::layout(1, 0);
  check(onePair.size() == 2 && onePair[0].x < 0 && onePair[1].x > 0 && onePair[0].y > 0.7f && onePair[1].y > 0.7f &&
        onePair[0].y == onePair[1].y, "a layout of one pair: in front, left and right");
  const auto two = oa::layout(2, 0);
  check(two.size() == 4 && two[2].x < 0 && two[3].x > 0 && two[2].y < -0.7f && two[2].y == two[3].y,
        "of two pairs: the second behind, its left on the left");
  const auto three = oa::layout(3, 0);
  check(std::abs(three[2].y) < 1e-5 && three[2].x < 0 && three[3].x > 0 && three[4].y < -0.7f,
        "of three: the middle pair at the sides, the last behind");
  const auto withSub = oa::layout(1, 1);
  check(withSub.size() == 3 && std::abs(withSub[2].x) < 1e-5 && withSub[2].y > 0.8f,
        "a single output stands front centre");
  const auto singles = oa::layout(0, 3);
  check(singles.size() == 3 && singles[0].y > 0.8f && std::abs(singles[1].y) < 1e-5 && singles[2].y < -0.8f,
        "several single outputs: front to back down the middle");

  std::printf(failures ? "\n%d failed\n" : "\nall passed\n", failures);
  return failures ? 1 : 0;
}
