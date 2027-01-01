// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
#pragma once
#include <string>
#include <vector>

namespace deckboy::core::recording_audio {
// Appends the arguments AFTER the caller's explicit -f s16le or -f lavfi.
// Raw PCM already has a known format, sample rate and channel count. FFmpeg's
// default stream-info probe can wait for more PCM than the bounded file writer
// can enqueue while the video input is not draining. On POSIX FIFOs this
// stopped a 30fps recording after two pictures and ten audio chunks. The
// input-local minimum probe plus nonzero minimum analysis duration avoids
// waiting for the default automatic analysis period; never apply to files
// being decoded or to unknown formats. 0 would select FFmpeg's auto duration.
inline void appendInput(std::vector<std::string>& args, const std::string& path,
                        bool boundedFileFifoProbe) {
  if (path.empty()) {
    // lavfi's rate and layout belong inside the graph, not in input options.
    args.insert(args.end(), {"-i", "anullsrc=r=48000:cl=stereo"});
    return;
  }
  args.insert(args.end(), {"-ar", "48000", "-ac", "2"});
  if (boundedFileFifoProbe) {
    args.insert(args.end(), {"-probesize", "32", "-analyzeduration", "1"});
  }
  args.insert(args.end(), {"-i", path});
}
// The reconciled release-test baseline already limited probing on all real
// pipes. Preserve its exact argument order/values except for POSIX FILE,
// where nonzero analyzeduration fixes the independently reproduced stall.
inline void appendReleaseInput(std::vector<std::string>& args, const std::string& path,
                               bool boundedFileFifoProbe) {
  if (path.empty()) {
    appendInput(args, path, false);
    return;
  }
  args.insert(args.end(), {"-probesize", "32", "-analyzeduration",
                           boundedFileFifoProbe ? "1" : "0",
                           "-ar", "48000", "-ac", "2", "-i", path});
}
} // namespace deckboy::core::recording_audio
