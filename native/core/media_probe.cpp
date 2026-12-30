// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// media_probe.cpp — see media_probe.hpp. Moved here from main.cpp unchanged.

#include "core/media_probe.hpp"

#include <algorithm>
#include <array>
#include <iterator>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <utility>
#include <vector>

#include "core/file_look.hpp"   // runDetached
#include "core/subprocess.hpp"
#include "core/utils.hpp"
#include "platform/pdf_import.hpp"

#if DECKBOY_INPROC_DECODE
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/display.h>
#include <libavutil/pixdesc.h>
}
#include <cmath>
#endif

namespace deckboy::core::media {

namespace fs = dbfs;
using namespace deckboy::core::utils;

bool isImagePath(const fs::path& path) {
  std::string ext = path.extension().string();
  std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char ch) {
    return static_cast<char>(std::tolower(ch));
  });
  // Sized by its contents, not by hand. Written as std::array<std::string, 12>
  // with eleven entries, the twelfth was an EMPTY string -- so every file with
  // no extension (a README, a LICENSE) counted as a still, and a dropped folder
  // or a watch folder imported it as a cue that could not be read.
  static const std::string kImageExts[] = {
    ".png", ".jpg", ".jpeg", ".webp", ".bmp", ".gif", ".tif", ".tiff", ".avif",
    // Apple stills. An iPhone photo is HEIC (a single-frame "Main Still
    // Picture" HEVC in a HEIF container); without these it was classified as a
    // VIDEO cue and the transport waited forever for a stream that only ever
    // yields one frame — the "clip stuck loading" an operator hits the first
    // time they drop a photo straight off a phone. ffmpeg decodes HEIC/HEIF on
    // every platform, and the still path already uses ffmpeg, so this works
    // everywhere, not just macOS.
    ".heic", ".heif"
  };
  return std::find(std::begin(kImageExts), std::end(kImageExts), ext) != std::end(kImageExts);
}

// A MIDI FILE IS NOT AUDIO, whatever the folder it lives in says. It carries
// no sound at all -- it is a score, and what it needs is an instrument on the
// other end of a cable. Classed as audio it would be handed to the decoder,
// which would find no stream and rack a silent cue that looks broken.
//
// THE EXTENSION IS ONLY THE FIRST QUESTION. The bytes are checked for MThd
// before a cue is made, because a .mid that is really something else should be
// refused rather than played as nothing.
bool isMidiFilePath(const fs::path& path) {
  std::string ext = path.extension().string();
  std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char ch) {
    return static_cast<char>(std::tolower(ch));
  });
  return ext == ".mid" || ext == ".midi" || ext == ".smf";
}

bool isAudioPath(const fs::path& path) {
  std::string ext = path.extension().string();
  std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char ch) {
    return static_cast<char>(std::tolower(ch));
  });
  static const std::array<std::string, 10> kAudioExts {
    ".mp3", ".wav", ".flac", ".aac", ".ogg", ".oga", ".m4a", ".opus", ".wma", ".aiff"
  };
  return std::find(kAudioExts.begin(), kAudioExts.end(), ext) != kAudioExts.end();
}

// True for files we accept when a folder is dropped/imported (video/image/audio).
bool isAcceptableMediaPath(const fs::path& path) {
  if (isImagePath(path) || isAudioPath(path)) {
    return true;
  }
  // A PDF is acceptable to IMPORT even though it never becomes a cue itself --
  // importPaths turns it into one still per page. Without this, dropping a
  // folder of show material silently skipped the slide decks in it.
  if (deckboy::platform::isPdfDocumentPath(path)) {
    return true;
  }
  std::string ext = path.extension().string();
  std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char ch) {
    return static_cast<char>(std::tolower(ch));
  });
  static const std::array<std::string, 14> kVideoExts {
    ".mp4", ".mov", ".mkv", ".avi", ".webm", ".m4v", ".mpg", ".mpeg",
    ".wmv", ".flv", ".ogv", ".ts", ".m2ts", ".mxf"
  };
  return std::find(kVideoExts.begin(), kVideoExts.end(), ext) != kVideoExts.end();
}

