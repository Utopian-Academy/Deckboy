// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/encode_capacity.hpp"
#include <iostream>
namespace ec = deckboy::encode_preflight;
using deckboy::budget::Verdict;
int main(int argc, char** argv) {
  if (argc > 1 && std::string_view(argv[1]) == "--run") {
    const std::vector<std::string> ops(argv + 2, argv + argc);
    return ec::runCli(ops, std::cout, std::cerr);
  }
  unsigned checks = 0, fails = 0;
  auto expect = [&](bool ok, const char* label) { ++checks; fails += !ok; std::cout << (ok ? "ok    " : "FAIL  ") << label << '\n'; };
  ec::Config c;
  std::string why;
  const std::vector<std::string> good {"record", "h264", "1920x1080", "60000/1001", "12000", "libx264", "4", "2"};
  expect(ec::parseConfig(good, c, why) && c.rate.token() == "60000/1001" && c.frames() == 240, "strict profile and exact fractional target parse");
  auto invalid = good; invalid[2] = "1921x1080";
  expect(!ec::parseConfig(invalid, c, why), "odd raster refused");
  invalid = good; invalid[3] = "NaN";
  expect(!ec::parseConfig(invalid, c, why), "nonfinite rate refused");
  invalid = good; invalid[4] = "12000garbage";
  expect(!ec::parseConfig(invalid, c, why), "partial numeric argument refused");
  invalid = good; invalid[5] = "hevc_nvenc";
  expect(!ec::parseConfig(invalid, c, why), "wrong explicit encoder rejected, never substituted");
  invalid = good; invalid[6] = "100";
  expect(!ec::parseConfig(invalid, c, why), "unbounded trial duration refused");
  expect(ec::parseConfig(good, c, why), "valid configuration still parses");
  const auto explicitChoice = ec::choose(c);
  auto args = ec::argsFor(c, explicitChoice);
  auto containsPair = [](const auto& v, const std::string& a, const std::string& b) {
    for (std::size_t i = 1; i < v.size(); ++i) if (v[i-1] == a && v[i] == b) return true;
    return false;
  };
  expect(explicitChoice.ready && explicitChoice.encoder == "libx264" && containsPair(args,"-c:v","libx264") &&
         containsPair(args,"-preset","veryfast") && containsPair(args,"-pix_fmt","yuv420p") &&
         containsPair(args,"-frames:v","240") && containsPair(args,"-g","120") &&
         containsPair(args,"-i","testsrc2=size=1920x1080:rate=60000/1001,format=bgra") &&
         args[args.size()-2] == "null" && args.back() == "-", "recording diagnostic uses actual codec/preset/raster/rate and null sink");
  expect(std::find(args.begin(),args.end(),"-re") == args.end() && std::find(args.begin(),args.end(),"-an") != args.end(), "unslept video-only workload");
  c.encoder = "auto";
  expect(!ec::choose(c).ready, "unresolved hardware probe is unknown");
  expect(ec::choose(c, {true, ""}).encoder == "libx264", "completed empty hardware question chooses actual CPU path explicitly");
  expect(ec::choose(c, {true, "h264_nvenc"}).encoder == "h264_nvenc", "completed hardware question chooses matching encoder");
  expect(!ec::choose(c, {true, "unrecognised"}).ready, "invalid forced hardware result not silently substituted");
  c.codec = "hlg"; c.mode = ec::Mode::Stream; c.encoder = "hevc_nvenc";
  args = ec::argsFor(c, ec::choose(c));
  expect(containsPair(args,"-c:v","hevc_nvenc") && containsPair(args,"-profile:v","main10") &&
         containsPair(args,"-pix_fmt","p010le") && containsPair(args,"-preset","p4") && containsPair(args,"-tune","ll") &&
         containsPair(args,"-i","testsrc2=size=1920x1080:rate=60000/1001,format=p010le"), "HDR hardware stream matches Main10, P010 and low-latency preset");
  c.encoder = "libx265"; args = ec::argsFor(c, ec::choose(c));
  expect(containsPair(args,"-c:v","libx265") && containsPair(args,"-pix_fmt","yuv420p10le") && containsPair(args,"-tune","zerolatency"), "HDR CPU stream matches 10-bit software preset/tune");
  c.codec = "prores_hq"; c.mode = ec::Mode::Record; c.encoder = "auto"; args = ec::argsFor(c, ec::choose(c));
  expect(containsPair(args,"-c:v","prores_ks") && containsPair(args,"-profile:v","3") &&
         std::find(args.begin(),args.end(),"-b:v") == args.end(), "mezzanine profile does not invent bitrate limit");
  ProcessCapture done; done.ran = true; done.exitCode = 0;
  done.output = "frame=5\ndup_frames=0\ndrop_frames=0\nprogress=continue\nframe=120\ndup_frames=0\ndrop_frames=0\nprogress=end\r\n";
  auto t = ec::trialFrom(done, 120, 3000);
  expect(t.complete && t.frames == 120, "successful completed final stanza proves exact frame count");
  auto malformed = done; malformed.output = "frame=120\ndup_frames=0\ndrop_frames=0\nprogress=continue\nprogress=end\n";
  expect(!ec::trialFrom(malformed,120,3000).complete, "prior progress is not final proof");
  malformed.output = "frame=120junk\ndup_frames=0\ndrop_frames=0\nprogress=end\n";
  expect(!ec::trialFrom(malformed,120,3000).complete, "malformed final count refused");
  malformed.output = "frame=120\ndup_frames=1\ndrop_frames=0\nprogress=end\n";
  expect(!ec::trialFrom(malformed,120,3000).complete, "duplicate frames refused even if count matches");
  malformed.output = "frame=119\ndup_frames=0\ndrop_frames=1\nprogress=end\n";
  expect(!ec::trialFrom(malformed,120,3000).complete, "dropped or incomplete frames refused");
  malformed = done; malformed.exitCode = 1;
  expect(!ec::trialFrom(malformed,120,3000).complete, "failed process cannot claim throughput");
  malformed = done; malformed.exitCode = 255;
  malformed.output += "[h264_nvenc] Cannot load libcuda.so.1\n";
  auto missing = ec::trialFrom(malformed,120,3000);
  expect(!missing.complete && missing.reason.find("Cannot load libcuda.so.1") != std::string::npos,
         "unavailable encoder reports diagnostic rather than progress noise");
  malformed = done; malformed.timedOut = true;
  expect(!ec::trialFrom(malformed,120,3000).complete, "timed out process cannot claim throughput");
  expect(!ec::trialFrom(done,120,0).complete, "invalid wall duration refused");
  expect(ec::assess(30,120,{t,t}).verdict == Verdict::Green, "two complete trials at 40fps against 30fps leave 25% encode-only reserve");
  auto slower = t; slower.milliseconds = 4000;
  expect(ec::assess(30,120,{t,slower}).verdict == Verdict::Amber, "worst trial, not mean, meets rate without reserve");
  slower.milliseconds = 4100;
  expect(ec::assess(30,120,{t,slower}).verdict == Verdict::Red, "worst complete trial below required rate is red");
  slower.complete = false;
  expect(ec::assess(30,120,{t,slower}).verdict == Verdict::Unknown && !ec::assess(30,120,{t,slower}).encodeReserve,
         "unavailable or incomplete trial is unknown, not prediction");
  expect(ec::assess(30,120,{t}).verdict == Verdict::Unknown, "single trial is insufficient");
  std::cout << checks - fails << '/' << checks << " encode preflight checks passed\n";
  return fails ? 1 : 0;
}
