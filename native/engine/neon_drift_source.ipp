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
  c.palette = set.palette;
  for (std::size_t i = 0; i < set.colours.size(); ++i) c.colours[i] = static_cast<std::uint32_t>(set.colours[i]) & 0xFFFFFFu;
  c.objects = set.objects;
  for (std::size_t i = 0; i < set.mix.size(); ++i) c.mix[i] = set.mix[i];
  c.pictureOn = set.pictureOn;
  return c;
}

// ---------------------------------------------------------------------------
// THE OPERATOR'S OWN, loaded once a file (and again when the file changes),
// in the background: until a file is ready the flight goes on without it.
// ---------------------------------------------------------------------------
struct NeonLoaded {
  std::atomic<bool> done {false};
  std::string error;
  std::shared_ptr<const deckboy::neondrift::PictureClip> picture;
  std::shared_ptr<const deckboy::neondrift::LogoAsset> logo;
  std::shared_ptr<const std::vector<float>> model;   // one field, kModelN cubed
};

std::mutex& neonAssetMutex() { static std::mutex m; return m; }
std::map<std::string, std::shared_ptr<NeonLoaded>>& neonAssetCache() {
  static std::map<std::string, std::shared_ptr<NeonLoaded>> m;
  return m;
}

// ffmpeg's frames of a file, as RGBA words. Stills come out as one frame.
bool neonDriftDecode(const std::vector<std::string>& args, int& w, int& h,
                     std::vector<std::vector<std::uint32_t>>& frames, std::size_t maxFrames, std::string& error) {
  ChildProcess ff;
  if (!spawnProcess(ff, args, SpawnOptions::pipedStdout()) || ff.readFd < 0) {
    error = "could not start ffmpeg";
    return false;
  }
  std::vector<std::uint8_t> bytes;
  std::uint8_t buf[65536];
  std::size_t at = 0;
  bool good = true;
  for (;;) {
    const int n = readSome(ff.readFd, buf, sizeof(buf));
    if (n <= 0) break;
    bytes.insert(bytes.end(), buf, buf + n);
    if (!deckboy::neondrift::takeFrames(bytes, at, w, h, frames, maxFrames)) { good = false; break; }
    if (frames.size() >= maxFrames) break;
    if (at > (1u << 22)) {
      bytes.erase(bytes.begin(), bytes.begin() + static_cast<std::ptrdiff_t>(at));
      at = 0;
    }
  }
  ff.finish(3000);
  if (!good || frames.empty()) {
    error = "nothing could be read from it";
    return false;
  }
  return true;
}

void neonDriftLoad(char kind, const std::string& path, const std::shared_ptr<NeonLoaded>& into) {
  namespace nd = deckboy::neondrift;
  std::string error;
  if (kind == 'P') {
    auto clip = std::make_shared<nd::PictureClip>();
    const std::string side = std::to_string(nd::kPictureMax);
    if (neonDriftDecode({"ffmpeg", "-v", "error", "-t", "20", "-i", path, "-an", "-vf",
                         "fps=24,scale=" + side + ":" + side + ":force_original_aspect_ratio=decrease",
                         "-f", "image2pipe", "-vcodec", "ppm", "-"},
                        clip->w, clip->h, clip->frames, 480, error)) {
      clip->fps = 24.0;
      into->picture = std::move(clip);
    }
  } else if (kind == 'L') {
    int w = 0, h = 0;
    std::vector<std::vector<std::uint32_t>> frames;
    if (neonDriftDecode({"ffmpeg", "-v", "error", "-i", path, "-frames:v", "1", "-vf",
                         "scale=512:512:force_original_aspect_ratio=decrease", "-f", "image2pipe", "-vcodec", "pam",
                         "-pix_fmt", "rgba", "-"},
                        w, h, frames, 1, error)) {
      auto logo = std::make_shared<nd::LogoAsset>();
      if (nd::makeLogo(frames.front(), w, h, *logo, error)) into->logo = std::move(logo);
    }
  } else {
    std::vector<float> tris;
    auto field = std::make_shared<std::vector<float>>();
    if (nd::loadMesh(path, tris, error) && nd::bakeModel(std::move(tris), *field, error)) into->model = std::move(field);
  }
  if (!error.empty()) {
    into->error = error;
    std::cerr << "neon drift: " << path << ": " << error << std::endl;
  }
  into->done.store(true, std::memory_order_release);
}

