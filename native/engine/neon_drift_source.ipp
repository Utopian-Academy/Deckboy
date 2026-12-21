// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 Utopian Academy
//
// NEON DRIFT in the engine (engine/neon_drift.hpp): its clock, the CPU
// picture and the card's plan. Included into media_engine.cpp, beside the
// Tunneller's glue, and kept in a file of its own so the engine's own code
// changes by a few lines.
//
// ONE CLOCK A CUE. The flight's distance and every thing's turn are speeds
// integrated over time (so an oscillator on SPEED never makes it jump), and
// every picture of the cue -- the output's on the card, the desk's on the
// CPU, a row picture at a moment of its own -- reads the same clock at its
// own moment. The clock is a list of stretches, each a start, a place and a
// rate; a new rate starts a new stretch where the old one has got to, so the
// place is continuous, and any moment, earlier or later, has one answer.

namespace {

struct NeonDriftClock {
  struct Stretch {
    double t0 = 0.0, travel = 0.0, turn = 0.0;   // where the stretch starts
    double speed = 0.0, spin = 0.0;              // its rates, units and radians a second
  };
  std::vector<Stretch> stretches;
  std::chrono::steady_clock::time_point used {};
};

std::mutex& neonDriftClockMutex() { static std::mutex m; return m; }
std::map<std::string, NeonDriftClock>& neonDriftClocks() { static std::map<std::string, NeonDriftClock> m; return m; }

// The flight's speed for SPEED 0-1 (units a second), and every thing's turn
// for SPIN (radians a second of the slowest): neondrift::advance's.
double neonDriftSpeed(double speed) {
  const double s = std::clamp(speed, 0.0, 1.0);
  return s * s * 30.0 + s * 2.0;
}
double neonDriftSpin(double spin) { return std::clamp(spin, 0.0, 1.0) * 1.6; }

// The cue's place at animTime, under the cue's settings now.
deckboy::neondrift::State neonDriftStateAt(const std::string& cueId, double animTime, const NeonDriftSettings& set) {
  const double speed = neonDriftSpeed(set.speed), spin = neonDriftSpin(set.spin);
  std::lock_guard<std::mutex> lock(neonDriftClockMutex());
  auto& clocks = neonDriftClocks();
  // Cues long gone give their clocks back.
  if (clocks.size() > 32) {
    const auto now = std::chrono::steady_clock::now();
    for (auto it = clocks.begin(); it != clocks.end();) {
      it = now - it->second.used > std::chrono::minutes(10) ? clocks.erase(it) : std::next(it);
    }
  }
  NeonDriftClock& clock = clocks[cueId];
  clock.used = std::chrono::steady_clock::now();
  auto& list = clock.stretches;
  // The clock starts at the cue's time 0, not at the first picture asked for,
  // so a picture of second 4 is the same place whoever asks first: the desk,
  // an output, a file render or a second Deckboy drawing the same moment.
  if (list.empty()) list.push_back({std::min(0.0, animTime), 0.0, 0.0, speed, spin});
  // The stretch this moment is in: the last that starts at or before it (or
  // the first, run backwards, for a moment before the clock began).
  std::size_t k = list.size() - 1;
  while (k > 0 && list[k].t0 > animTime) --k;
  const auto& at = list[k];
  const double dt = animTime - at.t0;
  deckboy::neondrift::State st;
  st.started = true;
  st.lastTime = animTime;
  st.travel = at.travel + at.speed * dt;
  st.turn = at.turn + at.spin * dt;
  st.flow = animTime;
  // A new rate at the newest moment starts a new stretch here. A moment
  // further back (a row picture) never rewrites what is already told.
  if (k == list.size() - 1 && dt > 0.0 && (std::fabs(speed - at.speed) > 1e-9 || std::fabs(spin - at.spin) > 1e-9)) {
    list.push_back({animTime, st.travel, st.turn, speed, spin});
    if (list.size() > 512) list.erase(list.begin(), list.begin() + 256);
  }
  return st;
}

// The cue's settings as the scene's controls: one place, for the CPU
// picture and the card's plan alike. The dice come from the cue's id, so
// every copy of the cue flies through the same space.
deckboy::neondrift::Controls neonDriftControls(const NeonDriftSettings& set, const std::string& cueId) {
  deckboy::neondrift::Controls c;
  std::uint32_t h = 2166136261u;
  for (unsigned char ch : cueId) h = (h ^ ch) * 16777619u;
  c.seed = h;
  c.view = set.view;
  c.speed = set.speed;
  c.density = set.density;
  c.size = set.size;
  c.spin = set.spin;
  c.ribbons = set.ribbons;
  c.wind = set.wind;
  c.look = set.look;
  c.roll = set.roll;
  c.glow = set.glow;
  c.fov = set.fov;
  c.hue = set.colour;
  c.bright = set.bright;
  c.detail = set.detail;
  return c;
}

}  // namespace

// The CPU picture: at the frame's size, on the internal raster its detail
// gives, scaled up. Only where the card cannot draw it (no card, or a look
// on the cue the card does not carry) and for the desk's own copies.
void buildNeonDrift(DecodedFrame& frame, double animTime, const NeonDriftSettings& set, const std::string& cueId) {
  const int W = frame.width, H = frame.height;
  if (W <= 0 || H <= 0) return;
  frame.format = FramePixelFormat::RGBA32;
  frame.pixels.resize(static_cast<std::size_t>(W) * static_cast<std::size_t>(H) * 4u);
  const deckboy::neondrift::State st = neonDriftStateAt(cueId, animTime, set);
  const deckboy::neondrift::Controls c = neonDriftControls(set, cueId);
  static thread_local std::vector<float> scratch;
  deckboy::neondrift::renderAt(st, c, W, H, frame.pixels.data(),
                               [](int height, int width, auto&& fn) {
                                 deckboy::effects::detail::parallelRows(height, width, fn);
                               },
                               &scratch);
}

// planNeonDriftSource - one moment of Neon Drift for the card (gpu_effects.hlsl
// neonMain): the CPU reads the cue's clock and works out the frame's numbers
// (neondrift::sceneFor, the code the CPU picture runs); the card marches every
// pixel. Drawn at the size the CPU picture would be (half, while that is above
// 1200 rows), and the output stretches it as before.
static bool planNeonDriftSource(const Cue& cue, double animTime, int width, int height,
                                deckboy::gpu::SourcePlan& plan) {
  while (height > 1200 && width % 2 == 0 && height % 2 == 0 && width / 2 >= 320 && height / 2 >= 180) {
    width /= 2;
    height /= 2;
  }
  static std::atomic<std::uint64_t> moments {0};
  const deckboy::neondrift::State st = neonDriftStateAt(cue.id, animTime, cue.neonDrift);
  const deckboy::neondrift::Controls c = neonDriftControls(cue.neonDrift, cue.id);
  const deckboy::neondrift::Scene scene = deckboy::neondrift::sceneFor(st, c, width, height);
  plan = deckboy::gpu::SourcePlan {};
  plan.kind = deckboy::gpu::SourcePlan::NeonDrift;
  plan.width = width;
  plan.height = height;
  plan.srcW = 2;   // nothing traced: the runner's buffers stay a token size
  plan.srcH = 2;
  plan.moment = ++moments;
  plan.seed = scene.F.seed;
  deckboy::neondrift::packForCard(scene, c.detail, plan.tab);
  return true;
}
