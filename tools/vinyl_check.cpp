// SPDX-License-Identifier: GPL-3.0-or-later
// Checks core/platter.hpp: the record under a motor and a hand, and its sound.
#include "core/platter.hpp"

#include <cstdio>
#include <functional>
#include <random>
#include <vector>

using deckboy::vinyl::Platter;
using deckboy::vinyl::VinylSound;

namespace {
int failures = 0;
void expect(bool ok, const char* what, double got = 0.0) {
  std::printf("%s %s (%.4g)\n", ok ? "ok  " : "FAIL", what, got);
  if (!ok) ++failures;
}
constexpr double kRate = 48000.0;
constexpr std::size_t kBlock = 128;

struct Rig {
  std::vector<std::int16_t> pcm;
  Platter platter;
  VinylSound sound;
  bool loop = false;
  std::vector<double> places;
  std::vector<std::int16_t> out;
  void sine(double hz, double seconds) {
    const auto n = static_cast<std::size_t>(seconds * kRate);
    pcm.resize(n * 2);
    for (std::size_t i = 0; i < n; ++i) {
      pcm[i * 2] = pcm[i * 2 + 1] =
        static_cast<std::int16_t>(std::lround(16000.0 * std::sin(2.0 * deckboy::vinyl::kPi * hz * i / kRate)));
    }
    platter.load(0.0, seconds, loop);
  }
  void run(double seconds) {
    double p[kBlock];
    std::int16_t o[kBlock * 2];
    for (std::size_t done = 0; done < static_cast<std::size_t>(seconds * kRate); done += kBlock) {
      platter.render(p, kBlock, kRate);
      sound.render(pcm.data(), pcm.size() / 2, kRate, p, kBlock, loop, o);
      places.insert(places.end(), p, p + kBlock);
      out.insert(out.end(), o, o + kBlock * 2);
    }
  }
  void forget() { places.clear(); out.clear(); }
};
double level(const std::vector<std::int16_t>& s, std::size_t from = 0) {
  double e = 0.0;
  std::size_t n = 0;
  for (std::size_t i = from * 2; i < s.size(); i += 2) { e += double(s[i]) * s[i]; ++n; }
  return n ? std::sqrt(e / n) : 0.0;
}
double pitch(const std::vector<std::int16_t>& s, std::size_t from) {
  int up = 0;
  std::size_t first = 0, last = 0;
  for (std::size_t i = from + 1; i < s.size() / 2; ++i) {
    if (s[(i - 1) * 2] < 0 && s[i * 2] >= 0) { if (!up) first = i; last = i; ++up; }
  }
  return up > 1 ? (up - 1) * kRate / double(last - first) : 0.0;
}
}  // namespace