// The loaded file, or one on its way. Keyed by the file's time too, so a file
// saved again is read again.
std::shared_ptr<NeonLoaded> neonDriftAsset(char kind, const std::string& path) {
  std::error_code ec;
  const auto stamp = dbfs::last_write_time(dbfs::u8path(path), ec);
  const std::string key = std::string(1, kind) + path + "@" +
                          (ec ? std::string("?") : std::to_string(static_cast<long long>(stamp.time_since_epoch().count())));
  std::lock_guard<std::mutex> lock(neonAssetMutex());
  auto& cache = neonAssetCache();
  auto it = cache.find(key);
  if (it != cache.end()) return it->second;
  // An older copy of the same file goes.
  for (auto old = cache.begin(); old != cache.end();) {
    old = old->first.rfind(std::string(1, kind) + path + "@", 0) == 0 && old->second->done.load() ? cache.erase(old)
                                                                                                    : std::next(old);
  }
  auto entry = std::make_shared<NeonLoaded>();
  cache[key] = entry;
  if (ec) {
    entry->error = "cannot find the file";
    entry->done.store(true);
    return entry;
  }
  std::thread([kind, path, entry] { neonDriftLoad(kind, path, entry); }).detach();
  return entry;
}

// One moment's own: what the march reads, and what the card is sent.
struct NeonMoment {
  deckboy::neondrift::Assets view;
  std::shared_ptr<const std::vector<std::uint32_t>> words;   // the picture's frame, then the logo's colours
  std::shared_ptr<const std::vector<float>> floats;          // the logo's outline, then the models
  std::uint64_t wordsKey = 0, floatsKey = 0;
  // Kept alive while the moment is drawn.
  std::shared_ptr<NeonLoaded> picture, logo;
  std::vector<std::shared_ptr<NeonLoaded>> models;
};

std::uint64_t neonKeyOf(const void* p, std::uint64_t salt) {
  return (static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(p)) * 0x9E3779B97F4A7C15ull) ^ salt;
}

