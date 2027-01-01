// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// ============================================================================
// media_encode.hpp -- what the media encoder decides, with no I/O.
//
// Three questions, each answered by a function a check can call
// (tools/media_encode_check.cpp):
//
//   planEncode()     this clip, these settings, this machine -> which ffmpeg
//                    commands to try, and what the result must look like
//   checkResult()    the file that came out against what was promised
//   failureReason()  ffmpeg's own log -> one plain sentence
//
// The encoder queue (app/app_media_convert.ipp) runs them. Nothing here opens
// a file or starts a process.
//
// THE OPERATOR PICKS A JOB, NOT A CODEC. "play" is not a format: it is H.264
// for an ordinary clip, 10-bit H.265 for one that has ten bits or HDR to keep,
// ProRes 4444 for one with transparency. goalFormat() makes that choice from
// the clip, and an explicit format always wins over it.
//
// COLOUR IS SAID OUT LOUD in every command. ffmpeg converts RGB to Y'CbCr with
// the SD matrix unless told otherwise, and an untagged HD file is read with
// the HD one, so a PNG sequence or a ProRes 4444 graphic came out with its
// greens and reds shifted. Here the matrix and range are always named on both
// sides, and the result is tagged with what it is.
//
// HDR TO SDR goes through a 3D LUT made from core/hdr_to_sdr.hpp, the desk's
// own conversion (BT.2408 reference white, the highlight ease, BT.1886), so a
// copy looks like what Deckboy already shows for the original on an SDR
// output, on every platform, whichever filters its ffmpeg was built with.
// ============================================================================

#pragma once

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "core/finite_number.hpp"
#include "core/hdr_to_sdr.hpp"

namespace deckboy::encode {

namespace hdr = deckboy::core::hdr;

// ── Words ───────────────────────────────────────────────────────────────────

// A sentence for the operator, not yet in the operator's language: a template
// and what goes in it, for i18n::format. tools/audit_i18n.py reads phrase()'s
// literals, so none ships untranslated.
struct Phrase {
  std::string text;
  std::vector<std::string> values;
  bool empty() const { return text.empty(); }
  void clear() { *this = Phrase {}; }
  std::string english() const {
    std::string out = text;
    for (std::size_t i = 0; i < values.size(); ++i) {
      std::string hole = "{";   // piece by piece: GCC 12 warns, wrongly, of "{" + a number
      hole += std::to_string(i + 1);
      hole += '}';
      for (std::size_t at = out.find(hole); at != std::string::npos; at = out.find(hole, at + values[i].size())) {
        out.replace(at, hole.size(), values[i]);
      }
    }
    return out;
  }
};
inline Phrase phrase(const char* text, std::vector<std::string> values = {}) { return {text, std::move(values)}; }

// ── The formats ─────────────────────────────────────────────────────────────

struct Format {
  const char* id;            // stable token, used by the remote verb
  const char* label;         // what the operator sees
  const char* encoder;       // ffmpeg -c:v name, "" for audio-only formats
  const char* audioEncoder;  // ffmpeg -c:a name, "" for formats with no sound
  const char* container;     // output extension, without the dot
  const char* note;          // one line of why you would pick it
  bool alpha;                // can carry transparency
  bool tenBit;               // can carry ten bits (and with them HDR)
  bool replaces;             // the result can stand in for the clip as a cue
};

// Order is roughly "most likely to least". The ids are remote API
// (ENCODEFORMAT): never rename one.
inline const std::vector<Format>& formats() {
  static const std::vector<Format> kFormats {
    {"h264", "H.264 / MP4", "libx264", "aac", "mp4", "universal delivery", false, false, true},
    {"proxy", "Proxy 720p", "libx264", "aac", "mp4", "fast, for scrubbing", false, false, true},
    {"h265", "H.265 / MP4", "libx265", "aac", "mp4", "half the size, fussier playback", false, true, true},
    {"h264_gpu", "H.264 (graphics card)", "h264_nvenc", "aac", "mp4", "fast GPU encode", false, false, true},
    {"h265_gpu", "H.265 (graphics card)", "hevc_nvenc", "aac", "mp4", "fast GPU encode", false, true, true},
    {"prores", "ProRes 422 / MOV", "prores_ks", "pcm_s24le", "mov", "edit + interchange master", false, true, true},
    {"prores4444", "ProRes 4444 / MOV", "prores_ks", "pcm_s24le", "mov", "master WITH alpha", true, true, true},
    {"dnxhr", "DNxHR / MXF", "dnxhd", "pcm_s24le", "mxf", "Avid + broadcast delivery", false, true, true},
    {"qtrle", "QuickTime RLE / MOV", "qtrle", "pcm_s24le", "mov", "lossless alpha, big files", true, false, true},
    {"vp9", "VP9 / WebM", "libvpx-vp9", "libopus", "webm", "web delivery", true, true, true},
    {"av1", "AV1 / MKV", "libaom-av1", "libopus", "mkv", "smallest, slow to encode", false, true, true},
    {"ffv1", "FFV1 / MKV", "ffv1", "flac", "mkv", "lossless archival", true, true, true},
    // Three datamosh flavours, weakest to strongest. All are prepared for
    // I-frame dropping at decode; see kDatamoshLook* in types.hpp for why
    // they differ, which is measured rather than stylistic.
    {"datamosh", "Datamosh - subtle (H.264)", "libx264", "aac", "mp4", "gentler; self-heals fast", false, false, true},
    {"datamosh_classic", "Datamosh - classic (MPEG-4)", "mpeg4", "libmp3lame", "avi", "the full smeary effect", false, false, true},
    {"datamosh_extreme", "Datamosh - extreme (MPEG-4)", "mpeg4", "libmp3lame", "avi", "chunkiest, smears constantly", false, false, true},
    {"datamosh_mpeg2", "Datamosh - MPEG-2", "mpeg2video", "mp2", "mkv", "MPEG-2 keyframe smear", false, false, true},
    {"mpeg4", "MPEG-4 Part 2 / AVI", "mpeg4", "libmp3lame", "avi", "the classic datamosh look", false, false, true},
    {"mjpeg", "Motion JPEG / AVI", "mjpeg", "pcm_s16le", "avi", "every frame a keyframe", false, false, true},
    {"gif", "Animated GIF", "gif", "", "gif", "no audio, palette limited", false, false, false},
    {"png_seq", "PNG sequence", "png", "", "png", "frames as stills, alpha", true, false, false},
    // HAP: GPU-native DXT/BC texture video, the live/VJ standard. ffmpeg only
    // encodes it with --enable-libsnappy, so it is probed, never assumed.
    // Deckboy plays it by expanding the blocks on the CPU
    // (docs/HAP_PLAYBACK_PLAN.md): it jumps instantly, it is NOT the lightest
    // thing to play, and no goal below picks it.
    {"hap", "HAP / MOV", "hap", "pcm_s16le", "mov", "GPU-native, many layers", false, false, true},
    {"hap_alpha", "HAP Alpha / MOV", "hap", "pcm_s16le", "mov", "GPU-native WITH alpha", true, false, true},
    {"hap_q", "HAP Q / MOV", "hap", "pcm_s16le", "mov", "GPU-native, higher quality", false, false, true},
    {"wav", "WAV (audio only)", "", "pcm_s24le", "wav", "audio stem, 24-bit", false, false, false},
    {"mp3", "MP3 (audio only)", "", "libmp3lame", "mp3", "audio stem, compressed", false, false, false},
  };
  return kFormats;
}

inline const Format* formatById(const std::string& id) {
  for (const Format& f : formats()) {
    if (id == f.id) return &f;
  }
  return nullptr;
}

inline bool formatIsMosh(const std::string& id) {
  return id == "datamosh" || id == "datamosh_classic" || id == "datamosh_extreme" || id == "datamosh_mpeg2";
}
inline bool formatIsHap(const std::string& id) { return id == "hap" || id == "hap_alpha" || id == "hap_q"; }

// ── The settings ────────────────────────────────────────────────────────────

enum class Rate { Auto, Quality, Bitrate };
// How a picture of one shape goes into a size of another. Fit keeps the whole
// picture and lets the size give way, so there are never bars nobody asked for.
enum class Shape { Fit, Bars, Fill, Stretch };
enum class Colour { Auto, Sdr, Hdr };      // Auto: HDR stays HDR where the format can hold it
enum class Depth { Auto, Eight, Ten };     // Auto: ten bits stay ten where the format can
enum class Maker { Auto, Card, Cpu };      // who encodes H.264 and H.265
enum class After { Switch, Add, File };    // the cue changes to it, a new cue after it, only the file

struct Settings {
  std::string goal = "play";   // a Goal's id, or "custom" once a format is named
  std::string formatId;        // empty: the goal picks from the clip
  Rate rate = Rate::Auto;
  int quality = 65;            // 0..100, higher is better, mapped onto each codec's own scale
  int videoKbps = 8000;
  int audioKbps = 0;           // 0: by the number of channels
  double fps = 0.0;            // 0: the clip's own
  int width = 0, height = 0;   // 0: the clip's own
  Shape shape = Shape::Fit;
  Colour colour = Colour::Auto;
  Depth depth = Depth::Auto;
  Maker maker = Maker::Auto;
  After after = After::Switch;
  std::string outputDir;       // empty: _converted beside the show
};

struct Goal {
  const char* id;       // ENCODEGOAL's token
  const char* title;    // the button
  const char* line;     // what it gets you, one line
};

inline const std::vector<Goal>& goals() {
  static const std::vector<Goal> kGoals {
    {"play", "PLAY SMOOTHLY", "The easiest file for any computer to play"},
    {"alpha", "KEEP TRANSPARENCY", "See-through parts stay see-through"},
    {"scratch", "JUMP AND REVERSE", "Every frame whole: instant seeks, reverse"},
    {"editor", "SEND TO AN EDITOR", "ProRes, full quality, all sound tracks"},
    {"small", "SMALL FILE", "To send or post: 1080p at most"},
    {"sound", "SOUND ONLY", "A 24-bit WAV of the clip's sound"},
  };
  return kGoals;
}

inline const Goal* goalById(const std::string& id) {
  for (const Goal& g : goals()) {
    if (id == g.id) return &g;
  }
  return nullptr;
}

// What picking a job sets. Where files go and who encodes are the desk's
// choices, not the job's, so they stay.
inline Settings settingsForGoal(const std::string& goal, const Settings& now) {
  Settings s;
  s.goal = goalById(goal) ? goal : std::string("play");
  s.outputDir = now.outputDir;
  s.maker = now.maker;
  if (s.goal == "editor" || s.goal == "small" || s.goal == "sound") s.after = After::File;
  if (s.goal == "small") {
    s.rate = Rate::Quality;
    s.quality = 45;
    s.width = 1920;
    s.height = 1080;
    s.colour = Colour::Sdr;
    s.depth = Depth::Eight;
  }
  return s;
}

// ── What a file is ──────────────────────────────────────────────────────────

struct SoundTrack {
  std::string codec;
  int channels = 0;
  int sampleRate = 0;
  double seconds = 0.0;
};

struct Facts {
  bool known = false;          // ffprobe answered
  bool video = false;
  int width = 0, height = 0;   // as the picture is SEEN: turned and square-pixelled
  int codedWidth = 0, codedHeight = 0;
  double fps = 0.0;
  bool unevenRate = false;     // a phone's: the average is not the nominal rate
  double seconds = 0.0;        // the picture's length, or the file's
  long long frames = 0;        // 0: not said
  std::string codec, pixelFormat;
  int bits = 8;
  bool alpha = false;
  std::string matrix, primaries, transfer;  // ffmpeg's names; empty when unknown
  bool fullRange = false;
  bool interlaced = false;
  bool squarePixels = true;
  std::string masteringDisplay;             // x265's form, when the file says
  int maxCll = 0, maxFall = 0;
  std::vector<SoundTrack> sound;
  std::uint64_t bytes = 0;

