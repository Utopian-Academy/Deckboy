// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
#pragma once
// The egress encoder options are shared by live recording/streaming and the
// explicit offline capacity diagnostic. The diagnostic must not quietly test
// a faster preset or different pixel format than the actual writer.
#include <string>
#include <vector>

namespace deckboy::egress_codec {
inline bool isProRes(const std::string& c) { return c.rfind("prores", 0) == 0; }
inline bool isDnx(const std::string& c) { return c.rfind("dnxhr", 0) == 0; }
inline bool usesBitrate(const std::string& c) { return !isProRes(c) && !isDnx(c); }
inline bool isHardware(const std::string& encoder) {
  return encoder.find("_nvenc") != std::string::npos || encoder.find("_qsv") != std::string::npos ||
         encoder.find("_amf") != std::string::npos || encoder.find("_videotoolbox") != std::string::npos;
}
inline void addHardwarePreset(std::vector<std::string>& args, const std::string& encoder) {
  if (encoder.find("_nvenc") != std::string::npos) args.insert(args.end(), {"-preset", "p4"});
}
// `c` is already normalized by the caller. The empty hardware name means CPU.
inline std::vector<std::string> recordingArgs(const std::string& c, const std::string& hardware) {
  if (isProRes(c)) {
    const char* profile = c == "prores_proxy" ? "0" : c == "prores_lt" ? "1" : c == "prores_422" ? "2"
                       : c == "prores_4444" ? "4" : "3";
    return {"-c:v", "prores_ks", "-profile:v", profile,
            "-pix_fmt", c == "prores_4444" ? "yuva444p10le" : "yuv422p10le", "-vendor", "apl0"};
  }
  if (isDnx(c)) {
    const std::string profile = c == "dnxhr_lb" ? "dnxhr_lb" : c == "dnxhr_sq" ? "dnxhr_sq"
                              : c == "dnxhr_hqx" ? "dnxhr_hqx" : "dnxhr_hq";
    return {"-c:v", "dnxhd", "-profile:v", profile, "-pix_fmt", c == "dnxhr_hqx" ? "yuv422p10le" : "yuv422p"};
  }
  const bool hevc = c == "hevc";
  if (!hardware.empty()) {
    std::vector<std::string> args {"-c:v", hardware, "-pix_fmt", "nv12"};
    if (hevc) args.insert(args.end(), {"-profile:v", "main"});
    addHardwarePreset(args, hardware);
    return args;
  }
  return {"-c:v", hevc ? "libx265" : "libx264", "-preset", "veryfast", "-pix_fmt", "yuv420p"};
}
// The HEVC Main10 HDR path; HDR mezzanine recording choices remain handled by
// recordingArgs, as before. An HDR stream is always HEVC Main10.
inline std::vector<std::string> hdrArgs(bool hlg, bool stream, const std::string& hardware) {
  if (!hardware.empty()) {
    std::vector<std::string> args {"-c:v", hardware, "-profile:v", "main10", "-pix_fmt", "p010le", "-tag:v", "hvc1"};
    addHardwarePreset(args, hardware);
    if (stream && hardware == "hevc_nvenc") args.insert(args.end(), {"-tune", "ll"});
    return args;
  }
  if (hlg) {
    return {"-c:v", "libx265", "-preset", "veryfast", "-pix_fmt", "yuv420p10le", "-tag:v", "hvc1", "-x265-params",
            "log-level=error:repeat-headers=1:colorprim=bt2020:transfer=arib-std-b67:colormatrix=bt2020nc:range=limited"};
  }
  return {"-c:v", "libx265", "-preset", "veryfast", "-pix_fmt", "yuv420p10le", "-tag:v", "hvc1", "-x265-params",
          "log-level=error:hdr10=1:repeat-headers=1:colorprim=bt2020:transfer=smpte2084:"
          "colormatrix=bt2020nc:range=limited:"
          "master-display=G(8500,39850)B(6550,2300)R(35400,14600)WP(15635,16450)L(10000000,50):max-cll=0,0"};
}
inline std::vector<std::string> sdrStreamArgs(bool webEase) {
  return {"-c:v", "libx264", "-preset", webEase ? "ultrafast" : "veryfast", "-pix_fmt", "yuv420p"};
}
}  // namespace deckboy::egress_codec
