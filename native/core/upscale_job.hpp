// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// ============================================================================
// upscale_job.hpp -- the steps that make a SHARPER, BIGGER COPY of a video cue
// with Real-ESRGAN (github.com/xinntao/Real-ESRGAN, BSD-3-Clause; its portable
// realesrgan-ncnn-vulkan build is MIT and runs on any Vulkan graphics card).
// No I/O here: the encoder queue runs the steps (app_media_convert.ipp).
//
// Three steps, because the upscaler reads and writes pictures, not video:
//   1. ffmpeg writes every frame of the file as a PNG into workDir/in.
//   2. The upscaler turns that folder into workDir/out at 2, 3 or 4 times.
//   3. ffmpeg joins workDir/out at the file's own rate, takes the sound from
//      the original untouched, and scales to the TARGET when the model's
//      factor overshoots it.
//
// THE TARGET is the source times the scale asked for, held inside 3840x2160
// (a 1080p file asked for 4x comes out 4K, not 8K: past UHD the file only
// grows). Sizes are even, for 4:2:0.
//
// TWO MODELS. "general" is realesrgan-x4plus, trained on photographs and
// film: it only works at 4x, so 2x and 3x are made at 4x and scaled down,
// which still keeps the detail it made. "animation" is
// realesr-animevideov3, small and fast, made for drawn pictures, at 2, 3 or 4.
// ============================================================================

#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace deckboy::core {

struct UpscaleInput {
  std::string source;      // the cue's file
  std::string dest;        // the copy to write (.mp4)
  std::string workDir;     // the frames go here; emptied by the caller after
  std::string tool;        // realesrgan-ncnn-vulkan, a full path
  std::string modelDir;    // its "models" folder
  std::string model = "general";   // "general" or "animation"
  int scale = 2;           // 2, 3 or 4
  int width = 0;           // the source's picture, probed
  int height = 0;
  double fps = 30.0;
  double seconds = 0.0;    // its length, for the frame count and the disk estimate
  bool audio = true;
  int maxWidth = 3840;
  int maxHeight = 2160;
};

struct UpscalePlan {
  // In order: extract, upscale, join. The upscale step's progress is the
  // count of files in outDir against the count in inDir.
  std::vector<std::vector<std::string>> steps;
  std::string inDir, outDir;
  std::string modelName;   // what the upscaler is told (-n)
  int modelScale = 4;      // what it makes (-s)
  int targetWidth = 0, targetHeight = 0;
  long long frames = 0;    // about how many
  // About how much the frames take on disk at the worst moment (both folders
  // full), so the caller can refuse a job the drive cannot hold.
  std::uint64_t diskBytes = 0;
  std::string problem;     // why there is no plan, else empty
};

inline std::string upscaleNumber(double v) {
  char buf[32];
  std::snprintf(buf, sizeof(buf), "%.6f", v);
  return buf;
}

// The target for a source of w x h asked for `scale`: within the limit, the
// aspect kept, even.
inline void upscaleTarget(int w, int h, int scale, int maxW, int maxH, int& outW, int& outH) {
  double tw = static_cast<double>(w) * scale, th = static_cast<double>(h) * scale;
  const double fit = std::min({1.0, maxW / std::max(1.0, tw), maxH / std::max(1.0, th)});
  tw *= fit;
  th *= fit;
  outW = std::max(2, static_cast<int>(std::lround(tw / 2.0)) * 2);
  outH = std::max(2, static_cast<int>(std::lround(th / 2.0)) * 2);
}

inline UpscalePlan planUpscale(const UpscaleInput& in) {
  UpscalePlan plan;
  if (in.tool.empty()) {
    plan.problem = "no upscaler: put Real-ESRGAN's realesrgan-ncnn-vulkan beside Deckboy (upscaler folder) or set DECKBOY_UPSCALER";
    return plan;
  }
  if (in.width < 16 || in.height < 16) {
    plan.problem = "the picture's size is not known yet";
    return plan;
  }
  if (in.scale < 2 || in.scale > 4) {
    plan.problem = "the scale is 2, 3 or 4";
    return plan;
  }
  if (in.width >= in.maxWidth && in.height >= in.maxHeight) {
    plan.problem = "the picture is already as big as an upscale makes it";
    return plan;
  }
  const bool animation = in.model == "animation";
  if (!animation && in.model != "general") {
    plan.problem = "the model is general or animation";
    return plan;
  }
  plan.modelName = animation ? "realesr-animevideov3" : "realesrgan-x4plus";
  plan.modelScale = animation ? in.scale : 4;
  upscaleTarget(in.width, in.height, in.scale, in.maxWidth, in.maxHeight, plan.targetWidth, plan.targetHeight);
  const double fps = in.fps > 1.0 && in.fps < 1000.0 ? in.fps : 30.0;
  plan.frames = in.seconds > 0.0 ? static_cast<long long>(std::ceil(in.seconds * fps)) : 0;
  // A PNG of a video frame is about half the raw RGB size; both folders are
  // full at once just before the join.
  const double perIn = in.width * 1.5 * in.height;
  const double perOut = perIn * plan.modelScale * plan.modelScale;
  plan.diskBytes = static_cast<std::uint64_t>(plan.frames * (perIn + perOut));

  plan.inDir = in.workDir + "/in";
  plan.outDir = in.workDir + "/out";
  // 1. Every frame as it is, numbered from 1, no frames added or dropped.
  plan.steps.push_back({"ffmpeg", "-y", "-i", in.source, "-map", "0:v:0", "-fps_mode", "passthrough",
                        "-pix_fmt", "rgb24", plan.inDir + "/%08d.png"});
  // 2. The upscaler, the whole folder in one run (it keeps the model loaded).
  plan.steps.push_back({in.tool, "-i", plan.inDir, "-o", plan.outDir, "-n", plan.modelName, "-s",
                        std::to_string(plan.modelScale), "-m", in.modelDir, "-f", "png"});
  // 3. Joined at the source's rate, scaled to the target only if the model
  // made more than that, the original's sound copied as it is.
  std::vector<std::string> join {"ffmpeg", "-y", "-framerate", upscaleNumber(fps), "-i", plan.outDir + "/%08d.png"};
  if (in.audio) {
    join.insert(join.end(), {"-i", in.source, "-map", "0:v:0", "-map", "1:a?", "-c:a", "copy"});
  } else {
    join.insert(join.end(), {"-map", "0:v:0"});
  }
  const int madeW = in.width * plan.modelScale, madeH = in.height * plan.modelScale;
  if (madeW != plan.targetWidth || madeH != plan.targetHeight) {
    join.insert(join.end(), {"-vf", "scale=" + std::to_string(plan.targetWidth) + ":" +
                                        std::to_string(plan.targetHeight) + ":flags=lanczos"});
  }
  join.insert(join.end(), {"-c:v", "libx264", "-preset", "slow", "-crf", "16", "-pix_fmt", "yuv420p",
                           "-movflags", "+faststart", "-shortest", in.dest});
  plan.steps.push_back(std::move(join));
  return plan;
}

}  // namespace deckboy::core
