// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

#include "core/media_encode_run.hpp"

#include <array>
#include <chrono>
#include <fstream>
#include <iterator>
#include <mutex>
#include <sstream>
#include <thread>

#include "core/fs.hpp"
#include "core/io_utils.hpp"
#include "core/subprocess.hpp"

namespace fs = dbfs;

namespace deckboy::encode {
namespace {

using Clock = std::chrono::steady_clock;
double since(Clock::time_point t) { return std::chrono::duration<double>(Clock::now() - t).count(); }

bool stopped(const Cancel& cancel) { return cancel && cancel->load(); }

std::string readFile(const fs::path& path) {
  std::ifstream in(path, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

// A command's stdout, whole: small pictures and short stretches of sound.
std::vector<std::uint8_t> bytesOf(const std::vector<std::string>& args, const Cancel& cancel) {
  std::vector<std::uint8_t> out;
  ChildProcess proc;
  SpawnOptions options = SpawnOptions::pipedStdout();
  options.background = true;
  if (!spawnProcess(proc, args, options)) return out;
  std::array<std::uint8_t, 65536> chunk {};
  while (true) {
    if (stopped(cancel)) {
      proc.stop();
      return {};
    }
    const int n = readSome(proc.readFd, chunk.data(), chunk.size());
    if (n <= 0) break;
    out.insert(out.end(), chunk.begin(), chunk.begin() + n);
  }
  proc.finish(15000);
  return out;
}

// One ffmpeg to its end, its progress on stdout and its complaints in a file.
// True only when it ended by itself and said it was happy. `show` is set while a
// deck plays: the encoder then keeps to half of the processor.
bool runEncoder(std::vector<std::string> args, double totalSeconds, const std::string& logPath, const Progress& progress,
                const Cancel& cancel, const Cancel& show) {
  args.insert(args.begin() + 1, {"-hide_banner", "-loglevel", "error", "-progress", "pipe:1"});
  SpawnOptions options = SpawnOptions::pipedStdout();
  options.stderrMode = StdioMode::File;
  options.stderrPath = logPath;
  options.background = true;
  ChildProcess proc;
  if (!spawnProcess(proc, args, options)) {
    std::ofstream(fs::path(logPath)) << "ffmpeg could not be started\n";
    return false;
  }
  std::string pending;
  std::array<char, 4096> chunk {};
  bool roomMade = false;
  while (true) {
    if (stopped(cancel)) {
      proc.stop();
      return false;
    }
    // ffmpeg reports twice a second, so a TAKE is noticed within that.
    if (const bool live = stopped(show); live || roomMade) {
      proc.makeRoom(live);
      roomMade = live;
    }
    const int n = readSome(proc.readFd, chunk.data(), chunk.size());
    if (n <= 0) break;   // it has ended, or is about to
    pending.append(chunk.data(), static_cast<std::size_t>(n));
    std::size_t nl;
    while ((nl = pending.find('\n')) != std::string::npos) {
      const std::string line = pending.substr(0, nl);
      pending.erase(0, nl + 1);
      if (totalSeconds <= 0.0 || !progress || line.rfind("out_time_us=", 0) != 0) continue;
      const double us = deckboy::core::utils::finiteAtofD(line.c_str() + 12);
      if (us >= 0.0) progress->store(std::clamp(us / 1000000.0 / totalSeconds, 0.0, 0.995));
    }
  }
  return proc.finish(60000);
}

// A MOSH NEEDS A KEYFRAME AT EVERY CUT. Playback withholds keyframes, so a
// cut smears only where the moshable copy HAS one -- and the encoders' own
// scene detection keeps one at some cuts and codes the rest as frames that
// repair themselves: 6 of the 11 cuts on the Datamosh lesson's reel smeared,
// the other 5 cut clean (James 2026-11-15: "the moshing in v2 is
// inconsistent. this is meant to be a showcase"). So the cuts are found
// first, and the encode puts a keyframe on each.
//
// A cut is a frame whose scene-change score (ffmpeg's select filter: how far
// the picture is from the one before, 0 to 1) is over 0.20, at least 0.15 s
// after the last. Measured on both lesson reels: every hard cut scored 0.21
// to 0.87; the only other frames over 0.20 were a cut's second frame, which
// the spacing drops. Run 160 px wide, so it costs about one decode.
// Returns "t1,t2,..." in seconds for -force_key_frames; empty when there are
// none, ffmpeg cannot run, or the job is cancelled.
std::string findHardCuts(const std::string& src, const Cancel& cancel, const Cancel& show) {
  std::vector<std::string> args {"ffmpeg", "-nostdin", "-hide_banner", "-loglevel", "error", "-i", src,
                                 "-an", "-sn", "-dn",
                                 "-vf", "scale=160:-2,select=gt(scene\\,0.20),metadata=print:file=-",
                                 "-f", "null", "-"};
  ChildProcess proc;
  SpawnOptions options = SpawnOptions::pipedStdout();
  options.background = true;
  if (!spawnProcess(proc, args, options)) return {};
  proc.makeRoom(stopped(show));
  std::string cuts, pending;
  std::array<char, 4096> chunk {};
  double last = -1.0;
  int count = 0;
  while (true) {
    if (cancel->load()) {
      proc.stop();
      return {};
    }
    const int n = readSome(proc.readFd, chunk.data(), chunk.size());
    if (n <= 0) break;
    pending.append(chunk.data(), static_cast<std::size_t>(n));
    std::size_t nl;
    while ((nl = pending.find('\n')) != std::string::npos) {
      const std::string line = pending.substr(0, nl);
      pending.erase(0, nl + 1);
      const std::size_t at = line.find("pts_time:");
      if (line.rfind("frame:", 0) != 0 || at == std::string::npos) continue;
      const double t = deckboy::core::utils::finiteAtofD(line.c_str() + at + 9);
      // Not the opening frame (a keyframe anyway), not a cut's second
      // frame, and a ceiling so the command line stays well inside 32 KB.
      if (t < 0.05 || (last >= 0.0 && t - last < 0.15) || count >= 2000) continue;
      // -force_key_frames keys the first frame AT OR AFTER the time, so the
      // time goes in a millisecond early: "%.3f" rounded 11.416667 up to
      // 11.417 and keyed the frame after the cut, which then did not smear.
      char buf[32];
      std::snprintf(buf, sizeof(buf), "%.4f", std::max(0.0, t - 0.001));
      if (!cuts.empty()) cuts += ',';
      cuts += buf;
      last = t;
      ++count;
    }
  }
  proc.stop();
  return cuts;
}

// Does this computer encode through VAAPI? The way in to an AMD card on Linux,
// where ffmpeg has no AMF, and to an Intel one whose Quick Sync runtime is not
// installed. Recordings do not use it (their frames would need an upload of
// their own), so it is asked here and not in ffmpegHardwareEncoder.
std::string vaapiEncoder(bool hevc, const std::string& device) {
#if defined(__linux__)
  std::error_code ec;
  if (!fs::exists(device, ec)) return {};
  const std::string name = hevc ? "hevc_vaapi" : "h264_vaapi";
  std::vector<std::string> args {"ffmpeg", "-hide_banner", "-nostdin", "-v", "error", "-vaapi_device", device, "-f", "lavfi",
                                 "-i", "color=c=black:s=256x144:r=25", "-frames:v", "1", "-vf",
                                 hevc ? "format=p010le,hwupload" : "format=nv12,hwupload", "-c:v", name, "-f", "null", "-"};
  if (runCaptured(args, kToolQuestionTimeoutMs).ok()) return name;
#else
  (void) hevc;
  (void) device;
#endif
  return {};
}

std::string waitForCard(HardwareCodec codec) {
  for (int i = 0; i < 900; ++i) {   // three candidates of 15 s each at the very worst, twice over
    const HardwareEncoderAnswer answer = ffmpegHardwareEncoder(codec);
    if (answer.ready) return answer.name;
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
  }
  return {};
}

// How loud a stretch of the first sound track is, 0..1.
double loudness(const std::string& path, double at, const Cancel& cancel) {
  const auto raw = bytesOf({"ffmpeg", "-nostdin", "-v", "error", "-ss", number(std::max(0.0, at)), "-i", path, "-t", "0.5",
                            "-vn", "-map", "0:a:0", "-ac", "1", "-ar", "8000", "-f", "s16le", "-"}, cancel);
  double sum = 0.0;
  const std::size_t n = raw.size() / 2;
  for (std::size_t i = 0; i < n; ++i) {
    const double v = static_cast<std::int16_t>(raw[i * 2] | (raw[i * 2 + 1] << 8)) / 32768.0;
    sum += v * v;
  }
  return n ? std::sqrt(sum / static_cast<double>(n)) : 0.0;
}

// The picture and the sound of the result against the original's, at five
// moments. Only what decodes can be compared, so this also finds a file that
// lists its frames and cannot show them.
Check compareWithOriginal(const EncodeJob& job, const Plan& plan, const Facts& source, const Facts& made,
                          const std::string& file, const Cancel& cancel) {
  const std::array<double, 5> moments {0.03, 0.27, 0.5, 0.73, 0.95};
  if (plan.video) {
    std::string filter = plan.filter;
    if (const std::size_t palette = filter.find(",split[a][b]"); palette != std::string::npos) filter.resize(palette);
    std::vector<double> distances;
    for (const double m : moments) {
      if (stopped(cancel)) break;
      const double at = plan.seconds * m;
      const auto was = bytesOf(pictureCommand(job.source, at, filter, decoderFor(source)), cancel);
      if (was.empty()) continue;   // the original does not decode there either
      const auto is = bytesOf(pictureCommand(file, at, "", "", made.rgb() ? "" : readMatrix(made)), cancel);
      distances.push_back(pictureDistance(was, is));
    }
    const Check pictures = checkPictures(distances);
    if (!pictures.ok) return pictures;
  }
  if (plan.soundTracks > 0) {
    int loud = 0, lost = 0;
    for (const double m : moments) {
      if (stopped(cancel)) break;
      const double at = plan.soundSeconds * m;
      if (loudness(job.source, at, cancel) < 0.003) continue;   // -50 dB: too quiet to say anything
      ++loud;
      if (loudness(file, at, cancel) < 0.0003) ++lost;
    }
    if (loud > 0 && lost == loud) {
      Check c;
      c.problem = phrase("the sound is missing");
      return c;
    }
  }
  Check c;
  c.ok = true;
  return c;
}

std::string gigabytes(std::uint64_t bytes) {
  return bytes >= 10000000000ull ? std::to_string(bytes / 1000000000ull) + " GB"
         : bytes >= 1000000000ull ? number(static_cast<double>(bytes) / 1e9, 1) + " GB"
                                  : std::to_string(std::max<std::uint64_t>(1, bytes / 1000000ull)) + " MB";
}

// The clip as the desk shows it, for the eye: HDR made SDR, nothing else.
std::string shownFilter(const Facts& f, const std::string& table) {
  if (!f.hdr() || table.empty()) return {};
  return std::string("scale=in_range=") + (f.fullRange ? "full" : "limited") + ":in_color_matrix=bt2020:out_range=full," +
         "format=gbrp16le,lut3d=file=" + filterPath(table) + ":interp=tetrahedral";
}

Still stillOf(const std::string& path, const Facts& f, double at, const std::string& table, bool detail, int maxW, int maxH,
              const Cancel& cancel, const Facts* like = nullptr) {
  Still s;
  if (f.width <= 0 || f.height <= 0) return s;
  std::string filter = shownFilter(f, table);
  if (!filter.empty()) filter += ',';
  const std::string matrix = f.rgb() || f.hdr() ? std::string() : ":in_color_matrix=" + readMatrix(f);
  if (detail && f.squarePixels) {
    // The middle of the original at its own pixels, and of a copy that is a
    // different size the same part, brought to the same size: side by side
    // they have to show one thing.
    const bool same = like && like->width > 0 && std::abs(like->width * static_cast<double>(f.height) / (like->height * static_cast<double>(f.width)) - 1.0) < 0.02;
    const Facts& of = same ? *like : f;
    s.width = std::min(maxW, of.width);
    s.height = std::min(maxH, of.height);
    const int cropW = std::clamp(static_cast<int>(std::lround(s.width * static_cast<double>(f.width) / of.width)), 1, f.width);
    const int cropH = std::clamp(static_cast<int>(std::lround(s.height * static_cast<double>(f.height) / of.height)), 1, f.height);
    filter += "crop=" + std::to_string(cropW) + ":" + std::to_string(cropH) + ",scale=" + std::to_string(s.width) + ":" +
              std::to_string(s.height) + ":out_range=full" + matrix;
  } else {
    const double k = std::min({1.0, static_cast<double>(maxW) / f.width, static_cast<double>(maxH) / f.height});
    s.width = std::max(1, static_cast<int>(std::lround(f.width * k)));
    s.height = std::max(1, static_cast<int>(std::lround(f.height * k)));
    filter += "scale=" + std::to_string(s.width) + ":" + std::to_string(s.height) + ":flags=area:out_range=full" + matrix;
  }
  std::vector<std::string> args {"ffmpeg", "-nostdin", "-v", "error"};
  if (!decoderFor(f).empty()) args.insert(args.end(), {"-c:v", decoderFor(f)});
  args.insert(args.end(), {"-ss", number(std::max(0.0, at)), "-i", path, "-an", "-sn", "-dn", "-map", "0:v:0", "-frames:v", "1",
                           "-vf", filter + ",format=rgba", "-f", "rawvideo", "-"});
  s.rgba = bytesOf(args, cancel);
  if (s.rgba.size() != static_cast<std::size_t>(s.width) * static_cast<std::size_t>(s.height) * 4) return Still {};
  return s;
}

void removeQuietly(const fs::path& path) {
  std::error_code ec;
  fs::remove_all(path, ec);
}

}  // namespace

Facts probeFacts(const std::string& path, bool countPackets) {
  const auto text = readAllText(probeCommand(path, countPackets), countPackets ? 0 : 60000);
  return text ? factsFromProbe(*text) : Facts {};
}

Machine thisMachine() {
  static std::mutex mutex;
  static bool asked = false;
  static Machine machine;
  std::lock_guard<std::mutex> lock(mutex);
  if (!asked) {
    machine.logicalCpus = std::thread::hardware_concurrency();
    machine.h264Card = waitForCard(HardwareCodec::H264);
    machine.hevcCard = waitForCard(HardwareCodec::Hevc10);
    if (machine.h264Card.empty()) machine.h264Card = vaapiEncoder(false, machine.vaapiDevice);
    if (machine.hevcCard.empty()) machine.hevcCard = vaapiEncoder(true, machine.vaapiDevice);
    asked = true;
  }
  machine.encoders = ffmpegEncoderList()->names;
  return machine;
}

std::string hdrTable(const Facts& facts, const std::string& stateDir) {
  if (!facts.hdr()) return {};
  static std::mutex mutex;
  std::lock_guard<std::mutex> lock(mutex);
  const bool hlg = facts.transfer == "arib-std-b67";
  std::error_code ec;
  const fs::path dir = fs::path(stateDir) / "encoder";
  fs::create_directories(dir, ec);
  // The number in the name goes up when the arithmetic changes.
  const fs::path file = dir / (hlg ? "hlg-to-sdr-1.cube" : "pq-to-sdr-1.cube");
  if (fs::exists(file, ec) && fs::file_size(file, ec) > 1000000) return file.string();
  const fs::path part = dir / (hlg ? "hlg.part" : "pq.part");
  {
    std::ofstream out(part, std::ios::binary | std::ios::trunc);
    out << hdrCube(hlg ? hdr::Transfer::Hlg : hdr::Transfer::Pq);
    out.close();
    if (!out) return {};
  }
  fs::rename(part, file, ec);
  return ec ? std::string() : file.string();
}

double playbackSpeed(const std::string& path, double clipSeconds, const Cancel& cancel) {
  // Three seconds of it. A shorter one goes round until that is reached: with
  // one second the decoder is still filling its threads, and everything looks slow.
  const double each = 3.0;
  const double start = clipSeconds > each ? (clipSeconds - each) * 0.4 : 0.0;
  const int again = clipSeconds > 0.0 && clipSeconds < each ? static_cast<int>(std::ceil(each / std::max(0.04, clipSeconds))) : 0;
  auto timed = [&](double seconds) {
    const auto began = Clock::now();
    ChildProcess proc;
    if (!spawnPipeProcess(proc, {"ffmpeg", "-nostdin", "-v", "error", "-hwaccel", "auto", "-stream_loop", std::to_string(again), "-ss", number(start), "-t",
                                 number(seconds), "-i", path, "-an", "-sn", "-dn", "-map", "0:v:0", "-f", "null", "-"})) {
      return -1.0;
    }
    // At a playing clip's own priority, not an encode's: behind everything else
    // on a busy desk it would come out several times slower than it plays.
    std::array<char, 512> chunk {};
    while (readSome(proc.readFd, chunk.data(), chunk.size()) > 0) {
      if (stopped(cancel)) {
        proc.stop();
        return -1.0;
      }
    }
    return proc.finish(15000) ? since(began) : -1.0;
  };
  // Opening the file and starting the video chip cost the same either way, so
  // a very short run is taken off a longer one.
  const double shortRun = timed(0.1);
  if (shortRun < 0.0 || stopped(cancel)) return 0.0;
  auto speed = [&]() {
    const double longRun = timed(each);
    return longRun < 0.0 || stopped(cancel) ? 0.0 : (each - 0.1) / std::max(0.01, longRun - shortRun);
  };
  // Whatever else the computer does only ever makes a run slower, so a slow one
  // gets a second chance, and the better of the two is the clip's.
  const double first = speed();
  return first > 0.0 && first < kSmoothSpeed ? std::max(first, speed()) : first;
}

// ── Samples: a stretch of the clip made with the very same command ──

namespace {

struct Samples {
  const std::string& source;
  const Facts& facts;
  const Machine& machine;
  fs::path dir;
  std::string mark;
  const Cancel& cancel;
  const Cancel& show;      // set while a deck plays
  std::string encoder;     // the one that worked the first time
  Phrase problem;

  struct Made { bool ok = false; double seconds = 0.0, took = 0.0, bytes = 0.0; Plan plan; fs::path file; };

  Made make(const Settings& settings, const Range& stretch) {
    Made m;
    std::error_code ec;
    m.plan = planEncode(facts, settings, machine, source, "OUT", stretch);
    m.seconds = stretch.seconds;
    m.file = m.plan.sequence ? dir / ("try-" + mark) : dir / ("try-" + mark + "." + m.plan.extension);
    const fs::path log = dir / ("try-" + mark + ".log");
    for (const Attempt& attempt : m.plan.attempts) {
      if (!encoder.empty() && attempt.encoder != encoder) continue;
      if (m.plan.sequence) fs::create_directories(m.file, ec);
      std::vector<std::string> args = attempt.args;
      args.back() = m.plan.sequence ? (m.file / "f_%05d.png").string() : m.file.string();
      const auto began = Clock::now();
      m.ok = runEncoder(args, 0.0, log.string(), nullptr, cancel, show);
      if (stopped(cancel)) break;
      if (m.ok) {
        encoder = attempt.encoder;
        m.took = std::max(0.01, since(began) - 0.12);   // ffmpeg's own start, paid once and not a frame
        break;
      }
      problem = failureReason(readFile(log));
    }
    fs::remove(log, ec);
    if (!m.ok) return m;
    problem = Phrase {};
    if (m.plan.sequence) {
      for (fs::directory_iterator it(m.file, ec), end; !ec && it != end; it.increment(ec)) {
        m.bytes += static_cast<double>(fs::file_size(it->path(), ec));
      }
    } else {
      m.bytes = static_cast<double>(fs::file_size(m.file, ec));
    }
    return m;
  }
};

// What else the desk is doing.
struct Desk { const Cancel& busy; const Cancel& crowded; };

// The speed, or 0 when a deck played meanwhile: beside a running show every
// clip is slow, and a picture must not be made smaller for that. Right after an
// import the sound of every new clip is being read: that passes, so it is
// waited for (a clip that plays at 1.6x came out at 0.7x beside it).
double quietSpeed(const std::string& path, double seconds, const Desk& desk, const Cancel& cancel) {
  const Cancel& busy = desk.busy;
  const auto asked = Clock::now();
  while (stopped(desk.crowded) && !stopped(busy) && !stopped(cancel) && since(asked) < 30.0) {
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
  }
  if (stopped(busy)) return 0.0;
  const double speed = playbackSpeed(path, seconds, cancel);
  return stopped(busy) ? 0.0 : speed;
}

// PLAY SMOOTHLY, KEPT: makes the stretch, times it on this computer, and goes
// on to the next easier copy until one is smooth or none is left. The
// last one made is still on the drive.
struct Settled { Settings settings; Samples::Made made; double plays = 0.0; };
Settled settle(Samples& samples, const Settings& asked, const Range& stretch, double playsNow, const Desk& desk,
               const std::function<void(const Settled&, bool)>& tried = {}) {
  Settled s;
  s.settings = asked;
  // The same codec at the same size plays like the original: when that is far
  // from smooth there is no need to spend a slow encode on finding it out.
  if (playsNow > 0.0 && playsNow < kSmoothSpeed * 0.7) {
    const Plan same = planEncode(samples.facts, asked, samples.machine, samples.source, "OUT", stretch);
    const std::string codec = same.formatId == "h265" ? "hevc" : same.formatId;
    if (codec == samples.facts.codec && same.bits >= samples.facts.bits && same.width >= samples.facts.width) {
      s.settings = easier(samples.facts, asked, asked, same, playsNow).value_or(asked);
    }
  }
  for (int step = 0; step < 6 && !stopped(samples.cancel); ++step) {
    s.made = samples.make(s.settings, stretch);
    if (!s.made.ok || !mustPlayHere(asked) || !s.made.plan.video) return s;
    s.plays = quietSpeed(s.made.file.string(), stretch.seconds, desk, samples.cancel);
    const auto next = easier(samples.facts, asked, s.settings, s.made.plan, s.plays);
    if (tried) tried(s, next.has_value());
    if (!next || stopped(samples.cancel)) return s;
    removeQuietly(s.made.file);
    s.settings = *next;
    samples.encoder.clear();   // another format, another encoder
  }
  return s;
}

// What settling changed, for the operator.
void addSettledNotes(Plan& plan, const Settings& asked, const Settings& settled, double plays) {
  if (settled.depth == Depth::Eight && asked.depth != Depth::Eight) {
    plan.notes.insert(plan.notes.begin(), phrase("This format is 8-bit: smooth gradients may show steps."));
  }
  if (settled.width > 0 && asked.width <= 0) plan.notes.insert(plan.notes.begin(), phrase("Made smaller, so this computer plays it smoothly."));
  if (plays > 0.0 && plays < kSmoothSpeed) plan.notes.insert(plan.notes.begin(), phrase("Still slow here: pick a smaller size."));
}

fs::path workFolder(const std::string& stateDir) {
  std::error_code ec;
  const fs::path dir = fs::path(stateDir) / "encoder";
  fs::create_directories(dir, ec);
  return dir;
}

std::string clockMark() { return std::to_string(Clock::now().time_since_epoch().count() % 100000000000ll); }

// One second of a big picture says as much as two of a small one, and costs more.
double stretchSeconds(const Plan& plan) { return plan.width * static_cast<double>(plan.height) > 3000000.0 ? 1.0 : 1.5; }

}  // namespace

EncodeResult encodeMedia(const EncodeJob& job, const Progress& progress, const Cancel& cancel) {
  EncodeResult r;
  const auto began = Clock::now();
  auto fail = [&r, &cancel](Phrase why) {
    r.cancelled = stopped(cancel);
    r.reason = r.cancelled ? Phrase {} : std::move(why);
    return r;
  };
  std::error_code ec;
  if (!fs::exists(fs::path(job.source), ec)) return fail(phrase("the clip is not there any more"));
  r.source = probeFacts(job.source);
  Machine machine = thisMachine();
  machine.showLive = stopped(job.busy);
  machine.lutFile = hdrTable(r.source, job.stateDir);

  const fs::path outDir(job.outputDir);
  fs::create_directories(outDir, ec);
  if (ec || !fs::is_directory(outDir, ec)) return fail(phrase("the folder cannot be written to"));
  // ONE PART-FILE A JOB, named by the clock: two copies of a clip in the queue,
  // or one left by a desk that lost its power, never share one.
  const std::string mark = std::to_string(std::chrono::system_clock::now().time_since_epoch().count() % 100000000000ll);
  const std::string partStem = ".deckboy-" + mark;
  Settings settings = job.settledOn.value_or(job.settings);
  r.plays = job.plays;
  if (!job.settledOn && mustPlayHere(settings) && r.source.video && !stopped(job.busy)) {
    // No trial has been here: a short stretch from the middle is timed first.
    const Plan whole = planEncode(r.source, settings, machine, job.source, "OUT");
    if (whole.problem.empty()) {
      if (progress) progress->store(-1.0);
      const double each = std::min(whole.seconds, stretchSeconds(whole));
      Samples samples {job.source, r.source, machine, workFolder(job.stateDir), "job-" + clockMark(), cancel, job.busy, {}, {}};
      const Settled s = settle(samples, settings, {std::max(0.0, (whole.seconds - each) * 0.5), each},
                               quietSpeed(job.source, r.source.seconds, {job.busy, job.crowded}, cancel), {job.busy, job.crowded});
      removeQuietly(s.made.file);
      if (stopped(cancel)) return fail({});
      settings = s.settings;
      r.plays = s.plays;
    }
  }
  r.plan = planEncode(r.source, settings, machine, job.source, "OUT");
  if (!r.plan.problem.empty()) return fail(r.plan.problem);
  addSettledNotes(r.plan, job.settings, settings, r.plays);
  const Plan& plan = r.plan;

  // ROOM ON THE DRIVE, before an hour is spent finding out. A measured size is
  // held to; a guessed one only stops what is plainly hopeless.
  const auto space = fs::space(outDir, ec);
  const std::uint64_t needs = job.measuredBytes ? job.measuredBytes + job.measuredBytes / 20 : plan.estimatedBytes / 2;
  if (!ec && needs > space.available) {
    return fail(phrase("the drive has {1} free, and this needs about {2}",
                       {gigabytes(space.available), gigabytes(job.measuredBytes ? job.measuredBytes : plan.estimatedBytes)}));
  }

  const fs::path part = outDir / (plan.sequence ? partStem : partStem + "." + plan.extension);
  const std::string outName = plan.sequence ? (part / (job.stem + "_%05d.png")).string() : part.string();
  if (plan.sequence) fs::create_directories(part, ec);
  fs::path logDir = fs::path(job.stateDir) / "encoder";
  fs::create_directories(logDir, ec);
  const fs::path log = logDir / ("ffmpeg-" + mark + ".log");

  // A datamosh copy gets a keyframe on every hard cut. The periodic ones stay,
  // so a clip with no cuts still moshes.
  std::string cuts;
  if (formatIsMosh(plan.formatId)) {
    cuts = findHardCuts(job.source, cancel, job.busy);
    if (stopped(cancel)) return fail({});
  }

  Phrase why;
  bool made = false;
  for (const Attempt& attempt : plan.attempts) {
    if (progress) progress->store(-1.0);
    std::vector<std::string> args = attempt.args;
    args.back() = outName;
    if (!cuts.empty()) args.insert(args.end() - 1, {"-force_key_frames", cuts});
    made = runEncoder(args, plan.seconds, log.string(), progress, cancel, job.busy);
    if (stopped(cancel)) break;
    if (made) {
      // THE FILE ITSELF, read back.
      Check check;
      if (plan.sequence) {
        long long count = 0;
        fs::path middle;
        for (fs::directory_iterator it(part, ec), end; !ec && it != end; it.increment(ec)) {
          if (it->path().extension() == ".png") ++count;
        }
        check.ok = count > 0 && (plan.frames <= 0 || std::llabs(count - plan.frames) <= std::max<long long>(3, plan.frames / 200));
        if (!check.ok) {
          check.problem = phrase("it has {1} frames, and {2} were expected", {std::to_string(count), std::to_string(plan.frames)});
        }
        r.made = r.source;
      } else {
        r.made = probeFacts(part.string(), true);
        check = checkResult(plan, r.made);
        if (check.ok) check = compareWithOriginal(job, plan, r.source, r.made, part.string(), cancel);
      }
      if (stopped(cancel)) break;
      if (check.ok) {
        r.encoder = attempt.encoder;
        break;
      }
      made = false;
      why = check.problem;
      r.thrownAway = true;
    } else {
      why = failureReason(readFile(log));
      r.thrownAway = false;
    }
    if (attempt.card) r.cardRefused = true;
    if (plan.sequence) {
      removeQuietly(part);
      fs::create_directories(part, ec);
    }
  }
  fs::remove(log, ec);
  if (!made || stopped(cancel)) {
    removeQuietly(part);
    return fail(why);
  }

  // A NAME NOBODY HAS, decided now and not when the job was queued.
  {
    static std::mutex naming;
    std::lock_guard<std::mutex> lock(naming);
    const std::string name = freeName(job.stem, plan.sequence ? std::string() : plan.extension, [&outDir](const std::string& n) {
      std::error_code e;
      return fs::exists(outDir / n, e);
    });
    const fs::path dest = outDir / name;
    fs::rename(part, dest, ec);
    if (ec) {
      removeQuietly(part);
      return fail(phrase("the folder cannot be written to"));
    }
    r.dest = dest.string();
  }
  if (plan.sequence) {
    for (fs::directory_iterator it(fs::path(r.dest), ec), end; !ec && it != end; it.increment(ec)) {
      std::error_code e;
      r.bytes += fs::file_size(it->path(), e);
    }
  } else {
    r.bytes = fs::file_size(fs::path(r.dest), ec);
  }
  r.tookSeconds = since(began);
  r.ok = true;
  if (progress) progress->store(1.0);
  return r;
}

Trial tryEncode(const TrialAsk& ask, const Cancel& cancel, const TrialSoFar& soFar) {
  Trial t;
  const std::string& source = ask.source;
  t.source = probeFacts(source);
  t.settled = ask.settings;
  if (stopped(cancel)) return t;
  Machine machine = thisMachine();
  machine.lutFile = hdrTable(t.source, ask.stateDir);
  t.plan = planEncode(t.source, ask.settings, machine, source, "OUT");
  if (!t.plan.problem.empty()) {
    t.problem = t.plan.problem;
    t.done = true;
    return t;
  }
  const double length = t.plan.seconds;
  // THREE SHORT STRETCHES, the first one where the operator is looking: one
  // place in a clip says little about its size. A short clip is tried whole.
  std::vector<Range> stretches;
  const double look = std::clamp(ask.at, 0.0, 1.0) * length;
  const double each = stretchSeconds(t.plan);
  if (length <= each * 3.0) {
    stretches.push_back({0.0, length});
  } else {
    stretches.push_back({std::clamp(look, 0.0, length - each), each});
    for (const double m : {0.12, 0.62}) stretches.push_back({m * (length - each), each});
  }
  const Range& first = stretches.front();
  const double inside = std::clamp(look - first.start, 0.0, std::max(0.0, first.seconds - 0.1));
  auto still = [&](const std::string& path, const Facts& facts, double at) {
    return stillOf(path, facts, at, machine.lutFile, ask.detail, ask.maxWidth, ask.maxHeight, cancel, &t.source);
  };
  t.playsNow = ask.playsNow;
  if (t.source.video) t.before = still(source, t.source, first.start + inside);
  if (soFar && !stopped(cancel)) soFar(t);
  if (ask.onlyBefore) return t;
  if (t.playsNow <= 0.0 && mustPlayHere(ask.settings) && t.source.video) {
    t.playsNow = quietSpeed(source, t.source.seconds, {ask.busy, ask.crowded}, cancel);
  }

  Samples samples {source, t.source, machine, workFolder(ask.stateDir), clockMark(), cancel, ask.busy, {}, {}};
  double seconds = 0.0, took = 0.0, bytes = 0.0;
  auto count = [&](const Samples::Made& made) {
    seconds += made.seconds;
    took += made.took;
    bytes += made.bytes;
    t.bytes = static_cast<std::uint64_t>(bytes / seconds * length);
    // The check afterwards reads the file back: about a tenth again.
    t.encodeSeconds = took / seconds * length * 1.1 + 1.0;
  };
  // Each copy that is tried shows while the next one is made.
  auto show = [&](const Settled& s, bool more) {
    t.settled = s.settings;
    t.playsAfter = more ? 0.0 : s.plays;   // the one that is settled on has a figure
    t.encoder = samples.encoder;
    t.plan = planEncode(t.source, s.settings, machine, source, "OUT");
    addSettledNotes(t.plan, ask.settings, s.settings, t.playsAfter);
    if (s.made.plan.video) {
      const std::string shown = s.made.plan.sequence ? (s.made.file / "f_00001.png").string() : s.made.file.string();
      t.after = still(shown, probeFacts(shown), s.made.plan.sequence ? 0.0 : inside);
    }
  };
  const Settled s = settle(samples, ask.settings, first, t.playsNow, {ask.busy, ask.crowded}, [&](const Settled& tried, bool more) {
    show(tried, more);
    if (soFar && !stopped(cancel)) soFar(t);
  });
  if (s.made.ok) {
    if (!mustPlayHere(ask.settings) || !s.made.plan.video) show(s, false);
    count(s.made);
    removeQuietly(s.made.file);
    if (soFar && !stopped(cancel)) soFar(t);
    for (std::size_t i = 1; i < stretches.size() && !stopped(cancel); ++i) {
      const Samples::Made made = samples.make(s.settings, stretches[i]);
      if (made.ok) count(made);
      removeQuietly(made.file);
      if (!made.ok) break;
    }
  }
  removeQuietly(s.made.file);
  t.problem = samples.problem;
  if (stopped(cancel)) return t;
  t.done = true;
  return t;
}

}  // namespace deckboy::encode