NeonMoment neonDriftMoment(const NeonDriftSettings& set, double animTime, bool forCard) {
  namespace nd = deckboy::neondrift;
  NeonMoment m;
  if (!set.picture.empty()) m.picture = neonDriftAsset('P', set.picture);
  if (!set.logo.empty()) m.logo = neonDriftAsset('L', set.logo);
  for (const std::string& path : set.models) {
    if (path.empty() || m.models.size() >= static_cast<std::size_t>(nd::kMaxModels)) continue;
    m.models.push_back(neonDriftAsset('M', path));
  }
  auto ready = [](const std::shared_ptr<NeonLoaded>& a) { return a && a->done.load(std::memory_order_acquire); };
  const nd::PictureClip* clip = ready(m.picture) && m.picture->picture ? m.picture->picture.get() : nullptr;
  const nd::LogoAsset* logo = ready(m.logo) && m.logo->logo ? m.logo->logo.get() : nullptr;
  std::vector<const std::vector<float>*> fields;
  for (const auto& a : m.models)
    if (ready(a) && a->model) fields.push_back(a->model.get());
  std::size_t frameIndex = 0;
  const std::vector<std::uint32_t>* frame = clip ? clip->frameAt(animTime, &frameIndex) : nullptr;
  if (frame) {
    m.view.picture = frame->data();
    m.view.picW = clip->w;
    m.view.picH = clip->h;
  }
  // The floats: the logo's outline (zeros without one), then each model. Made
  // once for each set of loaded files and kept.
  const std::size_t logoN = static_cast<std::size_t>(nd::kLogoN) * nd::kLogoN;
  const std::size_t modelN = static_cast<std::size_t>(nd::kModelN) * nd::kModelN * nd::kModelN;
  if (logo || !fields.empty()) {
    std::uint64_t key = neonKeyOf(logo, 0x51u);
    for (const auto* f : fields) key = key * 1099511628211ull ^ neonKeyOf(f, 0x77u);
    static std::mutex joinedMutex;
    static std::map<std::uint64_t, std::shared_ptr<const std::vector<float>>> joined;
    std::lock_guard<std::mutex> lock(joinedMutex);
    auto it = joined.find(key);
    if (it == joined.end()) {
      if (joined.size() > 16) joined.clear();
      auto all = std::make_shared<std::vector<float>>(logoN + fields.size() * modelN, 0.0f);
      if (logo) std::copy(logo->field.begin(), logo->field.end(), all->begin());
      for (std::size_t i = 0; i < fields.size(); ++i)
        std::copy(fields[i]->begin(), fields[i]->end(), all->begin() + static_cast<std::ptrdiff_t>(logoN + i * modelN));
      it = joined.emplace(key, std::move(all)).first;
    }
    m.floats = it->second;
    m.floatsKey = key | 1u;
    if (logo) {
      m.view.logoField = m.floats->data();
      m.view.logoRgba = logo->rgba.data();
      m.view.logoAspect = logo->aspect;
    }
    if (!fields.empty()) {
      m.view.models = m.floats->data() + logoN;
      m.view.modelCount = static_cast<int>(fields.size());
    }
  }
  // The words, for the card: this moment's frame, then the logo's colours.
  if (forCard && (frame || logo)) {
    auto words = std::make_shared<std::vector<std::uint32_t>>();
    if (frame) words->insert(words->end(), frame->begin(), frame->end());
    if (logo) words->insert(words->end(), logo->rgba.begin(), logo->rgba.end());
    m.words = std::move(words);
    m.wordsKey = (neonKeyOf(clip, frameIndex + 1u) ^ neonKeyOf(logo, 0x99u)) | 1u;
  }
  return m;
}

}  // namespace

// The CPU picture: at the frame's size, on the internal raster its detail
// gives, scaled up. Only where the card cannot draw it (no card, or a look
// on the cue the card does not carry) and for the desk's own copies.
// A SLOW PROCESSOR (a Pi 3 has no card Deckboy can draw this on) would take
// seconds over one frame at the detail's raster and hold the output still.
// So each cue's raster follows how long its last frame took: down towards
// 96 across while a frame takes longer than kNeonCpuBudgetMs, back up to the
// detail's own raster when there is room. Off for the reference dumps, which
// must draw at exactly the detail's raster (setNeonDriftAdaptive).
static std::atomic<bool>& neonDriftAdaptive() {
  static std::atomic<bool> on {true};
  return on;
}
static constexpr double kNeonCpuBudgetMs = 40.0;
static constexpr int kNeonCpuFloor = 96;

static int neonDriftAcross(const std::string& cueId, int detail, double lastMs, bool update) {
  static std::mutex mutex;
  static std::unordered_map<std::string, int> across;
  std::lock_guard<std::mutex> lock(mutex);
  const int top = deckboy::neondrift::rasterAcross(detail);
  auto it = across.find(cueId);
  int now = it == across.end() ? top : std::min(it->second, top);
  if (update && lastMs > 0.0) {
    // The work goes with the raster's area, so its width with the root.
    const double want = now * std::sqrt(kNeonCpuBudgetMs / lastMs);
    const double eased = lastMs > kNeonCpuBudgetMs ? want : now + (want - now) * 0.25;
    now = std::clamp(static_cast<int>(std::lround(eased)), kNeonCpuFloor, top);
    across[cueId] = now;
  }
  return now;
}