  bool hdr() const { return transfer == "smpte2084" || transfer == "arib-std-b67"; }
  bool rgb() const {
    return pixelFormat.rfind("rgb", 0) == 0 || pixelFormat.rfind("bgr", 0) == 0 ||
           pixelFormat.rfind("gbr", 0) == 0 || pixelFormat.rfind("argb", 0) == 0 ||
           pixelFormat.rfind("abgr", 0) == 0 || pixelFormat.rfind("pal8", 0) == 0;
  }
};

// WebM keeps transparency in a second hidden picture that only libvpx reads;
// empty means ffmpeg's own choice of decoder.
inline std::string decoderFor(const Facts& f) {
  if (!f.alpha) return {};
  return f.codec == "vp9" ? "libvpx-vp9" : f.codec == "vp8" ? "libvpx" : "";
}

// The Y'CbCr matrix a file is read with, in swscale's words: its own when it
// says, else what every player assumes -- SD up to 576 lines, HD above.
inline std::string readMatrix(const Facts& f) {
  if (f.matrix == "bt709") return "bt709";
  if (f.matrix.rfind("bt2020", 0) == 0) return "bt2020";
  if (f.matrix == "smpte240m") return "smpte240m";
  if (f.matrix == "fcc") return "fcc";
  if (!f.matrix.empty() && f.matrix != "gbr") return "bt601";
  return f.codedHeight <= 576 && f.codedWidth <= 1024 ? "bt601" : "bt709";
}

// The question factsFromProbe reads the answer to. Counting packets reads the
// whole file (not decoding it), so it is asked of results only.
inline std::vector<std::string> probeCommand(const std::string& path, bool countPackets) {
  std::vector<std::string> a {"ffprobe", "-v", "error"};
  if (countPackets) a.push_back("-count_packets");
  a.insert(a.end(), {"-show_entries",
    "format=duration,size:stream=index,codec_type,codec_name,width,height,pix_fmt,sample_aspect_ratio,"
    "r_frame_rate,avg_frame_rate,nb_frames,nb_read_packets,duration,color_space,color_primaries,"
    "color_transfer,color_range,field_order,channels,sample_rate,bits_per_raw_sample:"
    "stream_disposition=attached_pic:stream_tags=alpha_mode,ALPHA_MODE:stream_side_data",
    "-of", "default=nw=0", path});
  return a;
}

inline double ratio(const std::string& v, char sep = '/') {
  const std::size_t at = v.find(sep);
  if (at == std::string::npos) return deckboy::core::utils::finiteAtofD(v.c_str());
  const double d = deckboy::core::utils::finiteAtofD(v.c_str() + at + 1);
  return d != 0.0 ? deckboy::core::utils::finiteAtofD(v.c_str()) / d : 0.0;
}

inline int bitsOf(const std::string& pixelFormat) {
  for (const char* deep : {"16le", "16be", "f32", "rgb48", "bgr48", "rgba64", "bgra64", "p016"}) {
    if (pixelFormat.find(deep) != std::string::npos) return 16;
  }
  if (pixelFormat.find("12le") != std::string::npos || pixelFormat.find("12be") != std::string::npos ||
      pixelFormat.rfind("p012", 0) == 0) return 12;
  if (pixelFormat.find("14le") != std::string::npos) return 14;
  if (pixelFormat.find("10le") != std::string::npos || pixelFormat.find("10be") != std::string::npos ||
      pixelFormat.rfind("p010", 0) == 0 || pixelFormat.rfind("p210", 0) == 0 || pixelFormat.rfind("x2rgb10", 0) == 0) {
    return 10;
  }
  if (pixelFormat.find("9le") != std::string::npos) return 9;
  return 8;
}

inline bool alphaIn(const std::string& p) {
  return p.rfind("yuva", 0) == 0 || p.rfind("rgba", 0) == 0 || p.rfind("bgra", 0) == 0 || p == "argb" ||
         p == "abgr" || p.rfind("gbrap", 0) == 0 || p.rfind("ya8", 0) == 0 || p.rfind("ya16", 0) == 0;
}

inline Facts factsFromProbe(const std::string& text) {
  Facts f;
  struct Section {
    std::string type, codec, pix, matrix, primaries, transfer, range, field, aspect, rRate, avgRate;
    int w = 0, h = 0, channels = 0, rate = 0;
    double seconds = 0.0;
    long long frames = 0, packets = 0;
    bool cover = false, alphaMode = false;
    int turn = 0;
  } s;
  bool inStream = false, inFormat = false;
  double fileSeconds = 0.0;
  std::array<std::string, 10> mastering;   // gx gy bx by rx ry wx wy max min
  auto wanted = [](const std::string& v) { return v == "unknown" || v == "N/A" || v == "reserved" ? std::string() : v; };
  std::size_t at = 0;
  while (at < text.size()) {
    std::size_t end = text.find('\n', at);
    if (end == std::string::npos) end = text.size();
    std::string line = text.substr(at, end - at);
    at = end + 1;
    while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
    if (line == "[STREAM]") { s = Section {}; inStream = true; continue; }
    if (line == "[FORMAT]") { inFormat = true; continue; }
    if (line == "[/FORMAT]") { inFormat = false; continue; }
    if (line == "[/STREAM]") {
      inStream = false;
      f.known = true;
      if (s.type == "video" && !s.cover && !f.video) {
        f.video = true;
        f.codec = s.codec;
        f.pixelFormat = s.pix;
        f.bits = bitsOf(s.pix);
        f.alpha = alphaIn(s.pix) || s.alphaMode;
        f.matrix = wanted(s.matrix);
        f.primaries = wanted(s.primaries);
        f.transfer = wanted(s.transfer);
        f.fullRange = s.range == "pc" || s.pix.rfind("yuvj", 0) == 0;
        f.interlaced = s.field == "tt" || s.field == "bb" || s.field == "tb" || s.field == "bt";
        f.codedWidth = s.w;
        f.codedHeight = s.h;
        const double sar = s.aspect.empty() || s.aspect == "N/A" || s.aspect == "0:1" ? 1.0 : ratio(s.aspect, ':');
        f.squarePixels = sar <= 0.0 || std::abs(sar - 1.0) < 0.005;
        int w = s.w, h = s.h;
        if (!f.squarePixels) w = static_cast<int>(std::lround(w * sar));
        if (s.turn % 180 != 0) std::swap(w, h);
        f.width = w;
        f.height = h;
        const double nominal = ratio(s.rRate), average = ratio(s.avgRate);
        f.fps = nominal > 0.0 ? nominal : average;
        // A nominal rate no camera has (90000, or a VFR file's tick) says
        // nothing: the average is the rate.
        if (f.fps > 480.0 && average > 0.0) f.fps = average;
        f.unevenRate = nominal > 0.0 && average > 0.0 && std::abs(nominal - average) / nominal > 0.02;
        f.seconds = s.seconds;
        f.frames = s.packets > 0 ? s.packets : s.frames;
      } else if (s.type == "audio") {
        f.sound.push_back({s.codec, s.channels, s.rate, s.seconds});
      }
      continue;
    }
    const std::size_t eq = line.find('=');
    if (eq == std::string::npos) continue;
    const std::string key = line.substr(0, eq), value = line.substr(eq + 1);
    if (inFormat) {
      if (key == "duration") fileSeconds = deckboy::core::utils::finiteAtofD(value.c_str());
      if (key == "size") f.bytes = std::strtoull(value.c_str(), nullptr, 10);
      continue;
    }
    if (!inStream) continue;
    if (key == "codec_type") s.type = value;
    else if (key == "codec_name") s.codec = value;
    else if (key == "width") s.w = std::atoi(value.c_str());
    else if (key == "height") s.h = std::atoi(value.c_str());
    else if (key == "pix_fmt") s.pix = value;
    else if (key == "sample_aspect_ratio") s.aspect = value;
    else if (key == "r_frame_rate") s.rRate = value;
    else if (key == "avg_frame_rate") s.avgRate = value;
    else if (key == "nb_frames") s.frames = std::atoll(value.c_str());
    else if (key == "nb_read_packets") s.packets = std::atoll(value.c_str());
    else if (key == "duration") s.seconds = deckboy::core::utils::finiteAtofD(value.c_str());
    else if (key == "color_space") s.matrix = value;
    else if (key == "color_primaries") s.primaries = value;
    else if (key == "color_transfer") s.transfer = value;
    else if (key == "color_range") s.range = value;
    else if (key == "field_order") s.field = value;
    else if (key == "channels") s.channels = std::atoi(value.c_str());
    else if (key == "sample_rate") s.rate = std::atoi(value.c_str());
    else if (key == "DISPOSITION:attached_pic") s.cover = value == "1";
    else if (key == "TAG:alpha_mode" || key == "TAG:ALPHA_MODE") s.alphaMode = value == "1";
    else if (key == "rotation") s.turn = std::abs(static_cast<int>(std::lround(deckboy::core::utils::finiteAtofD(value.c_str())))) % 360;
    else if (key == "max_content") f.maxCll = std::atoi(value.c_str());
    else if (key == "max_average") f.maxFall = std::atoi(value.c_str());
    else {
      static const char* const kKeys[10] = {"green_x", "green_y", "blue_x", "blue_y", "red_x", "red_y",
                                            "white_point_x", "white_point_y", "max_luminance", "min_luminance"};
      for (int i = 0; i < 10; ++i) {
        if (key == kKeys[i]) mastering[static_cast<std::size_t>(i)] = value;
      }
    }
  }
  if (f.seconds <= 0.0) f.seconds = fileSeconds;
  for (auto& t : f.sound) {
    if (t.seconds <= 0.0) t.seconds = fileSeconds;
  }
  if (std::all_of(mastering.begin(), mastering.end(), [](const std::string& v) { return !v.empty(); })) {
    // x265 counts chromaticity in 0.00002 and light in 0.0001 cd/m2.
    long v[10];
    for (int i = 0; i < 10; ++i) {
      v[i] = std::lround(ratio(mastering[static_cast<std::size_t>(i)]) * (i < 8 ? 50000.0 : 10000.0));
    }
    char buf[160];
    std::snprintf(buf, sizeof(buf), "G(%ld,%ld)B(%ld,%ld)R(%ld,%ld)WP(%ld,%ld)L(%ld,%ld)", v[0], v[1], v[2], v[3], v[4],
                  v[5], v[6], v[7], v[8], v[9]);
    f.masteringDisplay = buf;
  }
  return f;
}

// ── The plan ────────────────────────────────────────────────────────────────

// What this computer can encode with. Card names are ffmpeg's encoders that
// passed a test frame here (ffmpegHardwareEncoder); empty is none.
struct Machine {
  std::string h264Card, hevcCard;
  std::string vaapiDevice = "/dev/dri/renderD128";
  std::set<std::string> encoders;   // what ffmpeg lists
  std::string lutFile;              // the HDR to SDR table for this clip's transfer
  unsigned logicalCpus = 0;         // zero when the machine cannot say
  bool showLive = false;            // a deck plays as the job starts
};

// Leave most of the processor to a live desk. x264 on automatic starts more
// workers than there are cores, alongside another automatic pool for the
// decoder and one for the filters, so a job that starts beside a show gets a
// few of each. With nothing on air it keeps them all: a copy made before doors
// should not take three times as long. A show that starts during a job is
// looked after as it runs (ChildProcess::makeRoom).
inline unsigned x264WorkerBudget(unsigned logicalCpus) {
  return std::clamp(logicalCpus / 4u, 1u, 4u);
}

struct Attempt {
  std::vector<std::string> args;   // whole command; the output file is the last one
  std::string encoder;
  bool card = false;
};

struct Plan {
  Phrase problem;                   // why there is no plan, else empty
  std::vector<Phrase> notes;        // what the operator should know first (whole sentences)
  std::string formatId;
  std::string extension;
  std::vector<Attempt> attempts;    // first that works wins
  std::string filter;               // the picture's filter chain, for comparing against the original
  // What the result must look like.
  bool video = true;
  int width = 0, height = 0;
  double fps = 0.0;
  double seconds = 0.0;
  long long frames = 0;             // 0: not known
  int bits = 8;
  bool alpha = false;
  bool hdr = false;
  bool toneMapped = false;
  int soundTracks = 0;
  std::vector<int> channels;
  double soundSeconds = 0.0;
  bool sequence = false;            // a folder of pictures, not a file
  std::uint64_t estimatedBytes = 0; // a rough one; a trial encode measures it
};

// A stretch of the clip, for a trial encode. Zero length is all of it.
struct Range {
  double start = 0.0, seconds = 0.0;
};

inline std::string number(double v, int places = 3) {
  char buf[48];
  std::snprintf(buf, sizeof(buf), "%.*f", places, v);
  return buf;
}

// 29.97 is 30000/1001, not "29.970": the difference is a frame every nine
// hours at best and a rejected delivery at worst.
inline std::string rateToken(double fps) {
  for (const int whole : {24, 30, 48, 60, 120}) {
    if (std::abs(fps - whole * 1000.0 / 1001.0) < 0.005) return std::to_string(whole * 1000) + "/1001";
  }
  if (std::abs(fps - std::round(fps)) < 0.001) return std::to_string(static_cast<int>(std::lround(fps)));
  return number(fps, 5);
}

// The nearest rate cameras and screens use, for a phone's uneven one.
inline double steadyRate(double fps) {
  static const double kRates[] = {24000.0 / 1001.0, 24.0, 25.0, 30000.0 / 1001.0, 30.0, 50.0, 60000.0 / 1001.0, 60.0,
                                  120000.0 / 1001.0, 120.0};
  double best = fps;
  double distance = fps * 0.03;
  for (const double r : kRates) {
    if (std::abs(r - fps) <= distance) {
      distance = std::abs(r - fps);
      best = r;
    }
  }
  return best;
}

// The rates broadcast files may have.
inline bool broadcastRate(double fps) {
  for (const double r : {24000.0 / 1001.0, 24.0, 25.0, 30000.0 / 1001.0, 30.0, 50.0, 60000.0 / 1001.0, 60.0}) {
    if (std::abs(r - fps) < 0.005) return true;
  }
  return false;
}

// A file name inside a filter: the graph's own separators escaped twice, once
// for the option and once for the graph (ffmpeg's "Notes on filtergraph
// escaping"). A Windows path has a colon in it; a show folder can have
// anything.
inline std::string filterPath(const std::string& path) {
  std::string once;
  for (char c : path) {
    if (c == '\\') c = '/';   // both work on Windows, and only one needs no escape
    if (c == ':' || c == '\'') once += '\\';
    once += c;
  }
  std::string twice;
  for (const char c : once) {
    if (c == '\\' || c == '\'' || c == '[' || c == ']' || c == ',' || c == ';') twice += '\\';
    twice += c;
  }
  return twice;
}

// The format this clip gets for a job.
inline std::string goalFormat(const std::string& goal, const Facts& f) {
  if (goal == "sound") return "wav";
  if (goal == "small") return "h264";
  if (goal == "editor" || goal == "scratch") return f.alpha ? "prores4444" : "prores";
  if (goal == "alpha") return "prores4444";
  // PLAY SMOOTHLY. H.264 is what every computer's video chip decodes, up to
  // 4096 across and at eight bits; past either, H.265 is.
  if (f.alpha) return "prores4444";
  if (f.bits > 8 || f.hdr() || std::max(f.width, f.height) > 4096) return "h265";
  return "h264";
}

inline std::string resolvedFormat(const Settings& s, const Facts& f) {
  if (!s.formatId.empty() && formatById(s.formatId)) return s.formatId;
  // Eight bits asked for, or settled on (easier): H.264, where it reaches.
  const int across = s.width > 0 && s.height > 0 ? std::max(s.width, s.height) : std::max(f.width, f.height);
  if (s.goal == "play" && s.depth == Depth::Eight && !f.alpha && across <= 4096) return "h264";
  return goalFormat(s.goal, f);
}

// PLAY SMOOTHLY is a promise about THIS computer, so its copies are timed
// here. Below this many times real time one is not smooth: a desk needs room
// for a second clip, and for everything else.
inline constexpr double kSmoothSpeed = 2.0;

inline bool mustPlayHere(const Settings& s) { return s.goal == "play" && s.formatId.empty(); }

inline int even(double v, int multiple = 2) {
  return std::max(multiple, static_cast<int>(std::lround(v / multiple)) * multiple);
}

// Where a picture of w x h lands in a size asked for. `inner` is the picture
// itself, `out` the file's size: they differ only for Bars (out is bigger)
// and Fill (inner is bigger, and cropped).
struct Placed {
  int outW = 0, outH = 0, innerW = 0, innerH = 0;
};

inline Placed place(int w, int h, int wantW, int wantH, Shape shape, bool shrinkOnly, int multiple) {
  Placed p;
  if (w <= 0 || h <= 0) return p;
  if (wantW <= 0 || wantH <= 0) {
    p.outW = p.innerW = even(w, multiple);
    p.outH = p.innerH = even(h, multiple);
    return p;
  }
  // A size is asked for lying down; a clip standing up gets it standing up.
  if (shape == Shape::Fit && h > w && wantW > wantH) std::swap(wantW, wantH);
  const double sx = static_cast<double>(wantW) / w, sy = static_cast<double>(wantH) / h;
  if (shape == Shape::Fit) {
    double k = std::min(sx, sy);
    if (shrinkOnly) k = std::min(k, 1.0);
    p.outW = p.innerW = std::min(even(w * k, multiple), even(wantW, multiple));
    p.outH = p.innerH = std::min(even(h * k, multiple), even(wantH, multiple));
    if (shrinkOnly && k >= 1.0) {
      p.outW = p.innerW = even(w, multiple);
      p.outH = p.innerH = even(h, multiple);
    }
    return p;
  }
  p.outW = even(wantW, multiple);
  p.outH = even(wantH, multiple);
  if (shape == Shape::Stretch) {
    p.innerW = p.outW;
    p.innerH = p.outH;
  } else if (shape == Shape::Bars) {
    const double k = std::min(static_cast<double>(p.outW) / w, static_cast<double>(p.outH) / h);
    p.innerW = std::min(p.outW, even(w * k));
    p.innerH = std::min(p.outH, even(h * k));
  } else {
    const double k = std::max(static_cast<double>(p.outW) / w, static_cast<double>(p.outH) / h);
    p.innerW = std::max(p.outW, even(w * k));
    p.innerH = std::max(p.outH, even(h * k));
  }
  return p;
}

// Quality 0..100 on a codec's own scale. Every one of these runs backwards
// (lower is better) and no two share a range, which is why the desk shows an
// intent and not a number.
inline int qualityOn(const std::string& scale, int quality) {
  const int q = std::clamp(quality, 0, 100);
  auto lerp = [q](int worst, int best) { return worst + (best - worst) * q / 100; };
  if (scale == "qscale") return lerp(31, 2);      // MPEG-4, Motion JPEG
  if (scale == "wide") return lerp(50, 10);       // VP9, AV1
  if (scale == "apple") return lerp(25, 90);      // VideoToolbox: 1-100, higher is better
  return lerp(34, 10);                            // x264, x265, NVENC, Quick Sync, AMF, VAAPI
}

inline bool isCardEncoder(const std::string& e) {
  for (const char* tail : {"_nvenc", "_qsv", "_amf", "_videotoolbox", "_vaapi"}) {
    if (e.size() > std::string(tail).size() && e.find(tail) != std::string::npos) return true;
  }
  return false;
}

// Who made it, in the words on the box.
inline std::string encoderName(const std::string& e) {
  if (e.find("_nvenc") != std::string::npos) return "NVIDIA";
  if (e.find("_qsv") != std::string::npos) return "Intel Quick Sync";
  if (e.find("_amf") != std::string::npos) return "AMD";
  if (e.find("_videotoolbox") != std::string::npos) return "Apple";
  if (e.find("_vaapi") != std::string::npos) return "VAAPI";
  return "CPU";
}

// The rate flags of one encoder. `autoQuality` is what Rate::Auto means for
// this job, on the 0..100 scale. `step` 1 is a second try for the encoders
// that have two ways to be asked.
inline void addRate(std::vector<std::string>& a, const std::string& e, const Settings& s, int autoQuality, double fps,
                    int width, int height, int step) {
  auto add = [&](std::initializer_list<std::string> more) { a.insert(a.end(), more); };
  const std::string kbps = std::to_string(std::max(100, s.videoKbps)) + "k";
  const bool bitrate = s.rate == Rate::Bitrate;
  const int q = s.rate == Rate::Quality ? s.quality : autoQuality;
  const std::string level = std::to_string(qualityOn("", q));
  if (e == "libx264" || e == "libx265") {
    if (bitrate) add({"-b:v", kbps, "-maxrate", std::to_string(s.videoKbps * 3 / 2) + "k", "-bufsize",
                      std::to_string(s.videoKbps * 2) + "k"});
    else add({"-crf", level});
  } else if (e.find("_nvenc") != std::string::npos) {
    add({"-preset", "p5", "-tune", "hq", "-rc", "vbr"});
    if (bitrate) add({"-b:v", kbps});
    else add({"-cq", level, "-b:v", "0"});
  } else if (e.find("_qsv") != std::string::npos) {
    if (bitrate) add({"-b:v", kbps});
    else add({"-global_quality", level});
  } else if (e.find("_amf") != std::string::npos) {
    add({"-quality", "quality"});
    if (bitrate) add({"-rc", "vbr_peak", "-b:v", kbps});
    else add({"-rc", "cqp", "-qp_i", level, "-qp_p", level});
  } else if (e.find("_videotoolbox") != std::string::npos) {
    // Constant quality is Apple silicon's only. An Intel Mac refuses it, and
    // the second try asks by bitrate: about what x264 spends at this quality.
    if (!bitrate && step == 0) add({"-q:v", std::to_string(qualityOn("apple", q))});
    else if (bitrate) add({"-b:v", kbps});
    else add({"-b:v", std::to_string(std::max(800, static_cast<int>(width * static_cast<double>(height) *
                                     std::max(1.0, fps) * (0.05 + 0.12 * q / 100.0) / 1000.0))) + "k"});
  } else if (e.find("_vaapi") != std::string::npos) {
    if (bitrate) add({"-b:v", kbps});
    else add({"-rc_mode", "CQP", "-qp", level});
  } else if (e == "libvpx-vp9" || e == "libaom-av1") {
    // Both read -crf as a CAP unless the bitrate is zeroed out loud.
    if (bitrate) add({"-b:v", kbps});
    else add({"-crf", std::to_string(qualityOn("wide", q)), "-b:v", "0"});
  } else if (e == "libsvtav1") {
    if (bitrate) add({"-b:v", kbps});
    else add({"-crf", std::to_string(qualityOn("wide", q))});
  } else if (e == "mpeg4" || e == "mpeg2video" || e == "mjpeg") {
    if (bitrate) add({"-b:v", kbps});
    else add({"-qscale:v", std::to_string(qualityOn("qscale", q))});
  }
}

// Does this format have a quality to set? ProRes, DNxHR, HAP and the lossless
// ones go by their profile.
inline bool formatTakesRate(const std::string& id) {
  static const std::set<std::string> kRated {"h264", "h265", "h264_gpu", "h265_gpu", "proxy", "vp9", "av1", "mpeg4",
                                             "mjpeg", "datamosh", "datamosh_classic", "datamosh_extreme", "datamosh_mpeg2"};
  return kRated.count(id) > 0;
}

// Bits a pixel, roughly, for a size before anything has been tried.
inline double roughBitsPerPixel(const std::string& id, const Settings& s) {
  const double q = s.rate == Rate::Quality ? s.quality / 100.0 : 0.65;
  if (id == "h264" || id == "h264_gpu" || id == "datamosh") return 0.02 + 0.22 * q * q;
  if (id == "h265" || id == "h265_gpu" || id == "vp9") return 0.012 + 0.14 * q * q;
  if (id == "proxy") return 0.07;
  if (id == "av1") return 0.01 + 0.1 * q * q;
  if (id == "prores") return 3.5;
  if (id == "prores4444") return 5.3;
  if (id == "dnxhr") return 3.5;
  if (id == "qtrle" || id == "png_seq") return 14.0;
  if (id == "ffv1") return 8.0;
  if (id == "hap") return 3.0;
  if (id == "hap_alpha" || id == "hap_q") return 6.0;
  if (id == "gif") return 3.0;
  return 1.0;
}

inline Plan planEncode(const Facts& f, const Settings& s, const Machine& m, const std::string& source,
                       const std::string& dest, const Range& range = Range {}) {
  Plan plan;
  const std::string id = resolvedFormat(s, f);
  const Format& fmt = *formatById(id);
  plan.formatId = id;
  plan.extension = fmt.container;
  const bool wantsVideo = fmt.encoder[0] != '\0';
  const bool wantsSound = fmt.audioEncoder[0] != '\0';
  if (!f.known) {
    plan.problem = phrase("ffmpeg cannot read this file");
    return plan;
  }
  if (wantsVideo && !f.video) {
    plan.problem = phrase("there is no picture in this file");
    return plan;
  }
  if (!wantsVideo && f.sound.empty()) {
    plan.problem = phrase("there is no sound in this file");
    return plan;
  }
  if (wantsVideo && (f.width < 2 || f.height < 2)) {
    plan.problem = phrase("ffmpeg cannot read this file");
    return plan;
  }

  std::vector<std::string> head {"ffmpeg", "-y", "-nostdin"};
  if (!decoderFor(f).empty()) head.insert(head.end(), {"-c:v", decoderFor(f)});
  if (range.seconds > 0.0) head.insert(head.end(), {"-ss", number(std::max(0.0, range.start)), "-t", number(range.seconds)});
  head.insert(head.end(), {"-i", source});

  plan.video = wantsVideo;
  plan.seconds = range.seconds > 0.0 ? range.seconds : f.seconds;

  // ── The picture ──
  std::string filter;
  auto then = [&filter](const std::string& next) {
    if (!filter.empty()) filter += ',';
    filter += next;
  };
  const bool mosh = formatIsMosh(id);
  const bool lossless = id == "ffv1" || id == "qtrle";
  const bool mastering = lossless || id == "prores" || id == "prores4444" || id == "dnxhr" || id == "png_seq";
  std::string pixel = "yuv420p";
  std::string matrixOut, primariesOut, transferOut;
  bool rgbOut = false, fullOut = false;
  if (wantsVideo) {
    // Ten bits, HDR and transparency: what the clip has, what the format can
    // hold, what was asked for -- and a sentence for whatever is lost.
    const bool tenWanted = s.depth == Depth::Ten || (s.depth == Depth::Auto && f.bits > 8);
    plan.bits = tenWanted && fmt.tenBit ? 10 : 8;
    plan.hdr = f.hdr() && s.colour != Colour::Sdr && fmt.tenBit && s.depth != Depth::Eight;
    if (plan.hdr) plan.bits = 10;
    plan.toneMapped = f.hdr() && !plan.hdr;
    plan.alpha = f.alpha && fmt.alpha;
    if (id == "vp9" && plan.alpha) plan.bits = 8;   // WebM's hidden alpha picture is 8-bit only
    if (f.alpha && !fmt.alpha) {
      plan.notes.push_back(phrase("This format has no transparency: see-through parts turn black."));
    }
    if (plan.toneMapped) {
      if (s.colour == Colour::Sdr) plan.notes.push_back(phrase("HDR becomes SDR, the way Deckboy shows it on an SDR screen."));
      else plan.notes.push_back(phrase("This format cannot hold HDR: it becomes SDR."));
      if (m.lutFile.empty()) {
        plan.problem = phrase("the folder cannot be written to");
        return plan;
      }
    } else if (f.bits > 8 && plan.bits == 8 && s.depth != Depth::Eight) {
      plan.notes.push_back(phrase("This format is 8-bit: smooth gradients may show steps."));
    }

    const bool rgbIn = f.rgb();
    if (id == "h264" || id == "proxy" || id == "h264_gpu" || id == "datamosh" || id == "mpeg4" ||
        id == "datamosh_classic" || id == "datamosh_extreme") pixel = "yuv420p";
    else if (id == "h265" || id == "h265_gpu" || id == "av1") pixel = plan.bits == 10 ? "yuv420p10le" : "yuv420p";
    else if (id == "vp9") pixel = plan.alpha ? "yuva420p" : plan.bits == 10 ? "yuv420p10le" : "yuv420p";
    else if (id == "prores") pixel = "yuv422p10le";
    else if (id == "prores4444") pixel = plan.alpha ? "yuva444p10le" : "yuv444p10le";
    else if (id == "dnxhr") pixel = plan.bits == 10 ? "yuv422p10le" : "yuv422p";
    else if (id == "mjpeg") { pixel = "yuvj420p"; fullOut = true; }
    else if (id == "qtrle") { pixel = plan.alpha ? "argb" : "rgb24"; rgbOut = true; }
    else if (formatIsHap(id)) { pixel = "rgba"; rgbOut = true; }
    else if (id == "png_seq") { pixel = plan.alpha ? "rgba" : "rgb24"; rgbOut = true; }
    else if (id == "gif") rgbOut = true;
    else if (id == "ffv1") {
      // LOSSLESS means the file's own samples. FFV1 takes nearly every layout
      // there is; the few that are only a different packing are unpacked.
      pixel = f.pixelFormat;
      if (f.alpha && pixel == "yuv420p") pixel = "yuva420p";   // WebM's, joined by its decoder
      if (pixel == "nv12" || pixel == "nv21") pixel = "yuv420p";
      else if (pixel == "p010le") pixel = "yuv420p10le";
      else if (pixel.rfind("yuvj", 0) == 0) { pixel = "yuv" + pixel.substr(4); fullOut = true; }
      else if (pixel == "rgb24" || pixel == "bgr24") pixel = "bgr0";
      else if (pixel == "rgba" || pixel == "argb" || pixel == "abgr") pixel = "bgra";
      else if (pixel == "uyvy422" || pixel == "yuyv422") pixel = "yuv422p";
      else if (pixel == "pal8") pixel = "bgra";
      if (plan.toneMapped) pixel = "yuv420p";
      rgbOut = pixel.rfind("bgr", 0) == 0 || pixel.rfind("gbr", 0) == 0;
      if (!plan.toneMapped) fullOut = f.fullRange;
      plan.bits = plan.toneMapped ? 8 : bitsOf(pixel);
    }
    if (plan.toneMapped && id == "prores") plan.bits = 10;
    if (id == "prores" || id == "prores4444") plan.bits = 10;   // the codec's own

    // The matrix in and out, by name. An untagged picture is what everything
    // that plays it takes it to be: SD up to 576 lines, HD above.
    const std::string readAs = readMatrix(f);
    const std::string matrixIn = !f.matrix.empty() && f.matrix != "gbr" ? f.matrix : readAs == "bt601" ? "smpte170m" : "bt709";
    auto swsMatrix = [](const std::string& name) -> std::string {
      if (name == "bt709") return "bt709";
      if (name.rfind("bt2020", 0) == 0) return "bt2020";
      if (name == "smpte240m") return "smpte240m";
      if (name == "fcc") return "fcc";
      return "bt601";
    };

    // Interlaced fields go first: anything that scales mixes them.
    if (mosh) then("yadif=deint=interlaced");
    else if (f.interlaced && !mastering) {
      then("bwdif=mode=send_frame:deint=interlaced");
      plan.notes.push_back(phrase("The clip is interlaced: the two fields are joined into whole frames."));
    }

    // A STEADY RATE. A phone's file counts its frames unevenly, and nothing
    // on a show wants that.
    double rate = s.fps;
    if (id == "gif") rate = s.fps > 0.0 ? s.fps : std::min(12.0, f.fps > 0.0 ? f.fps : 12.0);
    if (rate <= 0.0 && f.unevenRate && id != "ffv1") {
      rate = steadyRate(f.fps > 0.0 && f.fps <= 120.0 ? f.fps : 30.0);
      plan.notes.push_back(phrase("The clip's frame rate wanders, as a phone's does: the copy's is steady."));
    }
    plan.fps = rate > 0.0 ? rate : f.fps;
    if (rate > 0.0) then("fps=" + rateToken(rate));
    if (rate > 0.0 || f.frames <= 0 || range.seconds > 0.0) {
      plan.frames = plan.fps > 0.0 && plan.seconds > 0.0 ? std::llround(plan.seconds * plan.fps) : 0;
    } else {
      plan.frames = f.frames;
    }

    int wantW = s.width, wantH = s.height;
    bool shrinkOnly = s.goal == "small" && s.formatId.empty();
    if (id == "proxy" && wantW <= 0) { wantW = 1280; wantH = 720; shrinkOnly = true; }
    if (id == "gif" && wantW <= 0) { wantW = 480; wantH = 480; shrinkOnly = true; }
    const Placed p = place(f.width, f.height, wantW, wantH, s.shape, shrinkOnly, formatIsHap(id) ? 4 : 2);
    plan.width = p.outW;
    plan.height = p.outH;
    if (lossless && wantW <= 0) {   // these two take odd sizes, and lossless means not one pixel moved
      plan.width = f.width;
      plan.height = f.height;
    }
    if (plan.width > f.width * 1.01 && plan.height > f.height * 1.01) {
      plan.notes.push_back(phrase("Bigger than the original: this adds size, not detail."));
    }

    // Where the picture is turned by a tag, ffmpeg turns it before the filters.
    const bool turned = f.width != f.codedWidth && f.squarePixels;
    const int inW = turned ? f.codedHeight : f.codedWidth, inH = turned ? f.codedWidth : f.codedHeight;
    const int innerW = lossless && wantW <= 0 ? plan.width : p.innerW, innerH = lossless && wantW <= 0 ? plan.height : p.innerH;
    const bool resizes = innerW != inW || innerH != inH;

    if (plan.hdr) {
      matrixOut = "bt2020nc";
      primariesOut = f.primaries.empty() ? "bt2020" : f.primaries;
      transferOut = f.transfer;
    } else if (plan.toneMapped) {
      matrixOut = primariesOut = transferOut = "bt709";
    } else {
      // SD that stays SD keeps its own matrix; anything RGB, and SD made
      // bigger, becomes HD's.
      const bool keep = !rgbIn && !(swsMatrix(matrixIn) == "bt601" && plan.height > 576);
      matrixOut = keep ? matrixIn : "bt709";
      // Two formats have no say in it: a JPEG is always the SD matrix at full
      // range, and DNxHR's own header only knows HD and BT.2020.
      if (id == "mjpeg") matrixOut = "bt470bg";
      if (id == "dnxhr" && swsMatrix(matrixOut) == "bt601") matrixOut = "bt709";
      primariesOut = !f.primaries.empty() ? f.primaries : "bt709";
      transferOut = !f.transfer.empty() ? f.transfer : "bt709";
    }

    const std::string inside = std::string("in_range=") + (f.fullRange || rgbIn ? "full" : "limited") +
                               (rgbIn ? "" : ":in_color_matrix=" + swsMatrix(matrixIn));
    const std::string outside = std::string("out_range=") + (fullOut || rgbOut ? "full" : "limited") +
                                (rgbOut ? "" : ":out_color_matrix=" + swsMatrix(matrixOut));
    if (plan.toneMapped) {
      // To R'G'B' at 16 bits, through the desk's own curve, and back.
      then("scale=" + inside + ":out_range=full,format=gbrp16le,lut3d=file=" + filterPath(m.lutFile) + ":interp=tetrahedral");
      then("scale=" + std::to_string(innerW) + ":" + std::to_string(innerH) + ":flags=lanczos+accurate_rnd:in_range=full:" + outside);
    } else {
      const bool converts = rgbIn != rgbOut || (!rgbIn && !rgbOut && swsMatrix(matrixIn) != swsMatrix(matrixOut)) ||
                            (!rgbIn && !rgbOut && f.fullRange != fullOut);
      if (resizes || converts) {
        then("scale=" + std::to_string(innerW) + ":" + std::to_string(innerH) + ":flags=lanczos+accurate_rnd:" + inside +
             ":" + outside);
        }
    }
    // A resize by whole pixels leaves a shape a hair off square, and ffmpeg
    // writes that into the file as the PIXELS' shape: 480x270 played as 473.
    if (resizes || !f.squarePixels) then("setsar=1");
    if (p.outW > p.innerW || p.outH > p.innerH) {
      then("pad=" + std::to_string(p.outW) + ":" + std::to_string(p.outH) + ":(ow-iw)/2:(oh-ih)/2:black");
    } else if (p.outW < p.innerW || p.outH < p.innerH) {
      then("crop=" + std::to_string(p.outW) + ":" + std::to_string(p.outH));
    }
    if (id == "gif") {
      // A palette made from the clip itself; ffmpeg's stock one bands badly.
      then("split[a][b];[a]palettegen=stats_mode=diff[p];[b][p]paletteuse=dither=sierra2_4a");
    } else {
      then("format=" + pixel);
      if (!rgbOut) {
        then("setparams=range=" + std::string(fullOut ? "pc" : "tv") + ":color_primaries=" + primariesOut +
             ":color_trc=" + transferOut + ":colorspace=" + matrixOut);
      }
    }
    plan.filter = filter;
  }

  if (id == "dnxhr" && (plan.width < 256 || plan.height < 120)) {
    plan.problem = phrase("DNxHR needs a picture of at least 256x120");
    return plan;
  }

  // ── The sound ──
  std::vector<std::string> sound;
  std::string container = fmt.container;
  // MXF holds the broadcast rates only; QuickTime takes the same DNxHR at any.
  if (container == "mxf" && !broadcastRate(plan.fps)) container = "mov";
  if (!wantsSound || f.sound.empty()) {
    sound.push_back("-an");
  } else {
    const bool oneTrack = !wantsVideo;
    const std::size_t tracks = oneTrack ? 1 : f.sound.size();
    if (oneTrack && f.sound.size() > 1) {
      plan.notes.push_back(phrase("Only the first sound track goes into this format."));
    }
    if (wantsVideo) sound.insert(sound.end(), {"-map", "0:a"});
    std::string codec = fmt.audioEncoder;
    int most = 0;
    for (std::size_t i = 0; i < tracks; ++i) most = std::max(most, f.sound[i].channels);
    // MORE THAN TWO CHANNELS STAY AS THEY ARE. On a show they are more often
    // eight separate feeds than a surround mix, and AAC and Opus reorder,
    // band-limit or refuse what they cannot name. Uncompressed is exact.
    if (most > 2 && (codec == "aac" || codec == "libopus") && s.goal != "small") {
      codec = container == "webm" ? "libopus" : "pcm_s24le";
      if (container == "mp4") container = "mov";
    }
    if (codec == "aac" && most > 8) {
      codec = "pcm_s24le";
      container = "mov";
    }
    if (codec == "mp2" && most > 2) codec = "pcm_s24le"; // MPEG Layer II is mono/stereo only
    if (codec == "flac" && most > 8) codec = "pcm_s24le";   // FLAC stops at eight
    if (container == "mxf") sound.insert(sound.end(), {"-ar", "48000"});   // the only rate MXF takes
    for (std::size_t i = 0; i < tracks; ++i) {
      const std::string at = std::to_string(i);
      sound.insert(sound.end(), {"-c:a:" + at, codec});
      if (codec == "mp2") sound.insert(sound.end(), {"-ar:a:" + at, "48000"});
      const int channels = std::max(1, f.sound[i].channels);
      int made = channels;
      if (codec == "libmp3lame" && channels > 2) {
        made = 2;
        sound.insert(sound.end(), {"-ac:a:" + at, "2"});
        if (i == 0) plan.notes.push_back(phrase("This format holds two sound channels: the others are mixed into them."));
      }
      if (codec == "aac" || codec == "libmp3lame" || codec == "libopus") {
        const int kbps = s.audioKbps > 0 ? s.audioKbps : codec == "libopus" ? 80 * made : 128 * made;
        const int top = codec == "libmp3lame" ? 320 : codec == "libopus" ? 256 * made : 288 * made;
        sound.insert(sound.end(), {"-b:a:" + at, std::to_string(std::min(kbps, top)) + "k"});
      }
      if (codec == "libopus" && channels > 2) sound.insert(sound.end(), {"-mapping_family:a:" + at, "255"});
      plan.channels.push_back(made);
      plan.soundSeconds = std::max(plan.soundSeconds, range.seconds > 0.0 ? range.seconds : f.sound[i].seconds);
    }
    plan.soundTracks = static_cast<int>(tracks);
  }
  plan.extension = container;

  // ── Who encodes it ──
  std::vector<std::pair<std::string, int>> makers;   // encoder, step
  const bool isH264 = id == "h264" || id == "h264_gpu", isH265 = id == "h265" || id == "h265_gpu";
  if (isH264 || isH265) {
    const std::string card = isH264 ? m.h264Card : m.hevcCard;
    const bool named = id == "h264_gpu" || id == "h265_gpu";
    // A SMALL FILE is made on the CPU: at one size its picture is the better
    // one, and nobody is waiting on a stage for it.
    const bool wantsCard = s.maker == Maker::Card || (s.maker == Maker::Auto && (named || s.goal != "small"));
    if (wantsCard && !card.empty()) {
      makers.push_back({card, 0});
      if (card.find("_videotoolbox") != std::string::npos && s.rate != Rate::Bitrate) makers.push_back({card, 1});
    }
    if (s.maker == Maker::Card && card.empty()) {
      plan.notes.push_back(phrase("No graphics card here can encode this: the CPU does it."));
    }
    makers.push_back({isH264 ? "libx264" : "libx265", 0});
  } else if (id == "av1") {
    // SVT-AV1 where ffmpeg has it: the same size of file in a fraction of the time.
    if (m.encoders.count("libsvtav1")) makers.push_back({"libsvtav1", 0});
    makers.push_back({"libaom-av1", 0});
  } else {
    makers.push_back({fmt.encoder, 0});
  }

  const double rate = plan.fps > 0.0 ? plan.fps : 30.0;
  for (const auto& [encoder, step] : makers) {
    Attempt attempt;
    attempt.encoder = encoder;
    attempt.card = isCardEncoder(encoder);
    std::vector<std::string>& a = attempt.args;
    a = head;
    if (encoder == "libx264" && m.showLive) {
      // Input-scoped decoder threads and global filter threads, before -i.
      // The output-scoped encoder limit belongs after -i, below.
      a.insert(a.begin() + 1, {"-filter_threads", "1", "-threads:v", "1"});
    }
    auto add = [&a](std::initializer_list<std::string> more) { a.insert(a.end(), more); };
    if (!wantsVideo) {
      add({"-vn", "-map", "0:a:0"});
    } else {
      const bool vaapi = encoder.find("_vaapi") != std::string::npos;
      if (vaapi) a.insert(a.begin() + 1, {"-vaapi_device", m.vaapiDevice});
      add({"-map", "0:v:0"});
      std::string chain = filter;
      if (attempt.card) {
        // The card's own layout for the same samples.
        const std::string own = plan.bits == 10 ? "p010le" : "nv12";
        const std::size_t where = chain.find("format=" + pixel);
        if (where != std::string::npos) chain.replace(where, 7 + pixel.size(), "format=" + own);
        if (vaapi) chain += ",hwupload";
      }
      add({"-vf", chain, "-c:v", encoder});
      // Without the loop filter and CABAC a picture decodes in well under the
      // time, for a somewhat bigger file. Where the point is playing, a good trade.
      if ((encoder == "libx264" || encoder == "libx265") && mustPlayHere(s)) add({"-tune", "fastdecode"});
      if (encoder == "libx264") {
        if (m.showLive) add({"-threads:v", std::to_string(x264WorkerBudget(m.logicalCpus))});
        add({"-preset", id == "proxy" ? "veryfast" : "medium"});
        if (!mosh) add({"-profile:v", "high"});
      }
      if (encoder == "libx265") {
        add({"-preset", "medium"});
        std::string params = "log-level=error";
        if (plan.hdr) {
          params += ":repeat-headers=1:colorprim=bt2020:colormatrix=bt2020nc:range=limited:transfer=" + transferOut;
          if (transferOut == "smpte2084") {
            params += ":hdr10=1";
            if (!f.masteringDisplay.empty()) params += ":master-display=" + f.masteringDisplay;
            params += ":max-cll=" + std::to_string(f.maxCll) + "," + std::to_string(f.maxFall);
          }
        }
        add({"-x265-params", params});
      }
      if (isH265) {
        add({"-tag:v", "hvc1"});   // without it, QuickTime and every Mac refuse the file
        if (attempt.card && !vaapi) add({"-profile:v", plan.bits == 10 ? "main10" : "main"});
      }
      if (id == "prores") add({"-profile:v", s.goal == "scratch" && s.formatId.empty() ? "2" : "3", "-vendor", "apl0"});
      if (id == "prores4444") add({"-profile:v", "4444", "-vendor", "apl0"});
      if (id == "prores4444" && plan.alpha) add({"-alpha_bits", "16"});
      if (id == "dnxhr") add({"-profile:v", plan.bits == 10 ? "dnxhr_hqx" : "dnxhr_hq"});
      if (id == "vp9") add({"-row-mt", "1"});
      if (id == "vp9" && plan.alpha) add({"-auto-alt-ref", "0", "-metadata:s:v:0", "alpha_mode=1"});
      if (encoder == "libaom-av1") add({"-cpu-used", "6", "-row-mt", "1"});
      if (encoder == "libsvtav1") add({"-preset", "7"});
      if (id == "ffv1") add({"-level", "3", "-slicecrc", "1"});   // a checksum in every slice: rot shows
      if (id == "gif") add({"-loop", "0"});
      if (id == "hap" || id == "hap_alpha" || id == "hap_q") add({"-format", id, "-chunks", "4"});
      // Regular keyframes stay in a datamosh FILE for seeking; the decoder
      // drops them at playback. cfr keeps it frame-for-frame swappable with
      // the original. EXTREME's keyframe every second starts a fresh smear
      // constantly, and its coarse quantiser drags hard 16x16 blocks. Do NOT
      // lengthen it for "more": the decoder keeps the first keyframe and drops
      // the rest, so a file with only one has nothing to drop.
      if (id == "datamosh") add({"-refs", "1"});
      if (mosh && id == "datamosh_mpeg2")
        add({"-bf","0","-sc_threshold","1000000000","-g","120","-fps_mode","cfr"});
      else if (mosh) add({"-bf", "0", "-sc_threshold", "0", "-g", id == "datamosh_extreme" ? "24" : "120", "-fps_mode", "cfr"});
      if (id == "mpeg4") add({"-bf", "0", "-g", "120"});
      // A KEYFRAME A SECOND for a file that will be played from a desk: a cue
      // point, a loop and a jump each decode from the keyframe before.
      if ((isH264 || isH265) && s.goal == "play") add({"-g", std::to_string(std::max(1, static_cast<int>(std::lround(rate))))});
      const int autoQuality = id == "proxy" ? 33 : id == "datamosh_extreme" ? 79 : id == "vp9" || id == "av1" ? 50
                            : id == "mpeg4" || id == "mjpeg" || id == "datamosh_classic" ? 96
                            : attempt.card ? 63 : 67;
      addRate(a, encoder, s, autoQuality, rate, plan.width, plan.height, step);
    }
    a.insert(a.end(), sound.begin(), sound.end());
    if (container == "mp4" || container == "mov") add({"-movflags", "+faststart"});
    if (container == "wav") add({"-rf64", "auto"});
    if (id == "png_seq") {
      plan.sequence = true;
      a.push_back(dest);   // the caller names the numbered pattern
    } else {
      a.push_back(dest);
    }
    plan.attempts.push_back(std::move(attempt));
  }

  // ── About how big ──
  if (wantsVideo) {
    const double pixels = static_cast<double>(plan.width) * plan.height * rate * plan.seconds;
    const double bits = s.rate == Rate::Bitrate && formatTakesRate(id) ? s.videoKbps * 1000.0 * plan.seconds
                                                                       : pixels * roughBitsPerPixel(id, s);
    plan.estimatedBytes = static_cast<std::uint64_t>(std::max(0.0, bits / 8.0));
  }
  for (std::size_t i = 0; i < plan.channels.size(); ++i) {
    const std::string codec = fmt.audioEncoder;
    const bool pcm = container == "wav" || codec.rfind("pcm", 0) == 0 || (container == "mov" && plan.channels[i] > 2);
    const double hz = f.sound[i].sampleRate > 0 ? f.sound[i].sampleRate : 48000;
    const double perSecond = pcm ? hz * 3.0 * plan.channels[i]
                                 : (s.audioKbps > 0 ? s.audioKbps : 128 * plan.channels[i]) * 125.0;
    plan.estimatedBytes += static_cast<std::uint64_t>(perSecond * plan.soundSeconds);
  }
  return plan;
}

// ── The result ──────────────────────────────────────────────────────────────

struct Check {
  bool ok = false;
  Phrase problem;   // one plain sentence when not ok
};

inline std::string clock(double seconds) {
  const long long tenths = std::llround(std::max(0.0, seconds) * 10.0);
  char buf[48];
  if (tenths >= 36000) {
    std::snprintf(buf, sizeof(buf), "%lld:%02lld:%02lld", tenths / 36000, tenths / 600 % 60, tenths / 10 % 60);
  } else {
    std::snprintf(buf, sizeof(buf), "%lld:%02lld.%lld", tenths / 600, tenths / 10 % 60, tenths % 10);
  }
  return buf;
}

// The next easier copy to try, when one that was made and timed came out at
// `speed` times real time. `asked` is what the operator chose, and what they
// chose by hand is not touched: ten bits go before pixels do, and neither goes
// when it was asked for. Nothing when the copy is smooth, or nothing is left.
inline std::optional<Settings> easier(const Facts& f, const Settings& asked, const Settings& now, const Plan& made, double speed) {
  if (!mustPlayHere(asked) || !made.video || speed <= 0.0 || speed >= kSmoothSpeed) return std::nullopt;
  Settings next = now;
  const int across = std::max(made.width, made.height);
  if (made.bits > 8 && !made.hdr && !f.alpha && asked.depth == Depth::Auto && across <= 4096) {
    next.depth = Depth::Eight;
    return next;
  }
  if (asked.width > 0) return std::nullopt;
  // The work goes with the area. A little more than that is taken off, so one
  // step usually does it.
  const double reach = across * std::sqrt(speed / kSmoothSpeed) * 0.95;
  for (const int width : {3840, 3200, 2560, 1920, 1600, 1280, 960, 640}) {
    if (width >= across || (width > reach && width > 640)) continue;
    next.width = next.height = width;   // the longer side, whichever way the clip stands
    next.shape = Shape::Fit;
    return next;
  }
  return std::nullopt;
}

// The file that came out against what the plan promised. `out` was probed
// with its packets counted.
inline Check checkResult(const Plan& plan, const Facts& out) {
  Check c;
  auto no = [&c](Phrase why) {
    c.problem = std::move(why);
    return c;
  };
  if (!out.known) return no(phrase("the new file cannot be read"));
  if (plan.video) {
    if (!out.video) return no(phrase("the new file cannot be read"));
    if (out.width != plan.width || out.height != plan.height) {
      return no(phrase("the picture is {1}, not {2}", {std::to_string(out.width) + "x" + std::to_string(out.height),
                                                       std::to_string(plan.width) + "x" + std::to_string(plan.height)}));
    }
    // Half a second, or one part in two hundred for a long one: containers
    // round, and a last frame can fall either side.
    const double slack = std::max(0.5, plan.seconds * 0.005);
    if (plan.seconds > 0.0 && std::abs(out.seconds - plan.seconds) > slack) {
      return no(phrase("it is {1} long, and the original is {2}", {clock(out.seconds), clock(plan.seconds)}));
    }
    const long long spare = std::max<long long>(3, plan.frames / 200);
    if (plan.frames > 0 && out.frames > 0 && std::llabs(out.frames - plan.frames) > spare) {
      return no(phrase("it has {1} frames, and {2} were expected", {std::to_string(out.frames), std::to_string(plan.frames)}));
    }
    if (plan.fps > 0.0 && !out.unevenRate && out.fps > 0.0 && std::abs(out.fps - plan.fps) > plan.fps * 0.02 &&
        plan.formatId != "gif") {
      return no(phrase("it runs at {1} fps, not {2}", {number(out.fps, 2), number(plan.fps, 2)}));
    }
    if (plan.alpha && !out.alpha) return no(phrase("the transparency was lost"));
    if (plan.bits >= 10 && out.bits < 10) return no(phrase("the ten-bit picture came out as eight"));
    if (plan.hdr && !out.hdr()) return no(phrase("the HDR was lost"));
  }
  if (static_cast<int>(out.sound.size()) != plan.soundTracks) {
    return no(out.sound.empty() ? phrase("the sound is missing")
                                : phrase("it has {1} sound tracks, not {2}", {std::to_string(out.sound.size()),
                                                                             std::to_string(plan.soundTracks)}));
  }
  for (std::size_t i = 0; i < out.sound.size(); ++i) {
    if (i < plan.channels.size() && out.sound[i].channels != plan.channels[i]) {
      return no(phrase("sound track {1} has {2} channels, not {3}", {std::to_string(i + 1),
                       std::to_string(out.sound[i].channels), std::to_string(plan.channels[i])}));
    }
  }
  if (plan.soundTracks > 0) {
    double longest = 0.0;
    for (const auto& t : out.sound) longest = std::max(longest, t.seconds);
    if (plan.soundSeconds > 0.0 && std::abs(longest - plan.soundSeconds) > std::max(0.5, plan.soundSeconds * 0.005)) {
      return no(phrase("the sound is {1} long, and the original's is {2}", {clock(longest), clock(plan.soundSeconds)}));
    }
  }
  c.ok = true;
  return c;
}

// THE PICTURE ITSELF: how far apart two small RGB pictures of one moment are,
// 0 (the same) to 255. Average, so noise and compression count for little and
// a wrong colour, a green frame or another scene for a lot.
inline double pictureDistance(const std::vector<std::uint8_t>& a, const std::vector<std::uint8_t>& b) {
  if (a.empty() || a.size() != b.size()) return 255.0;
  double sum = 0.0;
  for (std::size_t i = 0; i < a.size(); ++i) sum += std::abs(static_cast<int>(a[i]) - static_cast<int>(b[i]));
  return sum / static_cast<double>(a.size());
}

// One small RGB picture of a file at a moment, as raw bytes on stdout. The
// original goes through the plan's own filters first, so a crop, a new shape
// or HDR made SDR is part of what is expected and not a difference.
inline constexpr int kSampleWidth = 64, kSampleHeight = 36;
inline std::vector<std::string> pictureCommand(const std::string& path, double at, const std::string& filter,
                                               const std::string& decoder = std::string(),
                                               const std::string& matrix = std::string()) {
  std::vector<std::string> a {"ffmpeg", "-nostdin", "-v", "error"};
  if (!decoder.empty()) a.insert(a.end(), {"-c:v", decoder});
  a.insert(a.end(), {"-ss", number(std::max(0.0, at)), "-i", path, "-an", "-sn", "-dn", "-map", "0:v:0", "-frames:v", "1",
                     "-vf", (filter.empty() ? std::string() : filter + ",") + "scale=" + std::to_string(kSampleWidth) + ":" +
                               std::to_string(kSampleHeight) + ":flags=area" +
                               (matrix.empty() ? std::string() : ":in_color_matrix=" + matrix) + ",setsar=1,format=rgb24",
                     "-f", "rawvideo", "-"});
  return a;
}

// Distances at several moments. One may be off (a cut falling a frame early);
// the middle one may not. 18 sits above anything a low quality or a palette
// does (measured: 720p noise at quality 0 is 7) and far below a wrong matrix's
// worst or a frame of green.
inline Check checkPictures(std::vector<double> distances) {
  Check c;
  if (distances.empty()) {
    c.ok = true;   // nothing could be compared, which is not a fault of the file's
    return c;
  }
  std::sort(distances.begin(), distances.end());
  c.ok = distances[distances.size() / 2] <= 18.0;
  if (!c.ok) c.problem = phrase("the picture does not match the original");
  return c;
}

// ── Why it failed ───────────────────────────────────────────────────────────

inline std::string lowered(std::string s) {
  std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return s;
}

// ffmpeg's log in one plain sentence. The first match wins, so the causes come
// before the complaints they produce. Unknown trouble shows ffmpeg's own last
// words rather than a shrug.
inline Phrase failureReason(const std::string& log) {
  struct Known { const char* says; Phrase means; };
  static const Known kKnown[] = {
    {"no space left on device", phrase("the drive is full")},
    {"not enough space on the disk", phrase("the drive is full")},
    {"disk quota exceeded", phrase("the drive is full")},
    {"read-only file system", phrase("the folder cannot be written to")},
    {"permission denied", phrase("Deckboy is not allowed to write there, or to read the clip")},
    {"moov atom not found", phrase("the clip is incomplete: it is still being copied, or its recording was cut off")},
    {"no such file or directory", phrase("the clip is not there any more")},
    {"invalid data found when processing input", phrase("the clip is damaged, or ffmpeg does not know its codec")},
    {"could not find codec parameters", phrase("the clip is damaged, or ffmpeg does not know its codec")},
    {"unknown decoder", phrase("the clip is damaged, or ffmpeg does not know its codec")},
    {"decoder not found", phrase("the clip is damaged, or ffmpeg does not know its codec")},
    {"unknown encoder", phrase("this ffmpeg cannot make that format")},
    {"encoder not found", phrase("this ffmpeg cannot make that format")},
    {"cannot allocate memory", phrase("the computer ran out of memory")},
    {"out of memory", phrase("the computer ran out of memory")},
    {"input/output error", phrase("the drive stopped answering")},
    {"no capable devices found", phrase("the graphics card would not encode it")},
    {"openencodesessionex failed", phrase("the graphics card would not encode it")},
  };
  const std::string low = lowered(log);
  for (const Known& k : kKnown) {
    if (low.find(k.says) != std::string::npos) return k.means;
  }
  std::string last;
  std::size_t at = 0;
  while (at < log.size()) {
    std::size_t end = log.find_first_of("\r\n", at);
    if (end == std::string::npos) end = log.size();
    std::string line = log.substr(at, end - at);
    at = end + 1;
    while (!line.empty() && line.back() == ' ') line.pop_back();
    if (line.empty() || line == "Conversion failed!") continue;
    if (line[0] == '[') {   // "[libx264 @ 0x55...] the reason"
      const std::size_t close = line.find("] ");
      if (close != std::string::npos && line.find(" @ ") < close) line = line.substr(close + 2);
    }
    last = line;
  }
  if (last.size() > 140) last = last.substr(0, 137) + "...";
  return last.empty() ? phrase("ffmpeg stopped without saying why") : phrase("ffmpeg said: {1}", {last});
}

// ── Names ───────────────────────────────────────────────────────────────────

// A name nobody has: "clip.mp4", then "clip (2).mp4". `taken` answers for the
// folder AND for the files other jobs in the queue are going to write.
inline std::string freeName(const std::string& stem, const std::string& extension,
                            const std::function<bool(const std::string&)>& taken) {
  const std::string tail = extension.empty() ? std::string() : "." + extension;
  std::string name = stem + tail;
  for (int n = 2; taken(name) && n < 10000; ++n) name = stem + " (" + std::to_string(n) + ")" + tail;
  return name;
}

// ── Settings as one line of text (presets, watch folders, the desk's file) ──

inline const char* token(Rate v) { return v == Rate::Quality ? "quality" : v == Rate::Bitrate ? "bitrate" : "auto"; }
inline const char* token(Shape v) {
  return v == Shape::Bars ? "bars" : v == Shape::Fill ? "fill" : v == Shape::Stretch ? "stretch" : "fit";
}
inline const char* token(Colour v) { return v == Colour::Sdr ? "sdr" : v == Colour::Hdr ? "hdr" : "auto"; }
inline const char* token(Depth v) { return v == Depth::Eight ? "8" : v == Depth::Ten ? "10" : "auto"; }
inline const char* token(Maker v) { return v == Maker::Card ? "card" : v == Maker::Cpu ? "cpu" : "auto"; }
inline const char* token(After v) { return v == After::Add ? "add" : v == After::File ? "file" : "switch"; }

// One setting by name, as ENCODESET and the text form both spell it. False
// (and nothing changed) when the name or the value is not one of ours.
inline bool setByName(Settings& s, const std::string& name, const std::string& raw) {
  const std::string v = lowered(raw);
  auto whole = [&v](int low, int high, int& out) {
    if (v.empty() || v.size() > 7 || v.find_first_not_of("0123456789") != std::string::npos) return false;
    const int n = std::atoi(v.c_str());
    if (n < low || n > high) return false;
    out = n;
    return true;
  };
  if (name == "goal") {
    if (v != "custom" && !goalById(v)) return false;
    s.goal = v;
    return true;
  }
  if (name == "format") {
    if (v == "auto" || v.empty()) { s.formatId.clear(); return true; }
    if (!formatById(v)) return false;
    s.formatId = v;
    return true;
  }
  if (name == "rate") {
    if (v == "auto") s.rate = Rate::Auto;
    else if (v == "quality") s.rate = Rate::Quality;
    else if (v == "bitrate") s.rate = Rate::Bitrate;
    else return false;
    return true;
  }
  if (name == "quality") return whole(0, 100, s.quality);
  if (name == "kbps") return whole(100, 400000, s.videoKbps);
  if (name == "audio") {
    if (v == "auto") { s.audioKbps = 0; return true; }
    return whole(0, 2000, s.audioKbps);
  }
  if (name == "fps") {
    if (v == "source" || v == "0") { s.fps = 0.0; return true; }
    if (v.empty() || v.find_first_not_of("0123456789.") != std::string::npos) return false;
    const double fps = deckboy::core::utils::finiteAtofD(v.c_str());
    if (fps < 1.0 || fps > 240.0) return false;
    s.fps = fps;
    return true;
  }
  if (name == "size") {
    if (v == "source") { s.width = s.height = 0; return true; }
    const std::size_t x = v.find('x');
    if (x == std::string::npos) return false;
    if ((v.substr(0, x) + v.substr(x + 1)).find_first_not_of("0123456789") != std::string::npos) return false;
    const int w = std::atoi(v.c_str()), h = std::atoi(v.c_str() + x + 1);
    if (w == 0 && h == 0) { s.width = s.height = 0; return true; }
    if (w < 16 || h < 16 || w > 16384 || h > 16384) return false;
    s.width = w;
    s.height = h;
    return true;
  }
  if (name == "shape") {
    if (v == "fit") s.shape = Shape::Fit;
    else if (v == "bars") s.shape = Shape::Bars;
    else if (v == "fill") s.shape = Shape::Fill;
    else if (v == "stretch") s.shape = Shape::Stretch;
    else return false;
    return true;
  }
  if (name == "colour" || name == "color") {
    if (v == "auto") s.colour = Colour::Auto;
    else if (v == "sdr") s.colour = Colour::Sdr;
    else if (v == "hdr") s.colour = Colour::Hdr;
    else return false;
    return true;
  }
  if (name == "depth") {
    if (v == "auto") s.depth = Depth::Auto;
    else if (v == "8") s.depth = Depth::Eight;
    else if (v == "10") s.depth = Depth::Ten;
    else return false;
    return true;
  }
  if (name == "maker") {
    if (v == "auto") s.maker = Maker::Auto;
    else if (v == "card" || v == "gpu") s.maker = Maker::Card;
    else if (v == "cpu") s.maker = Maker::Cpu;
    else return false;
    return true;
  }
  if (name == "after") {
    if (v == "switch") s.after = After::Switch;
    else if (v == "add") s.after = After::Add;
    else if (v == "file") s.after = After::File;
    else return false;
    return true;
  }
  if (name == "dir") {
    s.outputDir = raw;
    return true;
  }
  return false;
}

// "goal=play;format=;...;dir=<everything left>": the folder comes last because
// a path may hold any character at all.
inline std::string toText(const Settings& s) {
  std::string t = "goal=" + s.goal + ";format=" + (s.formatId.empty() ? "auto" : s.formatId) + ";rate=" + token(s.rate) +
                  ";quality=" + std::to_string(s.quality) + ";kbps=" + std::to_string(s.videoKbps) +
                  ";audio=" + std::to_string(s.audioKbps) + ";fps=" + (s.fps > 0.0 ? number(s.fps, 3) : "source") +
                  ";size=" + std::to_string(s.width) + "x" + std::to_string(s.height) + ";shape=" + token(s.shape) +
                  ";colour=" + token(s.colour) + ";depth=" + token(s.depth) + ";maker=" + token(s.maker) +
                  ";after=" + token(s.after);
  return t + ";dir=" + s.outputDir;
}

// Reads what toText wrote. A name or value from a newer Deckboy is skipped:
// the rest still means what it says.
inline Settings fromText(const std::string& text) {
  Settings s;
  std::size_t at = 0;
  while (at < text.size()) {
    const std::size_t eq = text.find('=', at);
    if (eq == std::string::npos) break;
    const std::string name = text.substr(at, eq - at);
    const std::size_t end = name == "dir" ? text.size() : std::min(text.size(), text.find(';', eq));
    setByName(s, name, text.substr(eq + 1, end - eq - 1));
    at = end + 1;
  }
  return s;
}

inline bool operator==(const Settings& a, const Settings& b) { return toText(a) == toText(b); }

// ── HDR to SDR, as a table ──────────────────────────────────────────────────

// One R'G'B' signal (0..1, BT.2020 primaries, PQ or HLG) to BT.709 at gamma
// 2.4: hdr::Converter's arithmetic, in doubles and with nothing rounded.
inline std::array<double, 3> hdrSignalToSdr(double r, double g, double b, hdr::Transfer transfer) {
  double c[3] = {r, g, b};
  if (transfer == hdr::Transfer::Pq) {
    for (double& v : c) v = hdr::pqToNits(v) / hdr::kReferenceWhiteNits;
  } else {
    for (double& v : c) v = hdr::hlgToScene(v);
    const double scene = std::max(0.0, 0.2627 * c[0] + 0.6780 * c[1] + 0.0593 * c[2]);
    const double k = hdr::kHlgDisplayPeakNits / hdr::kReferenceWhiteNits * std::pow(scene, 0.2);
    for (double& v : c) v *= k;
  }
  double out[3] = {1.6605 * c[0] - 0.5876 * c[1] - 0.0728 * c[2], -0.1246 * c[0] + 1.1329 * c[1] - 0.0083 * c[2],
                   -0.0182 * c[0] - 0.1006 * c[1] + 1.1187 * c[2]};
  for (double& v : out) v = std::max(0.0, v);
  const double top = std::max({out[0], out[1], out[2]});
  const double k = top > hdr::kKnee ? hdr::rolloff(top) / top : 1.0;
  return {std::pow(std::min(1.0, out[0] * k), 1.0 / 2.4), std::pow(std::min(1.0, out[1] * k), 1.0 / 2.4),
          std::pow(std::min(1.0, out[2] * k), 1.0 / 2.4)};
}

// The .cube text, red fastest. 65 steps a side: tools/media_encode_check.cpp
// measures how far it strays from the arithmetic.
inline std::string hdrCube(hdr::Transfer transfer, int side = 65) {
  std::string text = "TITLE \"Deckboy HDR to SDR\"\nLUT_3D_SIZE " + std::to_string(side) + "\n";
  text.reserve(static_cast<std::size_t>(side) * side * side * 27 + 64);
  char line[64];
  for (int b = 0; b < side; ++b) {
    for (int g = 0; g < side; ++g) {
      for (int r = 0; r < side; ++r) {
        const double top = side - 1;
        const auto v = hdrSignalToSdr(r / top, g / top, b / top, transfer);
        std::snprintf(line, sizeof(line), "%.6f %.6f %.6f\n", v[0], v[1], v[2]);
        text += line;
      }
    }
  }
  return text;
}

}  // namespace deckboy::encode