bool isDeskImportablePath(const fs::path& path) {
  return isAcceptableMediaPath(path) || isMidiFilePath(path) ||
         deckboy::platform::isPresentationDocumentPath(path);
}

std::optional<double> parseFps(const std::string& rate) {
  auto slash = rate.find('/');
  if (slash == std::string::npos) {
    return std::nullopt;
  }
  try {
    double numerator = std::stod(rate.substr(0, slash));
    double denominator = std::stod(rate.substr(slash + 1));
    if (denominator == 0.0) {
      return std::nullopt;
    }
    return numerator / denominator;
  } catch (...) {
    return std::nullopt;
  }
}

#if DECKBOY_INPROC_DECODE
namespace {

// THE SAME ANSWER WITHOUT FFPROBE. Deckboy Mini's own download carries the
// ffmpeg libraries it decodes with but not the ffprobe program (a full one is
// bigger than the rest of Mini put together), so it asks the libraries
// directly. The answer is written in ffprobe's own key=value lines, so the one
// parser below reads both and a clip comes out the same Cue either way.
struct InProcessProbe {
  std::string text;
  int rotation = 0;
};

std::optional<InProcessProbe> probeInProcess(const fs::path& mediaPath) {
  const auto u8 = mediaPath.u8string();
  const std::string name(u8.begin(), u8.end());  // libav takes UTF-8 on every platform
  AVFormatContext* fmt = nullptr;
  if (avformat_open_input(&fmt, name.c_str(), nullptr, nullptr) < 0) {
    return std::nullopt;
  }
  if (avformat_find_stream_info(fmt, nullptr) < 0) {
    avformat_close_input(&fmt);
    return std::nullopt;
  }
  InProcessProbe probe;
  std::string& out = probe.text;
  bool rotationTaken = false;
  for (unsigned i = 0; i < fmt->nb_streams; ++i) {
    const AVStream* st = fmt->streams[i];
    const AVCodecParameters* par = st->codecpar;
    const char* type = av_get_media_type_string(par->codec_type);
    out += std::string("codec_type=") + (type ? type : "unknown") + "\n";
    out += std::string("codec_name=") + avcodec_get_name(par->codec_id) + "\n";
    if (par->codec_type == AVMEDIA_TYPE_VIDEO) {
      out += "width=" + std::to_string(par->width) + "\n";
      out += "height=" + std::to_string(par->height) + "\n";
      out += "r_frame_rate=" + std::to_string(st->r_frame_rate.num) + "/" +
             std::to_string(st->r_frame_rate.den) + "\n";
      out += "nb_frames=" + std::to_string(st->nb_frames) + "\n";
      if (const char* pix = av_get_pix_fmt_name(static_cast<AVPixelFormat>(par->format))) {
        out += std::string("pix_fmt=") + pix + "\n";
      }
      if (!rotationTaken) {
        rotationTaken = true;
        const AVPacketSideData* sd = av_packet_side_data_get(
          par->coded_side_data, par->nb_coded_side_data, AV_PKT_DATA_DISPLAYMATRIX);
        if (sd && sd->size >= 9 * sizeof(int32_t)) {
          const double rot = av_display_rotation_get(reinterpret_cast<const int32_t*>(sd->data));
          if (std::isfinite(rot)) probe.rotation = static_cast<int>(std::lround(rot));
        }
      }
    } else if (par->codec_type == AVMEDIA_TYPE_AUDIO) {
      out += "channels=" + std::to_string(par->ch_layout.nb_channels) + "\n";
      out += "sample_rate=" + std::to_string(par->sample_rate) + "\n";
    }
  }
  if (fmt->duration != AV_NOPTS_VALUE && fmt->duration > 0) {
    out += "duration=" + std::to_string(static_cast<double>(fmt->duration) / AV_TIME_BASE) + "\n";
  }
  if (fmt->iformat && fmt->iformat->name) {
    out += std::string("format_name=") + fmt->iformat->name + "\n";
  }
  if (fmt->pb) {
    const int64_t size = avio_size(fmt->pb);
    if (size > 0) out += "size=" + std::to_string(size) + "\n";
  }
  // A PHOTO keeps its orientation in EXIF, which arrives on the decoded frame,
  // never the stream: without this a phone's portrait photo came in at its
  // stored (sideways) size and was drawn stretched (2026-11-26). Pictures
  // only (the image demuxers): one frame decoded, its side data read.
  const std::string demuxer = fmt->iformat && fmt->iformat->name ? fmt->iformat->name : "";
  const bool picture = demuxer == "image2" || demuxer.find("_pipe") != std::string::npos;
  if (probe.rotation == 0 && picture) {
    const int vi = av_find_best_stream(fmt, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
    const AVCodec* codec = vi >= 0 ? avcodec_find_decoder(fmt->streams[vi]->codecpar->codec_id) : nullptr;
    AVCodecContext* ctx = codec ? avcodec_alloc_context3(codec) : nullptr;
    AVPacket* packet = av_packet_alloc();
    AVFrame* frame = av_frame_alloc();
    if (ctx && packet && frame && avcodec_parameters_to_context(ctx, fmt->streams[vi]->codecpar) >= 0 &&
        avcodec_open2(ctx, codec, nullptr) >= 0) {
      bool got = false;
      while (!got && av_read_frame(fmt, packet) >= 0) {
        if (packet->stream_index == vi && avcodec_send_packet(ctx, packet) >= 0) {
          got = avcodec_receive_frame(ctx, frame) == 0;
        }
        av_packet_unref(packet);
      }
      if (!got) {
        avcodec_send_packet(ctx, nullptr);
        got = avcodec_receive_frame(ctx, frame) == 0;
      }
      if (got) {
        if (const AVFrameSideData* sd = av_frame_get_side_data(frame, AV_FRAME_DATA_DISPLAYMATRIX);
            sd && sd->size >= 9 * sizeof(int32_t)) {
          const double rot = av_display_rotation_get(reinterpret_cast<const int32_t*>(sd->data));
          if (std::isfinite(rot)) probe.rotation = static_cast<int>(std::lround(rot));
        }
      }
    }
    av_frame_free(&frame);
    av_packet_free(&packet);
    avcodec_free_context(&ctx);
  }
  avformat_close_input(&fmt);
  return probe;
}

}  // namespace
#endif

std::optional<std::vector<AudioStreamInfo>> probeAudioStreams(const fs::path& path) {
  auto text = readAllText({"ffprobe", "-v", "error", "-select_streams", "a",
    "-show_entries", "stream=index,channels,sample_rate,start_time,duration,channel_layout:stream_tags=title,handler_name",
    "-of", "default", path.string()});
  std::vector<AudioStreamInfo> result;
  if (text) {
    AudioStreamInfo current;
    bool inside = false;
    for (const auto& line : splitLines(*text)) {
      if (line == "[STREAM]") { current = {}; inside = true; continue; }
      if (line == "[/STREAM]") { if (inside) result.push_back(current); inside = false; continue; }
      const auto at = line.find('=');
      if (!inside || at == std::string::npos) continue;
      const auto key = line.substr(0, at), value = line.substr(at + 1);
      if (key == "index") current.index = std::atoi(value.c_str());
      else if (key == "channels") current.channels = std::atoi(value.c_str());
      else if (key == "sample_rate") current.sampleRate = std::atoi(value.c_str());
      else if (key == "start_time") current.startSeconds = std::atof(value.c_str());
      else if (key == "duration") current.durationSeconds = std::atof(value.c_str());
      else if (key == "channel_layout") current.layout = value;
      else if (key == "TAG:title" || (key == "TAG:handler_name" && current.name.empty())) current.name = value;
    }
    return result;
  }
#if DECKBOY_INPROC_DECODE
  AVFormatContext* fmt = nullptr;
  const auto u8 = path.u8string();
  const std::string name(u8.begin(), u8.end());
  if (avformat_open_input(&fmt, name.c_str(), nullptr, nullptr) < 0) return std::nullopt;
  if (avformat_find_stream_info(fmt, nullptr) < 0) {
    avformat_close_input(&fmt); return std::nullopt;
  }
  for (unsigned i = 0; i < fmt->nb_streams; ++i) {
    const auto* st = fmt->streams[i];
    if (st->codecpar->codec_type != AVMEDIA_TYPE_AUDIO) continue;
    AudioStreamInfo info;
    info.index = static_cast<int>(i); info.channels = st->codecpar->ch_layout.nb_channels;
    info.sampleRate = st->codecpar->sample_rate;
    if (st->start_time != AV_NOPTS_VALUE) info.startSeconds = st->start_time * av_q2d(st->time_base);
    if (st->duration != AV_NOPTS_VALUE) info.durationSeconds = st->duration * av_q2d(st->time_base);
    char layout[128] {};
    av_channel_layout_describe(&st->codecpar->ch_layout, layout, sizeof(layout)); info.layout = layout;
    auto* title = av_dict_get(st->metadata, "title", nullptr, 0);
    if (!title) title = av_dict_get(st->metadata, "handler_name", nullptr, 0);
    if (title) info.name = title->value;
    result.push_back(std::move(info));
  }
  avformat_close_input(&fmt);
  return result;
#else
  return std::nullopt;
#endif
}

std::optional<std::vector<AudioStreamInfo>> probeAudioStreamsWithin(const fs::path& path, double seconds) {
  auto asked = deckboy::core::runDetached([path]() { return probeAudioStreams(path); });
  if (asked.wait_for(std::chrono::duration<double>(seconds)) != std::future_status::ready) return std::nullopt;
  try {
    return asked.get();
  } catch (...) {
    return std::nullopt;
  }
}

std::optional<Cue> probeCue(const fs::path& mediaPath) {
  auto output = readAllText({
    "ffprobe",
    "-v",
    "error",
    "-show_entries",
    // nb_frames is here for one reason: telling an animated GIF from a still
    // one. Duration cannot do it -- a two-frame GIF runs for under a tenth of
    // a second, which is indistinguishable from the 0.04 a single frame
    // reports -- and the difference decides whether the cue moves or freezes.
    "format=duration,format_name,size:stream=codec_type,codec_name,width,height,r_frame_rate,channels,sample_rate,nb_frames,pix_fmt",
    "-of",
    "default=noprint_wrappers=1",
    mediaPath.string()
  });

  std::optional<int> inProcessRotation;
#if DECKBOY_INPROC_DECODE
  if (!output) {
    if (auto probe = probeInProcess(mediaPath)) {
      output = std::move(probe->text);
      inProcessRotation = probe->rotation;
    }
  }
#endif
  if (!output) {
    return std::nullopt;
  }

  Cue cue;
  cue.path = mediaPath.string();
  cue.name = mediaPath.stem().string();
  cue.kind = isImagePath(mediaPath) ? CueKind::Image
           : isAudioPath(mediaPath) ? CueKind::Audio
           : CueKind::Video;
  cue.fps = cue.kind == CueKind::Image ? 0.0 : 30.0;

  // ffprobe may emit codec_name before or after codec_type depending on version/format.
  // Buffer the codec_name and apply it once we know the stream's codec_type.
  std::string lastCodecType;
  std::string pendingCodecName;
  bool pendingApplied = false;
  // Keep one coherent description of the first picture and sound streams.
  // Subsequent streams contribute to track counts, not the first stream's
  // dimensions/rate/alpha or the initially selected sound track's format.
  int videoTrackCount = 0;
  // Frames in the video stream, for the animated-GIF test below. A local
  // rather than a Cue field: nothing else wants it, and a field nothing reads
  // is the shape of problem the reachability audit exists to catch.
  long videoStreamFrames = 0;
  auto tryApplyCodec = [&]() {
    if (pendingCodecName.empty() || lastCodecType.empty() || pendingApplied) return;
    pendingApplied = true;
    if (lastCodecType == "video" && videoTrackCount == 1 && cue.videoCodec.empty()) {
      cue.videoCodec = pendingCodecName;
    } else if (lastCodecType == "audio") {
      if (cue.audioTrackCount == 1 && cue.audioCodec.empty()) { cue.audioCodec = pendingCodecName; }
      cue.hasAudio = true;
    } else if (lastCodecType == "subtitle" && cue.subtitleStreamId.empty()) {
      cue.subtitleStreamId = "0:s:0";
    }
  };
  for (const auto& line : splitLines(*output)) {
    auto sep = line.find('=');
    if (sep == std::string::npos) {
      continue;
    }
    std::string key = line.substr(0, sep);
    std::string value = line.substr(sep + 1);

    if (key == "pix_fmt" && lastCodecType == "video" && videoTrackCount == 1 && !cue.sourceHasAlpha) {
      // A format with an alpha channel: yuva*, rgba*, bgra*, argb, abgr,
      // gbrap*, ya8, ya16*.
      cue.sourceHasAlpha = value.rfind("yuva", 0) == 0 || value.rfind("rgba", 0) == 0 ||
                           value.rfind("bgra", 0) == 0 || value == "argb" || value == "abgr" ||
                           value.rfind("gbrap", 0) == 0 || value.rfind("ya8", 0) == 0 ||
                           value.rfind("ya16", 0) == 0;
      continue;
    }
    if (key == "codec_type") {
      // If the previous stream's pair was already applied, this codec_type
      // marks a new stream — clear any stale pendingCodecName left over from
      // the previous stream so we don't mis-pair (e.g. audio-first mp4 where
      // codec_name=h264 arrives while lastCodecType is still "audio").
      if (pendingApplied) {
        pendingCodecName.clear();
        pendingApplied = false;
      }
      lastCodecType = value;
      if (value == "video") {
        ++videoTrackCount;
      } else if (value == "audio") {
        ++cue.audioTrackCount;   // every sound track, so a player can offer the others
        // A missing channels field must not shift every subsequent ordinal.
        cue.audioStreamChannels.push_back(0);
      } else if (value == "subtitle") {
        ++cue.subtitleTrackCount;
      }
      tryApplyCodec();
    } else if (key == "codec_name") {
      // Symmetric: if the previous stream was paired, this codec_name is a
      // new stream boundary — clear the stale lastCodecType.
      if (pendingApplied) {
        lastCodecType.clear();
      }
      pendingCodecName = value;
      pendingApplied = false;
      tryApplyCodec();
    } else if (key == "width") {
      if (lastCodecType == "video" && videoTrackCount == 1 && cue.width == 0) {
        cue.width = std::max(0, std::atoi(value.c_str()));
      }
    } else if (key == "height") {
      if (lastCodecType == "video" && videoTrackCount == 1 && cue.height == 0) {
        cue.height = std::max(0, std::atoi(value.c_str()));
      }
    } else if (key == "r_frame_rate" && lastCodecType == "video" && videoTrackCount == 1 && cue.kind == CueKind::Video) {
      auto fps = parseFps(value);
      if (fps && *fps > 1.0) {
        cue.fps = *fps;
      }
    } else if (key == "channels" && lastCodecType == "audio" && !cue.audioStreamChannels.empty()) {
      const int channels = std::max(0, std::atoi(value.c_str()));
      cue.audioStreamChannels.back() = channels;
      if (cue.audioTrackCount == 1) { cue.audioChannels = channels; }
    } else if (key == "sample_rate" && lastCodecType == "audio" && cue.audioTrackCount == 1) {
      cue.audioSampleRate = std::max(0, std::atoi(value.c_str()));
    } else if (key == "nb_frames" && lastCodecType == "video" && videoTrackCount == 1) {
      // "N/A" for anything the demuxer cannot count without decoding, which is
      // most formats. A GIF is one of the few that reports honestly, and it is
      // the only one this is asked about.
      videoStreamFrames = std::strtol(value.c_str(), nullptr, 10);
    } else if (key == "duration" && (cue.kind == CueKind::Video || cue.duration == 0.0)) {
      double d = std::atof(value.c_str());
      if (d > 0.0) cue.duration = d;
    } else if (key == "format_name") {
      cue.formatName = value;
    } else if (key == "size") {
      cue.sizeBytes = static_cast<std::uintmax_t>(std::strtoull(value.c_str(), nullptr, 10));
    }
  }

  // Detect rotation from side_data (phone videos) and swap width/height if needed
  if (inProcessRotation) {
    const int rot = std::abs(*inProcessRotation);
    if (rot == 90 || rot == 270) {
      std::swap(cue.width, cue.height);
    }
  } else if (cue.width > 0 && cue.height > 0 && !cue.videoCodec.empty()) {
    auto sideData = readAllText({
      "ffprobe", "-v", "error", "-select_streams", "v:0",
      "-show_entries", "stream_side_data=rotation",
      "-of", "default=noprint_wrappers=1",
      mediaPath.string()
    });
    bool rotationFound = false;
    if (sideData) {
      for (const auto& line : splitLines(*sideData)) {
        auto sep = line.find('=');
        if (sep != std::string::npos && line.substr(0, sep) == "rotation") {
          rotationFound = true;
          int rot = std::abs(std::atoi(line.substr(sep + 1).c_str()));
          if (rot == 90 || rot == 270) {
            std::swap(cue.width, cue.height);
          }
        }
      }
    }
    // A PHOTO keeps its orientation in EXIF, which ffmpeg reports on the
    // decoded FRAME, never the stream: a phone's portrait photo (stored
    // sideways, marked to turn) came in at its stored size, the ffmpeg
    // program turned it upright, and the picture was squeezed into the
    // sideways size -- stretched (2026-11-26). Pictures only: one frame.
    if (!rotationFound && cue.kind == CueKind::Image) {
      auto frameData = readAllText({
        "ffprobe", "-v", "error", "-select_streams", "v:0",
        "-read_intervals", "%+#1", "-show_frames",
        "-show_entries", "frame_side_data=rotation",
        "-of", "default=noprint_wrappers=1",
        mediaPath.string()
      });
      if (frameData) {
        for (const auto& line : splitLines(*frameData)) {
          auto sep = line.find('=');
          if (sep != std::string::npos && line.substr(0, sep) == "rotation") {
            int rot = std::abs(std::atoi(line.substr(sep + 1).c_str()));
            if (rot == 90 || rot == 270) {
              std::swap(cue.width, cue.height);
            }
            break;
          }
        }
      }
    }
  }

  // Auto-detect audio-only: no video stream but has audio
  if (cue.videoCodec.empty() && cue.hasAudio) {
    cue.kind = CueKind::Audio;
    // Audio cues don't have video dimensions — give them nominal size
    if (cue.width <= 0) cue.width = 1;
    if (cue.height <= 0) cue.height = 1;
  }
  // AN ANIMATED GIF IS A MOVING PICTURE.
  //
  // .gif sits in the image extensions, which is right for the still ones and
  // wrong for the rest: an animated GIF came in as an Image cue, which decodes
  // exactly one frame, so it went to air as a frozen first frame with nothing
  // said. Slide decks arrive full of them.
  //
  // Decided by what the FILE contains rather than by its extension, which is
  // the same correction the audio-only branch above makes: a GIF reporting
  // more than one frame is a video cue, and ffmpeg decodes it as one. A
  // single-frame GIF stays a still, so nothing that already worked changes.
  if (cue.kind == CueKind::Image && cue.videoCodec == "gif" && videoStreamFrames > 1) {
    cue.kind = CueKind::Video;
    if (cue.fps <= 0.0) {
      cue.fps = 30.0;
    }
  }
  if (cue.width <= 0 || cue.height <= 0) {
    return std::nullopt;
  }
  if ((cue.kind == CueKind::Video || cue.kind == CueKind::Audio) && cue.duration <= 0.0) {
    cue.duration = 0.0;
  }
  return cue;
}

std::string extractEmbeddedSubtitleSrt(const std::string& mediaPath, const std::string& streamId) {
  const std::string mapArg = streamId.empty() ? "0:s:0" : streamId;
  auto result = readAllText({"ffmpeg", "-v", "error", "-i", mediaPath, "-map", mapArg, "-f", "srt", "pipe:1"});
  return result.value_or("");
}

}  // namespace deckboy::core::media