int main() {
  {
    Rig r;
    r.sine(1000.0, 10.0);
    r.platter.setMotor(true);
    r.run(2.0);
    // Straight play lands on the clip's own samples and copies them.
    const std::size_t n = r.places.size() - 1;
    int off = 0;
    for (std::size_t i = n - 4800; i < n; ++i) {
      const auto k = static_cast<std::size_t>(std::llround(r.places[i] * kRate));
      if (r.out[i * 2] != r.pcm[k * 2]) ++off;
    }
    expect(off == 0, "at 1x the samples come out untouched", off);
    expect(std::fabs(pitch(r.out, 48000) - 1000.0) < 1.0, "1x keeps the pitch", pitch(r.out, 48000));
    r.forget();
    r.platter.setSpeed(2.0);
    r.run(1.0);
    expect(std::fabs(pitch(r.out, 24000) - 2000.0) < 4.0, "2x is an octave up", pitch(r.out, 24000));
    r.forget();
    r.platter.setSpeed(0.5);
    r.run(1.0);
    expect(std::fabs(pitch(r.out, 24000) - 500.0) < 2.0, "0.5x is an octave down", pitch(r.out, 24000));
  }
  {
    // What a speed-up may not do: fold high sound back down.
    Rig r;
    r.sine(15000.0, 10.0);
    r.platter.setSpeed(3.0);
    r.platter.setMotor(true);
    r.run(1.0);
    const double left = 20.0 * std::log10(std::max(1.0, level(r.out, 24000)) / (16000.0 / std::sqrt(2.0)));
    expect(left < -50.0, "15 kHz at 3x is gone, not folded back (dB)", left);
  }
  {
    Rig r;
    r.sine(1000.0, 10.0);
    r.platter.jump(5.0);
    r.platter.setMotor(true);
    r.run(0.5);
    r.platter.grab();
    r.run(0.3);
    r.forget();
    r.run(0.2);
    expect(level(r.out) < 1.0, "a held record is silent", level(r.out));
    const double held = r.platter.position();
    r.run(0.2);
    expect(std::fabs(r.platter.position() - held) < 1e-6, "and stays where it is held", r.platter.position() - held);
    // Pulled back at a steady 1x by a 125 Hz mouse.
    r.forget();
    for (int i = 0; i < 125; ++i) { r.platter.moveBy(-0.008, 0.008); r.run(0.008); }
    expect(std::fabs(pitch(r.out, 12000) - 1000.0) < 15.0, "pulled back at 1x, the pitch is 1x", pitch(r.out, 12000));
    // How far the needle is behind the hand, in milliseconds.
    const double lag = 1000.0 * (r.platter.position() - (held - 1.0));
    expect(lag > 0.0 && lag < 26.0, "the needle's lag behind a 125 Hz mouse (ms)", lag);
    // The steps of the mouse's reports, as a share of the speed.
    double lo = 1e9, hi = -1e9;
    for (std::size_t i = r.places.size() - 24000; i + 48 < r.places.size(); i += 48) {
      const double v = (r.places[i + 48] - r.places[i]) * kRate / 48.0;
      lo = std::min(lo, v);
      hi = std::max(hi, v);
    }
    expect(hi - lo < 0.05, "a 125 Hz mouse leaves no buzz (speed ripple)", hi - lo);
    r.platter.release();
    r.run(0.4);
    expect(std::fabs(r.platter.velocity() - 1.0) < 5e-3, "let go, it is back at speed", r.platter.velocity());
  }
  {
    Rig r;
    r.sine(200.0, 3.0);
    r.platter.jump(0.2);
    r.platter.grab();
    r.platter.moveBy(-5.0, 0.016);
    r.run(0.3);
    expect(r.platter.position() < 1e-6, "pulled past the start, it stops there", r.platter.position());
    r.platter.moveBy(0.5, 0.016);
    r.run(0.3);
    expect(std::fabs(r.platter.position() - 0.5) < 0.01, "and comes forward at once", r.platter.position());
    expect(!r.platter.atEnd(), "a hand never ends a clip");
    r.platter.moveBy(9.0, 0.016);
    r.run(0.3);
    expect(!r.platter.atEnd(), "not even at its end");
    r.platter.setMotor(true);
    r.platter.release();
    expect(r.platter.atEnd(), "let go there, it ends");
  }
  {
    Rig r;
    r.loop = true;
    r.sine(200.0, 2.0);
    r.platter.setMotor(true);
    r.run(5.0);
    bool inside = true;
    for (double p : r.places) inside = inside && p >= 0.0 && p < 2.0;
    expect(inside, "a looped clip goes round");
    r.platter.grab();
    r.platter.moveBy(-3.0, 0.016);
    r.forget();
    r.run(0.5);
    inside = true;
    for (double p : r.places) inside = inside && p >= 0.0 && p < 2.0;
    expect(inside, "and a hand can pull it back round");
    // No click at the seam: 200 Hz moves at most ~420 a sample at 1x.
    r.platter.release();
    r.forget();
    r.run(4.0);
    int worst = 0;
    for (std::size_t i = 4801; i < r.out.size() / 2; ++i) worst = std::max(worst, std::abs(r.out[i * 2] - r.out[(i - 1) * 2]));
    expect(worst < 460, "no click where it goes round", worst);
    expect(r.platter.laps() >= 3, "and the laps are counted", static_cast<double>(r.platter.laps()));
  }
  {
    // THROWN BACK: a backspin runs on, then turns round, as on a slipmat.
    Rig r;
    r.sine(1000.0, 20.0);
    r.platter.jump(15.0);
    r.platter.setMotor(true);
    r.platter.grab();
    for (int i = 0; i < 25; ++i) { r.platter.moveBy(-0.040, 0.008); r.run(0.008); }
    r.platter.release();
    r.run(0.2);
    expect(r.platter.velocity() < -1.5, "thrown back, it spins on", r.platter.velocity());
    r.run(0.8);
    expect(std::fabs(r.platter.velocity() - 1.0) < 1e-6, "and comes round to play", r.platter.velocity());
    // A cue point: no click where the needle lands.
    r.run(1.0);
    r.forget();
    r.platter.jump(3.00025);
    r.run(0.1);
    int worst = 0;
    for (std::size_t i = 1; i < r.out.size() / 2; ++i) worst = std::max(worst, std::abs(r.out[i * 2] - r.out[(i - 1) * 2]));
    expect(worst < 2700, "a jump does not click", worst);   // 1 kHz itself moves up to 2,094 a sample
  }
  {
    Rig r;
    r.sine(1000.0, 5.0);
    r.platter.setMotor(true);
    r.run(1.0);
    r.platter.nudge(0.05);
    r.run(0.02);
    expect(r.platter.velocity() > 1.02, "a brush of the edge speeds it up", r.platter.velocity());
    r.run(1.5);
    expect(std::fabs(r.platter.velocity() - 1.0) < 1e-6, "and wears off", r.platter.velocity());
    r.platter.setMotor(false);
    r.run(0.5);
    expect(std::fabs(r.platter.velocity()) < 1e-4, "the motor off, it stops", r.platter.velocity());
  }
  {
    // A CONTROL RECORD in place of the motor: its blocks come a little early
    // and a little late, as a thread's do, and a steady one must not warble.
    Rig r;
    r.sine(1000.0, 60.0);
    r.platter.jump(20.0);
    r.platter.setMotor(true);
    r.platter.startAtSpeed();
    r.platter.follow(true);
    std::minstd_rand gen(3);
    std::uniform_real_distribution<double> late(0.0, 0.003);
    double clock = 0.0, record = 0.0, told = 0.0, due = 0.0, lagWorst = 0.0;
    std::function<double(double)> speed = [](double) { return 1.02; };
    auto turn = [&](double seconds) {
      const double end = clock + seconds;
      while (clock < end - 1e-9) {
        record += speed(clock) * 128.0 / kRate;
        clock += 128.0 / kRate;
        if (clock >= due) {
          r.platter.recordMoved(record - told, speed(clock));
          told = record;
          due = clock + 0.005 + late(gen);
        }
        r.run(128.0 / kRate);
      }
    };
    const double at = r.platter.position();
    turn(3.0);
    r.forget();
    turn(1.0);
    double lo = 1e9, hi = -1e9;
    for (std::size_t i = 0; i + 480 < r.places.size(); i += 480) {
      const double v = (r.places[i + 480] - r.places[i]) * kRate / 480.0;
      lo = std::min(lo, v);
      hi = std::max(hi, v);
    }
    expect(hi - lo < 0.002, "a steady control record does not warble (speed ripple)", hi - lo);
    expect(std::fabs(r.platter.position() - at - record) < 0.012, "and the clip is with it, in s", r.platter.position() - at - record);
    // scratched, three times a second
    const double base = clock;
    speed = [&](double t) { return 2.6 * std::sin(2.0 * deckboy::vinyl::kPi * 3.0 * (t - base)); };
    const double off = r.platter.position() - record;
    for (int k = 0; k < 200; ++k) {
      turn(0.010);
      if (k > 20) lagWorst = std::max(lagWorst, std::fabs(r.platter.position() - off - record));
    }
    expect(lagWorst < 0.030, "scratched, it is never far from the record, in s", lagWorst);
    speed = [](double) { return 0.0; };
    turn(0.5);
    r.forget();
    turn(0.2);
    expect(level(r.out) < 1.0, "held still, it is silent", level(r.out));
    expect(std::fabs(r.platter.position() - off - record) < 0.003, "where the record is, in s", r.platter.position() - off - record);
    // The cable out: on at the speed it had, not a stop.
    speed = [](double) { return 1.0; };
    turn(1.5);
    r.run(1.0);
    expect(std::fabs(r.platter.velocity() - 1.0) < 0.01, "the input gone, it plays on", r.platter.velocity());
    speed = [](double) { return 0.0; };
    turn(0.4);
    // PAUSE: the record turns, the clip does not.
    r.platter.setMotor(false);
    turn(0.3);
    const double paused = r.platter.position();
    speed = [](double) { return 1.0; };
    turn(1.0);
    expect(std::fabs(r.platter.position() - paused) < 1e-6, "paused, the record moves nothing", r.platter.position() - paused);
    r.platter.setMotor(true);
    turn(0.5);
    expect(std::fabs(r.platter.velocity() - 1.0) < 0.02, "and playing again it does", r.platter.velocity());
    // Internal: the motor again, without a jump.
    r.forget();
    r.platter.follow(false);
    r.run(0.5);
    double worst = 0.0;
    for (std::size_t i = 1; i < r.places.size(); ++i) worst = std::max(worst, std::fabs(r.places[i] - r.places[i - 1]) * kRate);
    expect(worst < 1.05 && std::fabs(r.platter.velocity() - 1.0) < 1e-6, "back on the motor without a step", worst);
  }
  std::printf(failures ? "%d FAILED\n" : "all vinyl checks pass\n", failures);
  return failures ? 1 : 0;
}
