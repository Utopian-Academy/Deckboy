// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
#pragma once

#include <cstring>

extern "C" {
#include <libavutil/frame.h>
#include <libavutil/pixdesc.h>
#include <libswscale/swscale.h>
}

namespace deckboy::engine {

// A JPEG is BT.601, full range. Request YUVJ420P explicitly: same-size,
// same-matrix YUV420P can skip limited->full expansion even with an
// explicitly configured scaler. Cache ourselves because swscale internally
// renames YUVJ formats, defeating getCachedContext for those formats.
class JpegScaler {
 public:
  JpegScaler() = default;
  JpegScaler(const JpegScaler&) = delete;
  JpegScaler& operator=(const JpegScaler&) = delete;
  ~JpegScaler() { sws_freeContext(ctx_); }

  bool convert(const AVFrame& src, AVFrame& dst, AVColorSpace streamSpace, AVColorRange streamRange) {
    const auto format = static_cast<AVPixelFormat>(src.format);
    const auto space = src.colorspace != AVCOL_SPC_UNSPECIFIED ? src.colorspace : streamSpace;
    int matrix = src.height <= 576 ? SWS_CS_ITU601 : SWS_CS_ITU709;
    switch (space) {
      case AVCOL_SPC_BT709: matrix = SWS_CS_ITU709; break;
      case AVCOL_SPC_FCC: matrix = SWS_CS_FCC; break;
      case AVCOL_SPC_BT470BG:
      case AVCOL_SPC_SMPTE170M: matrix = SWS_CS_ITU601; break;
      case AVCOL_SPC_SMPTE240M: matrix = SWS_CS_SMPTE240M; break;
      case AVCOL_SPC_BT2020_NCL: matrix = SWS_CS_BT2020; break;
      default: break;
    }
    const auto range = src.color_range != AVCOL_RANGE_UNSPECIFIED ? src.color_range : streamRange;
    const AVPixFmtDescriptor* desc = av_pix_fmt_desc_get(format);
    const bool full = range == AVCOL_RANGE_JPEG ||
      (range == AVCOL_RANGE_UNSPECIFIED && desc &&
       ((desc->flags & AV_PIX_FMT_FLAG_RGB) || std::strncmp(desc->name, "yuvj", 4) == 0));
    if (!ctx_ || src.width != sw_ || src.height != sh_ || dst.width != dw_ || dst.height != dh_ ||
        format != format_ || matrix != matrix_ || full != full_) {
      sws_freeContext(ctx_);
      ctx_ = sws_getContext(src.width, src.height, format, dst.width, dst.height,
                            AV_PIX_FMT_YUVJ420P, SWS_BILINEAR, nullptr, nullptr, nullptr);
      if (!ctx_) {
        return false;
      }
      if (sws_setColorspaceDetails(ctx_, sws_getCoefficients(matrix), full ? 1 : 0,
                                   sws_getCoefficients(SWS_CS_ITU601), 1, 0, 1 << 16, 1 << 16) < 0) {
        sws_freeContext(ctx_);
        ctx_ = nullptr;
        return false;
      }
      sw_ = src.width; sh_ = src.height; dw_ = dst.width; dh_ = dst.height;
      format_ = format; matrix_ = matrix; full_ = full;
    }
    if (av_frame_make_writable(&dst) < 0) {
      return false;
    }
    dst.color_range = AVCOL_RANGE_JPEG;
    dst.colorspace = AVCOL_SPC_SMPTE170M;
    return sws_scale(ctx_, src.data, src.linesize, 0, src.height, dst.data, dst.linesize) > 0;
  }

 private:
  SwsContext* ctx_ = nullptr;
  int sw_ = 0, sh_ = 0, dw_ = 0, dh_ = 0;
  AVPixelFormat format_ = AV_PIX_FMT_NONE;
  int matrix_ = 0;
  bool full_ = false;
};

}  // namespace deckboy::engine