void MediaEngine::setNeonDriftAdaptive(bool on) { neonDriftAdaptive().store(on); }

void buildNeonDrift(DecodedFrame& frame, double animTime, const NeonDriftSettings& set, const std::string& cueId) {
  const int W = frame.width, H = frame.height;
  if (W <= 0 || H <= 0) return;
  frame.format = FramePixelFormat::RGBA32;
  frame.pixels.resize(static_cast<std::size_t>(W) * static_cast<std::size_t>(H) * 4u);
  const deckboy::neondrift::State st = neonDriftStateAt(cueId, animTime, set);
  const deckboy::neondrift::Controls c = neonDriftControls(set, cueId);
  const NeonMoment own = neonDriftMoment(set, animTime, false);
  static thread_local std::vector<float> scratch;
  const bool adapt = neonDriftAdaptive().load();
  const int across = adapt ? neonDriftAcross(cueId, c.detail, 0.0, false) : 0;
  const auto started = std::chrono::steady_clock::now();
  deckboy::neondrift::renderAt(st, c, W, H, frame.pixels.data(),
                               [](int height, int width, auto&& fn) {
                                 deckboy::effects::detail::parallelRows(height, width, fn);
                               },
                               &scratch, &own.view, across);
  if (adapt) {
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
    neonDriftAcross(cueId, c.detail, ms, true);
  }
}

// planNeonDriftSource - one moment of Neon Drift for the card (gpu_effects.hlsl
// neonMain): the CPU reads the cue's clock and works out the frame's numbers
// (neondrift::sceneFor, the code the CPU picture runs); the card marches every
// pixel. Native retains the legacy >1200-row cap; Detail uses the existing
// internal raster, with scene aspect held independently of integer rounding.
static bool planNeonDriftSource(const Cue& cue, double animTime, int width, int height,
                                deckboy::gpu::SourcePlan& plan) {
  const auto raster = deckboy::neondrift::gpuRasterFor(width, height, cue.neonDrift.detail,
                                                      cue.neonDrift.nativeRaster);
  width = raster.w;
  height = raster.h;
  static std::atomic<std::uint64_t> moments {0};
  const deckboy::neondrift::State st = neonDriftStateAt(cue.id, animTime, cue.neonDrift);
  const deckboy::neondrift::Controls c = neonDriftControls(cue.neonDrift, cue.id);
  const NeonMoment own = neonDriftMoment(cue.neonDrift, animTime, true);
  const deckboy::neondrift::Scene scene = deckboy::neondrift::sceneFor(st, c, raster.sceneW, raster.sceneH, &own.view);
  plan = deckboy::gpu::SourcePlan {};
  plan.kind = deckboy::gpu::SourcePlan::NeonDrift;
  plan.width = width;
  plan.height = height;
  // Nothing traced: the runner's buffers stay a token size, or as big as the
  // operator's own need (four words, or four floats, an element), in rows of
  // 512 so a picture of another size seldom makes them again.
  plan.srcW = 2;
  plan.srcH = 2;
  const std::size_t need = std::max(own.words ? own.words->size() : 0u, own.floats ? own.floats->size() : 0u);
  if (need > 0) {
    const std::size_t elements = (need + 3) / 4;
    plan.srcW = 512;
    plan.srcH = static_cast<int>(std::max<std::size_t>(1, ((elements + 511) / 512 + 15) / 16 * 16));
  }
  plan.neonWords = own.words;
  plan.neonFloats = own.floats;
  plan.neonWordsKey = own.wordsKey;
  plan.neonFloatsKey = own.floatsKey;
  plan.moment = ++moments;
  plan.seed = scene.F.seed;
  deckboy::neondrift::packForCard(scene, c.detail, plan.tab);
  return true;
}
