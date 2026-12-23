// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

#include "engine/scratch_copy.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <thread>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/display.h>
#include <libavutil/mathematics.h>
#include <libavutil/pixdesc.h>
#include <libswscale/swscale.h>
}

namespace deckboy::engine {

namespace {

struct Copy {
  AVFormatContext* in = nullptr;
  AVFormatContext* out = nullptr;
  bool outOpened = false;
  AVCodecContext* dec = nullptr;
  AVCodecContext* enc = nullptr;
  SwsContext* sws = nullptr;
  AVFrame* frame = av_frame_alloc();
  AVFrame* scaled = av_frame_alloc();
  AVPacket* pkt = av_packet_alloc();
  AVPacket* encoded = av_packet_alloc();
  ~Copy() {
    if (out) {
      if (outOpened) avio_closep(&out->pb);
      avformat_free_context(out);
    }
    if (in) avformat_close_input(&in);
    avcodec_free_context(&dec);
    avcodec_free_context(&enc);
    sws_freeContext(sws);
    av_frame_free(&frame);
    av_frame_free(&scaled);
    av_packet_free(&pkt);
    av_packet_free(&encoded);
  }
};

bool isTurned(const AVStream* st) {
  const AVPacketSideData* dm = av_packet_side_data_get(st->codecpar->coded_side_data,
                                                       st->codecpar->nb_coded_side_data, AV_PKT_DATA_DISPLAYMATRIX);
  if (!dm || dm->size < 9 * sizeof(int32_t)) return false;
  const double turn = av_display_rotation_get(reinterpret_cast<const int32_t*>(dm->data));
  return std::isfinite(turn) && std::fabs(turn) > 1.0;
}

ScratchNeed needOf(const AVStream* st, std::string* why) {
  auto refuse = [&](const char* reason) {
    if (why) *why = reason;
    return ScratchNeed::Refused;
  };
  if (isTurned(st)) return refuse("this clip is stored sideways; convert it first");
  const AVCodecDescriptor* desc = avcodec_descriptor_get(st->codecpar->codec_id);
  if (desc && (desc->props & AV_CODEC_PROP_INTRA_ONLY)) return ScratchNeed::None;
  const AVPixFmtDescriptor* pix = av_pix_fmt_desc_get(static_cast<AVPixelFormat>(st->codecpar->format));
  if (pix && (pix->flags & AV_PIX_FMT_FLAG_ALPHA)) return refuse("a clip with transparency needs ProRes 4444 or HAP to scratch");
  if (st->codecpar->color_trc == AVCOL_TRC_SMPTE2084 || st->codecpar->color_trc == AVCOL_TRC_ARIB_STD_B67) {
    return refuse("an HDR clip needs ProRes to scratch");
  }
  return ScratchNeed::Copy;
}

}  // namespace

ScratchNeed scratchNeed(const std::string& source, std::string* why) {
  AVFormatContext* in = nullptr;
  if (avformat_open_input(&in, source.c_str(), nullptr, nullptr) < 0 || avformat_find_stream_info(in, nullptr) < 0) {
    if (in) avformat_close_input(&in);
    if (why) *why = "cannot open the file";
    return ScratchNeed::Refused;
  }
  const int v = av_find_best_stream(in, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
  ScratchNeed need = ScratchNeed::NoPicture;
  if (v >= 0 && !(in->streams[v]->disposition & AV_DISPOSITION_ATTACHED_PIC)) need = needOf(in->streams[v], why);
  avformat_close_input(&in);
  return need;
}

ScratchCopyResult makeScratchCopy(const std::string& source, const std::string& dest, int maxSide,
                                  std::atomic<double>* progress, std::atomic<bool>* cancel, std::string* why) {
  // Written beside its place and moved there whole, so a copy cut short (the
  // desk closed, the disk full) can never be taken for one.
  const std::string part = dest + ".part";
  auto fail = [&](const char* reason) {
    if (why) *why = reason;
    return ScratchCopyResult::Failed;
  };
  ScratchCopyResult result = [&]() -> ScratchCopyResult {
    Copy c;
    if (!c.frame || !c.scaled || !c.pkt || !c.encoded) return fail("out of memory");
    if (avformat_open_input(&c.in, source.c_str(), nullptr, nullptr) < 0) return fail("cannot open the file");
    if (avformat_find_stream_info(c.in, nullptr) < 0) return fail("cannot read the file's streams");
    const AVCodec* codec = nullptr;
    const int v = av_find_best_stream(c.in, AVMEDIA_TYPE_VIDEO, -1, -1, &codec, 0);
    if (v < 0 || !codec) return fail("no picture in the file");
    for (unsigned i = 0; i < c.in->nb_streams; ++i) {
      if (static_cast<int>(i) != v) c.in->streams[i]->discard = AVDISCARD_ALL;
    }
    AVStream* ist = c.in->streams[v];
    c.dec = avcodec_alloc_context3(codec);
    if (!c.dec || avcodec_parameters_to_context(c.dec, ist->codecpar) < 0) return fail("out of memory");
    c.dec->pkt_timebase = ist->time_base;
    // Half the machine at most: the show may be playing while this runs.
    const int threads = std::clamp(static_cast<int>(std::thread::hardware_concurrency()) / 2, 1, 6);
    c.dec->thread_count = threads;
    if (avcodec_open2(c.dec, codec, nullptr) < 0) return fail("no decoder for the picture");

    int w = c.dec->width, h = c.dec->height;
    if (w <= 0 || h <= 0) return fail("the picture has no size");
    const int side = std::max(w, h);
    if (maxSide > 0 && side > maxSide) {
      w = static_cast<int>(std::lround(static_cast<double>(w) * maxSide / side));
      h = static_cast<int>(std::lround(static_cast<double>(h) * maxSide / side));
    }
    w = std::max(2, w & ~1);
    h = std::max(2, h & ~1);

    const AVCodec* mjpeg = avcodec_find_encoder(AV_CODEC_ID_MJPEG);
    if (!mjpeg) return fail("this build has no JPEG encoder");
    c.enc = avcodec_alloc_context3(mjpeg);
    if (!c.enc) return fail("out of memory");
    c.enc->width = w;
    c.enc->height = h;
    c.enc->pix_fmt = AV_PIX_FMT_YUVJ420P;
    c.enc->color_range = AVCOL_RANGE_JPEG;
    c.enc->sample_aspect_ratio = c.dec->sample_aspect_ratio;
    c.enc->time_base = ist->time_base;
    c.enc->flags |= AV_CODEC_FLAG_QSCALE;
    c.enc->global_quality = FF_QP2LAMBDA * 3;   // as direction_inproc: no second generation to see
    c.enc->qmin = 2;
    c.enc->qmax = 4;
    c.enc->thread_count = threads;
    if (avcodec_open2(c.enc, mjpeg, nullptr) < 0) return fail("cannot start the JPEG encoder");
    c.scaled->format = AV_PIX_FMT_YUVJ420P;
    c.scaled->width = w;
    c.scaled->height = h;
    if (av_frame_get_buffer(c.scaled, 0) < 0) return fail("out of memory");

    if (avformat_alloc_output_context2(&c.out, nullptr, "mov", part.c_str()) < 0 || !c.out) return fail("cannot make the copy");
    AVStream* ov = avformat_new_stream(c.out, nullptr);
    if (!ov || avcodec_parameters_from_context(ov->codecpar, c.enc) < 0) return fail("cannot make the copy");
    ov->time_base = ist->time_base;
    ov->avg_frame_rate = ist->avg_frame_rate;
    if (avio_open(&c.out->pb, part.c_str(), AVIO_FLAG_WRITE) < 0) return fail("cannot write the copy");
    c.outOpened = true;
    // The clip's own ticks, so a frame has the same time in both files.
    AVDictionary* options = nullptr;
    av_dict_set_int(&options, "video_track_timescale", ist->time_base.den, 0);
    const int header = avformat_write_header(c.out, &options);
    av_dict_free(&options);
    if (header < 0) return fail("cannot start the copy");

    const double length = ist->duration > 0 ? static_cast<double>(ist->duration) * av_q2d(ist->time_base)
      : c.in->duration > 0 ? static_cast<double>(c.in->duration) / AV_TIME_BASE : 0.0;
    int64_t lastPts = AV_NOPTS_VALUE;
    long long written = 0;
    const char* problem = nullptr;

    auto drainEncoder = [&]() -> bool {
      while (avcodec_receive_packet(c.enc, c.encoded) == 0) {
        c.encoded->stream_index = ov->index;
        c.encoded->flags |= AV_PKT_FLAG_KEY;
        av_packet_rescale_ts(c.encoded, c.enc->time_base, ov->time_base);
        if (av_interleaved_write_frame(c.out, c.encoded) < 0) { problem = "the disk is full"; return false; }
        ++written;
      }
      return true;
    };
    auto takeFrame = [&](AVFrame* f) -> bool {
      int64_t ts = f->best_effort_timestamp != AV_NOPTS_VALUE ? f->best_effort_timestamp : f->pts;
      if (ts == AV_NOPTS_VALUE) ts = lastPts == AV_NOPTS_VALUE ? 0 : lastPts + 1;
      if (lastPts != AV_NOPTS_VALUE && ts <= lastPts) return true;
      lastPts = ts;
      // YUV420P, not YUVJ: the scaler renames the J formats inside itself, so a
      // context asked for with one never matches and is built again each frame.
      c.sws = sws_getCachedContext(c.sws, f->width, f->height, static_cast<AVPixelFormat>(f->format), w, h,
                                   AV_PIX_FMT_YUV420P, SWS_BILINEAR, nullptr, nullptr, nullptr);
      if (!c.sws || av_frame_make_writable(c.scaled) < 0) { problem = "cannot convert the picture"; return false; }
      // A JPEG IS BT.601, FULL RANGE, and every decoder takes it for that
      // whatever the clip was. So the clip's own matrix is converted here;
      // left alone, an HD clip's reds and greens shift in the copy.
      const int matrix = f->colorspace == AVCOL_SPC_UNSPECIFIED
        ? (f->height <= 576 ? SWS_CS_ITU601 : SWS_CS_ITU709) : static_cast<int>(f->colorspace);
      sws_setColorspaceDetails(c.sws, sws_getCoefficients(matrix), f->color_range == AVCOL_RANGE_JPEG ? 1 : 0,
                               sws_getCoefficients(SWS_CS_ITU601), 1, 0, 1 << 16, 1 << 16);
      sws_scale(c.sws, f->data, f->linesize, 0, f->height, c.scaled->data, c.scaled->linesize);
      c.scaled->pts = ts;
      c.scaled->quality = c.enc->global_quality;
      if (avcodec_send_frame(c.enc, c.scaled) < 0) { problem = "the JPEG encoder refused a frame"; return false; }
      if (progress && length > 0.0) {
        progress->store(std::clamp(static_cast<double>(ts) * av_q2d(ist->time_base) / length, 0.0, 0.99));
      }
      return drainEncoder();
    };
    auto drainDecoder = [&]() -> bool {
      while (avcodec_receive_frame(c.dec, c.frame) == 0) {
        const bool ok = takeFrame(c.frame);
        av_frame_unref(c.frame);
        if (!ok) return false;
      }
      return true;
    };

    while (av_read_frame(c.in, c.pkt) >= 0) {
      if (cancel && cancel->load()) return ScratchCopyResult::Cancelled;
      if (c.pkt->stream_index == v) avcodec_send_packet(c.dec, c.pkt);
      av_packet_unref(c.pkt);
      if (!drainDecoder()) return fail(problem);
    }
    avcodec_send_packet(c.dec, nullptr);
    if (!drainDecoder()) return fail(problem);
    avcodec_send_frame(c.enc, nullptr);
    if (!drainEncoder()) return fail(problem);
    if (written == 0) return fail("no picture came out of the file");
    if (av_write_trailer(c.out) < 0) return fail("cannot finish the copy");
    return ScratchCopyResult::Done;
  }();
  if (result == ScratchCopyResult::Done) {
    std::remove(dest.c_str());
    if (std::rename(part.c_str(), dest.c_str()) != 0) {
      result = fail("cannot write the copy");
    } else if (progress) {
      progress->store(1.0);
    }
  }
  if (result != ScratchCopyResult::Done) std::remove(part.c_str());
  return result;
}

}  // namespace deckboy::engine
