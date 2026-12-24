// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// ============================================================================
// first_picture.hpp -- which of a file's video streams is its picture.
//
// The ffmpeg pipe maps the first one (0:v:0) and the probe describes the first
// one. av_find_best_stream takes the biggest, so a file with two pictures played
// one through the pipe and the other in-process, at the first one's size. The
// in-process readers all ask here instead. Cover art is passed over.
// ============================================================================

#pragma once

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
}

namespace deckboy::libav {

// The stream's index, or a negative number when there is no picture. `codec`,
// when given, is its decoder (null when this build has none).
inline int findPicture(AVFormatContext* fmt, const AVCodec** codec) {
  int first = -1;
  for (unsigned i = 0; i < fmt->nb_streams && first < 0; ++i) {
    const AVStream* st = fmt->streams[i];
    if (st->codecpar->codec_type == AVMEDIA_TYPE_VIDEO && !(st->disposition & AV_DISPOSITION_ATTACHED_PIC)) {
      first = static_cast<int>(i);
    }
  }
  return av_find_best_stream(fmt, AVMEDIA_TYPE_VIDEO, first, -1, codec, 0);
}

}  // namespace deckboy::libav
