// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.
//
// core/control_record.hpp against a SIMULATED control record: a tone of our
// own with the faults of a real pickup (noise, rumble, one channel louder, the
// two not a quarter of a wave apart, some of one in the other, the level that
// rises with speed), scratched, held, spun back, and lifted. No maker's tone is
// used, and no real turntable has been. CTest: control-record.
#include "core/control_record.hpp"

#include <cstdio>
#include <functional>
#include <random>
#include <vector>

using namespace deckboy::vinyl;

namespace {
int failures = 0;
void expect(bool ok, const char* what, double got = 0.0) {
  if (!ok) ++failures;
  std::printf("%s %s (%.4g)\n", ok ? "[ok]" : "[FAIL]", what, got);
}

struct Hand {
  double rate;
  std::vector<double> speed;
  std::vector<char> down;
  void add(double seconds, const std::function<double(double)>& f, bool needle = true) {
    const int n = static_cast<int>(seconds * rate);
    for (int i = 0; i < n; ++i) { speed.push_back(f(i / rate)); down.push_back(needle ? 1 : 0); }
  }
};
struct Pickup {
  double noiseDb = -56.0, level = 0.28, louder = 0.9, slant = 8.0 * kPi / 180.0, leak = 0.03;
  bool swapped = false, oneWire = false;
};
struct Groove {
  std::vector<double> left, right, place;
};
Groove play(const Hand& h, double hz, bool rightLeads, const Pickup& p, unsigned seed) {
  std::mt19937 gen(seed);
  std::normal_distribution<double> hiss(0.0, 1.0);
  const double noise = std::pow(10.0, p.noiseDb / 20.0);
  Groove g;
  double place = 30.0, on = 0.0;
  for (std::size_t i = 0; i < h.speed.size(); ++i) {
    const double t = static_cast<double>(i) / h.rate;
    // put down again, it is somewhere else on the record
    if (i > 0 && h.down[i] && !h.down[i - 1]) place += 170.0;
    place += h.speed[i] / h.rate;
    const double a = 2.0 * kPi * std::fmod(place * hz, 1000.0);
    // some makers dip some waves to carry a code; the angle must not mind
    const double dip = std::fmod(std::floor(place * hz) * 0.37, 1.0) < 0.5 ? 1.0 - (1.0 - std::cos(a)) * 0.25 : 1.0;
    on += ((h.down[i] ? 1.0 : 0.0) - on) * (960.0 / h.rate);   // off the groove in about a millisecond
    const double size = on * p.level * std::sqrt(std::min(4.0, std::fabs(h.speed[i]))) * dip;
    const double rumble = 0.004 * std::sin(2.0 * kPi * 0.55 * t) + 0.003 * std::sin(2.0 * kPi * 28.0 * t);
    double r = std::sin(a) * size, l = std::sin(a + (rightLeads ? -0.5 : 0.5) * kPi + p.slant) * size * p.louder;
    const double cl = l + p.leak * r, cr = r + p.leak * l;
    l = cl + rumble + noise * hiss(gen) + 0.002;
    r = p.oneWire ? noise * hiss(gen) : cr + rumble + noise * hiss(gen) - 0.001;
    if (p.swapped) std::swap(l, r);
    g.left.push_back(std::clamp(l, -1.0, 1.0));
    g.right.push_back(std::clamp(r, -1.0, 1.0));
    g.place.push_back(place);
  }
  return g;
}
double ramp(double x) { return x <= 0.0 ? 0.0 : x >= 1.0 ? 1.0 : x * x * (3.0 - 2.0 * x); }

Hand aSet(double rate) {
  Hand h;
  h.rate = rate;
  const auto one = [](double) { return 1.0; };
  h.add(0.6, [](double t) { return ramp(t / 0.55); });
  h.add(1.6, one);
  for (const double f : {2.5, 2.5, 3.5, 3.5, 5.0, 5.0, 5.0}) h.add(1.0 / f, [f](double t) { return f * 0.95 * std::sin(2.0 * kPi * f * t); });
  h.add(0.1, [](double t) { return ramp(t / 0.1); });
  h.add(0.8, one);
  for (int k = 0; k < 4; ++k) {
    h.add(0.12, [](double t) { return 3.2 * std::sin(kPi * t / 0.12); });
    h.add(0.05, [](double) { return 0.0; });
    h.add(0.12, [](double t) { return -1.6 * std::sin(kPi * t / 0.12); });
    h.add(0.04, [](double) { return 0.0; });
  }
  h.add(0.05, [](double t) { return 0.3 * (1.0 - ramp(t / 0.05)); });
  h.add(0.8, [](double) { return 0.0; });
  h.add(0.1, [](double t) { return ramp(t / 0.1); });
  h.add(0.8, one);
  h.add(0.08, [](double t) { return 1.0 - 7.0 * ramp(t / 0.08); });
  h.add(1.3, [](double t) { return -6.0 * std::pow(1.0 - t / 1.3, 1.5); });
  h.add(0.3, [](double t) { return ramp(t / 0.3); });
  h.add(0.8, one);
  return h;
}

void followed() {
  for (const auto& tone : kControlTones) {
    for (const double rate : {44100.0, 48000.0, 96000.0}) {
      const Hand h = aSet(rate);
      const Groove g = play(h, tone.hz, tone.rightLeads, {}, 3);
      ControlRecord c;
      c.start(rate, tone.hz, tone.rightLeads);
      const auto settle = static_cast<std::size_t>(rate * 1.8);
      double off = 0.0, worst = 0.0, sum = 0.0, lag = 0.0;
      std::size_t n = 0;
      std::vector<double> speed;
      for (std::size_t i = 0; i < g.left.size(); ++i) {
        c.feed(g.left[i], g.right[i]);
        speed.push_back(c.velocity());
        if (i == settle) off = g.place[i] - c.position();
        if (i > settle) {
          const double e = c.position() + off - g.place[i];
          worst = std::max(worst, std::fabs(e));
          sum += e * e;
          ++n;
        }
      }
      // how late the speed is: the shift that fits it best
      double best = 1e9;
      for (int late = 0; late < static_cast<int>(rate * 0.008); ++late) {
        double e = 0.0;
        for (std::size_t i = settle + 2000; i < speed.size(); i += 11) {
          const double d = speed[i] - h.speed[i - static_cast<std::size_t>(late)];
          e += d * d;
        }
        if (e < best) { best = e; lag = 1000.0 * late / rate; }
      }
      const double rms = 1000.0 * std::sqrt(sum / static_cast<double>(n));
      std::printf("     %.0f Hz tone at %.0f: off by %.2f ms rms, %.2f ms at worst; speed %.1f ms late\n", tone.hz, rate, rms, worst * 1000.0, lag);
      expect(rms < 1.5 && worst < 0.003, "a scratched record is followed, in ms", worst * 1000.0);
      expect(lag < 3.0, "and its speed is known at once, in ms", lag);
    }
  }
}

void lifted() {
  constexpr double kRate = 48000.0;
  Hand h;
  h.rate = kRate;
  h.add(0.3, [](double t) { return ramp(t / 0.3); });
  h.add(2.0, [](double) { return 1.03; });
  const std::size_t up = h.speed.size();
  h.add(1.5, [](double) { return 1.03; }, false);
  const std::size_t down = h.speed.size();
  h.add(1.5, [](double) { return 1.03; });
  const Groove g = play(h, 1000.0, true, {}, 5);
  ControlRecord c;
  c.start(kRate, 1000.0, true);
  double from = 0.0, worst = 0.0, seen = -1.0;
  bool held = false;
  for (std::size_t i = 0; i < g.left.size(); ++i) {
    c.feed(g.left[i], g.right[i]);
    if (i == up) from = c.position();
    if (i > up) {
      worst = std::max(worst, std::fabs(c.position() - from - 1.03 * static_cast<double>(i - up) / kRate));
      held = held || c.state() == ControlRecord::State::Held;
      if (seen < 0.0 && c.state() == ControlRecord::State::Lifted) seen = 1000.0 * static_cast<double>(i - up) / kRate;
      if (i == down - 1) expect(c.state() == ControlRecord::State::Lifted, "a lifted needle is known for one");
    }
  }
  expect(seen >= 0.0 && seen < 25.0, "soon after it left, in ms", seen);
  expect(!held && worst < 0.025, "the clip goes on at its speed, and does not jump when the needle lands elsewhere, in s", worst);
  expect(c.state() == ControlRecord::State::Turning, "and is the record's again");
}

// The two silences, many times over, at three amounts of noise.
void holdOrLift() {
  constexpr double kRate = 48000.0;
  std::mt19937 gen(7);
  std::uniform_real_distribution<double> u(0.0, 1.0);
  for (const double noise : {-66.0, -56.0, -46.0}) {
    int wrong = 0, tries = 0;
    for (int k = 0; k < 120; ++k) {
      const double sp = 0.92 + 0.16 * u(gen), stop = 0.008 + 0.12 * u(gen) * u(gen);
      const bool lift = k % 2 == 1;
      Hand h;
      h.rate = kRate;
      h.add(0.5 + u(gen) * 0.08, [&](double t) { return sp * std::min(1.0, t / 0.1); });
      h.add(0.3, [&](double t) { return lift ? sp : sp * (1.0 - std::min(1.0, t / stop)); }, !lift);
      Pickup p;
      p.noiseDb = noise;
      const Groove g = play(h, 1000.0, true, p, 100u + static_cast<unsigned>(k));
      ControlRecord c;
      c.start(kRate, 1000.0, true);
      bool wasLifted = false;
      for (std::size_t i = 0; i < g.left.size(); ++i) {
        c.feed(g.left[i], g.right[i]);
        wasLifted = wasLifted || c.state() == ControlRecord::State::Lifted;
      }
      ++tries;
      if (wasLifted != lift) ++wrong;
    }
    std::printf("     noise at %.0f dBFS: %d of %d silences taken for the other\n", noise, wrong, tries);
    // -46 is a bad earth or a worn needle: it still mostly works there.
    expect(wrong * 100 <= tries * (noise < -50.0 ? 1 : 10), "a hand's stop and a lifted needle are told apart, wrong", wrong);
  }
}

void wires() {
  constexpr double kRate = 48000.0;
  Hand h;
  h.rate = kRate;
  h.add(0.3, [](double t) { return ramp(t / 0.3); });
  h.add(2.5, [](double) { return 1.0; });
  auto run = [&](const Pickup& p) {
    const Groove g = play(h, 1000.0, true, p, 9);
    ControlRecord c;
    c.start(kRate, 1000.0, true);
    for (std::size_t i = 0; i < g.left.size(); ++i) c.feed(g.left[i], g.right[i]);
    return c;
  };
  Pickup p;
  expect(run(p).roundness() > 0.8, "a good pickup draws a round circle", run(p).roundness());
  p.swapped = true;
  expect(run(p).velocity() < -0.95, "left and right swapped, it runs backwards", run(p).velocity());
  p.swapped = false;
  p.oneWire = true;
  expect(run(p).roundness() < 0.3, "one wire off, it is a line", run(p).roundness());
  p = {};
  p.louder = 0.5;
  p.slant = 25.0 * kPi / 180.0;
  const ControlRecord bad = run(p);
  expect(std::fabs(bad.velocity() - 1.0) < 0.05, "a poor one is straightened", bad.velocity());

  std::mt19937 gen(4);
  std::normal_distribution<double> hiss(0.0, 0.002);
  ControlRecord none;
  none.start(kRate, 1000.0, true);
  for (int i = 0; i < 96000; ++i) none.feed(hiss(gen), hiss(gen));
  expect(none.state() == ControlRecord::State::Silent && none.position() == 0.0, "hiss alone is no record");

  expect(controlToneNear(1040.0) == &kControlTones[0] && controlToneNear(2480.0) == &kControlTones[3] && !controlToneNear(440.0) &&
             controlToneNear(1290.0) == &kControlTones[1], "a tone is known by its pitch at 33");
}
}  // namespace

int main() {
  followed();
  lifted();
  holdOrLift();
  wires();
  std::printf(failures ? "%d FAILED\n" : "all control record checks pass\n", failures);
  return failures ? 1 : 0;
}
