// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
#pragma once
// Explicit OFF-AIR diagnostic. This measures video encode throughput with a
// defined synthetic source at the writer's codec, pixel format and rate. It
// is not an estimate of the whole show: no readback, audio, mux, disk/network,
// other simultaneous outputs, or concurrent programme rendering is measured.
#include "egress_codec_args.hpp"
#include "render_budget.hpp"
#include "subprocess.hpp"
#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <iomanip>
#include <limits>
#include <numeric>
#include <sstream>
#include <string_view>
#include <thread>

namespace deckboy::encode_preflight {
constexpr int kTrials = 2;
constexpr int kTrialTimeoutMs = 120000;
constexpr int kAutoProbeTimeoutMs = 50000;
enum class Mode { Record, Stream };
struct Rate {
  std::uint64_t num = 0, den = 1;
  double fps() const { return static_cast<double>(num) / static_cast<double>(den); }
  std::string token() const { return std::to_string(num) + (den == 1 ? "" : "/" + std::to_string(den)); }
};
struct Config {
  Mode mode = Mode::Record;
  std::string codec, encoder = "auto";
  int width = 0, height = 0, bitrateKbps = 0, seconds = 4, gopSeconds = 2;
  Rate rate;
  bool hdr() const { return codec == "hdr10" || codec == "hlg"; }
  bool mezzanine() const { return !egress_codec::usesBitrate(codec); }
  bool hardwareChoice() const { return !mezzanine() && (mode == Mode::Record || hdr()); }
  bool hevc() const { return codec == "hevc" || hdr(); }
  std::uint64_t frames() const { return (rate.num * static_cast<unsigned>(seconds) + rate.den - 1) / rate.den; }
};
inline bool uintValue(std::string_view token, std::uint64_t& out) {
  if (token.empty()) return false;
  auto r = std::from_chars(token.data(), token.data() + token.size(), out);
  return r.ec == std::errc{} && r.ptr == token.data() + token.size();
}
inline bool intRange(std::string_view token, int min, int max, int& out) {
  std::uint64_t n = 0;
  if (!uintValue(token, n) || n < static_cast<std::uint64_t>(min) || n > static_cast<std::uint64_t>(max)) return false;
  out = static_cast<int>(n);
  return true;
}
inline bool parseRate(std::string_view s, Rate& out) {
  Rate r;
  const auto slash = s.find('/'), dot = s.find('.');
  if (slash != std::string_view::npos) {
    if (dot != std::string_view::npos || !uintValue(s.substr(0, slash), r.num) ||
        !uintValue(s.substr(slash + 1), r.den) || r.num > 1000000000 || r.den > 1000000000 || r.den == 0) return false;
  } else if (dot != std::string_view::npos) {
    std::uint64_t integral = 0, fractional = 0;
    const auto frac = s.substr(dot + 1);
    if (frac.empty() || frac.size() > 6 || !uintValue(s.substr(0, dot), integral) || integral > 120 ||
        !uintValue(frac, fractional)) return false;
    for (std::size_t i = 0; i < frac.size(); ++i) r.den *= 10;
    r.num = integral * r.den + fractional;
  } else if (!uintValue(s, r.num) || r.num > 120) return false;
  if (r.fps() < 10 || r.fps() > 120) return false;
  const auto divisor = std::gcd(r.num, r.den);
  r.num /= divisor;
  r.den /= divisor;
  out = r;
  return true;
}
inline bool codecKnown(const std::string& c) {
  return c == "h264" || c == "hevc" || c == "hdr10" || c == "hlg" || c == "prores_proxy" || c == "prores_lt" ||
         c == "prores_422" || c == "prores_hq" || c == "prores_4444" || c == "dnxhr_lb" || c == "dnxhr_sq" ||
         c == "dnxhr_hq" || c == "dnxhr_hqx";
}
inline std::string cpuEncoder(const Config& c) {
  if (egress_codec::isProRes(c.codec)) return "prores_ks";
  if (egress_codec::isDnx(c.codec)) return "dnxhd";
  return c.hevc() ? "libx265" : "libx264";
}
inline bool encoderMatches(const Config& c, const std::string& name) {
  if (name == cpuEncoder(c)) return true;
  if (!c.hardwareChoice()) return false;
  const std::string prefix = c.hevc() ? "hevc" : "h264";
  return name == prefix + "_nvenc" || name == prefix + "_qsv" || name == prefix + "_amf" || name == prefix + "_videotoolbox";
}
inline bool parseConfig(const std::vector<std::string>& ops, Config& out, std::string& why) {
  if (ops.size() < 5 || ops.size() > 8) { why = "needs record|stream codec WxH fps kbps [encoder|auto] [seconds] [gopSeconds]"; return false; }
  Config c;
  if (ops[0] == "record") c.mode = Mode::Record;
  else if (ops[0] == "stream") c.mode = Mode::Stream;
  else { why = "mode is record or stream"; return false; }
  c.codec = ops[1];
  if (!codecKnown(c.codec) || (c.mode == Mode::Stream && c.codec != "h264" && !c.hdr())) {
    why = "codec does not match a supported recording/streaming profile";
    return false;
  }
  const auto x = ops[2].find_first_of("xX");
  if (x == std::string::npos || !intRange(std::string_view(ops[2]).substr(0, x), 64, 4096, c.width) ||
      !intRange(std::string_view(ops[2]).substr(x + 1), 64, 4096, c.height) || (c.width % 2) || (c.height % 2) ||
      static_cast<std::int64_t>(c.width) * c.height > 4096ll * 2160) {
    why = "raster needs even dimensions, 64-4096, at most 4096x2160 pixels"; return false;
  }
  if (!parseRate(ops[3], c.rate)) { why = "fps needs a finite decimal or rational in 10-120"; return false; }
  if (!intRange(ops[4], 500, 50000, c.bitrateKbps)) { why = "bitrate needs 500-50000 kbps"; return false; }
  if (ops.size() >= 6) c.encoder = ops[5];
  if (c.encoder != "auto" && !encoderMatches(c, c.encoder)) { why = "encoder does not match the selected egress profile"; return false; }
  if (ops.size() >= 7 && !intRange(ops[6], 4, 10, c.seconds)) { why = "trial duration needs 4-10 seconds"; return false; }
  if (ops.size() >= 8 && !intRange(ops[7], 1, 10, c.gopSeconds)) { why = "GOP needs 1-10 seconds"; return false; }
  out = std::move(c);
  why.clear();
  return true;
}
struct Selection { std::string encoder, reason; bool ready = false; };
inline Selection choose(const Config& c, const HardwareEncoderAnswer& hardware = {}) {
  if (c.encoder != "auto") return encoderMatches(c, c.encoder) ? Selection {c.encoder, "explicit", true}
                                                                : Selection {"", "encoder/profile mismatch", false};
  if (!c.hardwareChoice()) return {cpuEncoder(c), "profile uses CPU", true};
  if (!hardware.ready) return {"", "hardware probe not yet complete", false};
  if (hardware.name.empty()) return {cpuEncoder(c), "auto CPU (hardware probe empty or forced CPU)", true};
  if (!encoderMatches(c, hardware.name) || !egress_codec::isHardware(hardware.name)) return {"", "unknown hardware probe encoder", false};
  return {hardware.name, "auto hardware probe", true};
}
inline std::vector<std::string> argsFor(const Config& c, const Selection& selection) {
  if (!selection.ready || !encoderMatches(c, selection.encoder)) return {};
  const bool hdr = c.hdr(), stream = c.mode == Mode::Stream;
  const std::string hardware = egress_codec::isHardware(selection.encoder) ? selection.encoder : std::string();
  const std::string input = "testsrc2=size=" + std::to_string(c.width) + "x" + std::to_string(c.height) +
                            ":rate=" + c.rate.token() + ",format=" + (hdr ? "p010le" : "bgra");
  std::vector<std::string> args {"ffmpeg", "-hide_banner", "-nostdin", "-loglevel", "error", "-nostats", "-progress", "pipe:1",
                                 "-f", "lavfi", "-i", input, "-map", "0:v:0", "-an", "-frames:v", std::to_string(c.frames())};
  const auto codec = hdr ? egress_codec::hdrArgs(c.codec == "hlg", stream, hardware)
                   : stream ? egress_codec::sdrStreamArgs(false) : egress_codec::recordingArgs(c.codec, hardware);
  args.insert(args.end(), codec.begin(), codec.end());
  if (stream && (!hdr || hardware.empty())) args.insert(args.end(), {"-tune", "zerolatency"});
  if (hdr) args.insert(args.end(), {"-colorspace", "bt2020nc", "-color_primaries", "bt2020", "-color_trc",
                                   c.codec == "hlg" ? "arib-std-b67" : "smpte2084", "-color_range", "tv"});
  else args.insert(args.end(), {"-colorspace", "bt709", "-color_primaries", "bt709", "-color_trc", "bt709"});
  if (!c.mezzanine()) {
    const int gop = std::max(1, static_cast<int>(std::lround(c.rate.fps() * c.gopSeconds)));
    const auto kbps = std::to_string(c.bitrateKbps) + "k";
    args.insert(args.end(), {"-g", std::to_string(gop), "-b:v", kbps, "-maxrate", kbps,
                             "-bufsize", std::to_string(c.bitrateKbps * 2) + "k"});
  }
  args.insert(args.end(), {"-f", "null", "-"});
  return args;
}
inline std::string_view trim(std::string_view s) {
  while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r')) s.remove_prefix(1);
  while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.remove_suffix(1);
  return s;
}
struct Progress { std::uint64_t frames = 0, dup = 0, drop = 0; bool final = false; };
inline Progress finalProgress(const std::string& output) {
  // Do not accept a previously reported frame count in place of the final
  // stanza. FFmpeg's progress stream and its stderr are merged by runCaptured.
  Progress p;
  bool frame = false, dup = false, drop = false, invalid = false, ended = false;
  std::istringstream lines(output);
  std::string line;
  while (std::getline(lines, line)) {
    auto value = trim(line);
    const auto eq = value.find('=');
    if (eq == std::string_view::npos) continue;
    auto key = trim(value.substr(0, eq));
    value = trim(value.substr(eq + 1));
    if (ended && (key == "progress" || key == "frame" || key == "dup_frames" || key == "drop_frames")) return {};
    if (key == "frame") { if (frame || !uintValue(value, p.frames)) invalid = true; frame = true; }
    else if (key == "dup_frames") { if (dup || !uintValue(value, p.dup)) invalid = true; dup = true; }
    else if (key == "drop_frames") { if (drop || !uintValue(value, p.drop)) invalid = true; drop = true; }
    else if (key == "progress") {
      if (value == "continue") { p = {}; frame = dup = drop = invalid = false; }
      else if (value == "end") { ended = true; p.final = frame && dup && drop && !invalid; }
      else return {};
    }
  }
  return p;
}
struct Trial {
  std::uint64_t frames = 0;
  double milliseconds = 0;
  bool complete = false;
  std::string reason;
};
inline Trial trialFrom(const ProcessCapture& p, std::uint64_t requested, double elapsedMs) {
  Trial t;
  const Progress progress = finalProgress(p.output);
  t.frames = progress.frames;
  t.milliseconds = elapsedMs;
  if (!p.ran) t.reason = "ffmpeg could not start";
  else if (p.timedOut) t.reason = "ffmpeg timed out";
  else if (p.exitCode != 0) t.reason = "ffmpeg exited " + std::to_string(p.exitCode);
  else if (!progress.final) t.reason = "missing or malformed final encode progress";
  else if (progress.frames != requested || progress.dup != 0 || progress.drop != 0) t.reason = "frame count mismatch or duplicate/dropped frames";
  else if (!std::isfinite(elapsedMs) || elapsedMs <= 0) t.reason = "invalid wall-clock measurement";
  else t.complete = true;
  if (!t.complete && !p.output.empty()) {
    // FFmpeg merges its errors with progress here. Keep the actual error
    // (e.g. missing GPU runtime) instead of the routine final frame=0 stanza.
    std::istringstream lines(p.output);
    std::string line, detail;
    while (std::getline(lines, line)) {
      const auto view = trim(line);
      const auto eq = view.find('=');
      const auto key = eq == std::string_view::npos ? std::string_view{} : trim(view.substr(0, eq));
      if (key == "frame" || key == "fps" || key == "bitrate" || key == "total_size" || key == "out_time_us" ||
          key == "out_time_ms" || key == "out_time" || key == "dup_frames" || key == "drop_frames" || key == "speed" ||
          key == "progress" || key.rfind("stream_", 0) == 0) continue;
      if (view.empty()) continue;
      if (!detail.empty()) detail += ' ';
      detail.append(view.substr(0, 500 - std::min<std::size_t>(detail.size(), 500)));
      if (detail.size() >= 500) break;
    }
    if (!detail.empty()) t.reason += " (" + detail + ")";
  }
  return t;
}
struct Answer { budget::Verdict verdict = budget::Verdict::Unknown; double worstFps = 0; std::optional<double> encodeReserve; };
inline Answer assess(double target, std::uint64_t frames, const std::vector<Trial>& trials) {
  if (!std::isfinite(target) || target <= 0 || frames == 0 || trials.size() != kTrials) return {};
  double worst = std::numeric_limits<double>::infinity();
  for (const auto& t : trials) {
    if (!t.complete || t.frames != frames || !std::isfinite(t.milliseconds) || t.milliseconds <= 0) return {};
    worst = std::min(worst, t.frames * 1000.0 / t.milliseconds);
  }
  if (!std::isfinite(worst) || worst <= 0) return {};
  // Same 25% reserve convention as render_budget, but this is encode-only,
  // not the whole-output critical path nor a guarantee under programme load.
  const double reserve = 1.0 - target / worst;
  return {reserve < 0 ? budget::Verdict::Red : reserve >= 0.25 ? budget::Verdict::Green : budget::Verdict::Amber, worst, reserve};
}
inline const char* verdictName(budget::Verdict v) {
  switch (v) { case budget::Verdict::Green: return "green"; case budget::Verdict::Amber: return "amber";
               case budget::Verdict::Red: return "red"; default: return "unknown"; }
}
inline int runCli(const std::vector<std::string>& ops, std::ostream& out, std::ostream& err) {
  Config c;
  std::string why;
  if (!parseConfig(ops, c, why)) {
    err << "encode-capacity-check: " << why << '\n';
    out << "encode_only=unknown show_capacity=unknown\n";
    return 2;
  }
  out << "OFF-AIR ONLY: synthetic video encoding; no programme rendering, readback, audio, mux, disk or network.\n" << std::flush;
  HardwareEncoderAnswer hardware;
  if (c.encoder == "auto" && c.hardwareChoice()) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(kAutoProbeTimeoutMs);
    do {
      hardware = ffmpegHardwareEncoder(c.hevc() ? HardwareCodec::Hevc10 : HardwareCodec::H264);
      if (hardware.ready) break;
      std::this_thread::sleep_for(std::chrono::milliseconds(100));
    } while (std::chrono::steady_clock::now() < deadline);
  }
  const Selection selected = choose(c, hardware);
  if (!selected.ready) { out << "encode_only=unknown show_capacity=unknown reason=" << selected.reason << '\n'; return 3; }
  const auto args = argsFor(c, selected);
  if (args.empty()) { out << "encode_only=unknown show_capacity=unknown reason=encoder profile mismatch\n"; return 3; }
  out << "profile=" << (c.mode == Mode::Record ? "record" : "stream") << '/' << c.codec << " encoder=" << selected.encoder
      << " selection=" << selected.reason << " raster=" << c.width << 'x' << c.height << " target=" << c.rate.token()
      << " frames_per_trial=" << c.frames() << " trials=" << kTrials
      << " bitrate_kbps=" << (c.mezzanine() ? "profile" : std::to_string(c.bitrateKbps)) << '\n' << std::flush;
  std::vector<Trial> trials;
  trials.reserve(kTrials);
  for (int i = 0; i < kTrials; ++i) {
    const auto start = std::chrono::steady_clock::now();
    const ProcessCapture proc = runCaptured(args, kTrialTimeoutMs);
    const double elapsed = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    const Trial t = trialFrom(proc, c.frames(), elapsed);
    out << std::fixed << std::setprecision(3) << "trial=" << i + 1 << " confirmed_frames=" << t.frames << '/' << c.frames()
        << " wall_ms=" << t.milliseconds;
    if (t.complete) out << " fps=" << t.frames * 1000.0 / t.milliseconds;
    else out << " unknown_reason=" << t.reason;
    out << '\n' << std::flush;
    trials.push_back(t);
    if (!t.complete) break;  // no automatic fallback or further stress if unavailable
  }
  const Answer result = assess(c.rate.fps(), c.frames(), trials);
  out << "encode_only=" << verdictName(result.verdict) << " show_capacity=unknown";
  if (result.encodeReserve) out << " worst_fps=" << result.worstFps << " reserve_pct=" << *result.encodeReserve * 100.0;
  out << '\n';
  if (result.verdict == budget::Verdict::Unknown) return 3;
  return result.verdict == budget::Verdict::Red ? 1 : 0;
}
}  // namespace deckboy::encode_preflight
