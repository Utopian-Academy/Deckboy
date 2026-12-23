// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// The AI upscale job's plan (core/upscale_job.hpp): sizes, models, refusals.
// No upscaler or ffmpeg is run; tools/check_upscale.py runs the real thing.

#include "core/upscale_job.hpp"

#include <cstdio>
#include <string>

namespace {
int fails = 0;
void check(bool ok, const char* what, const std::string& info = {}) {
  std::printf("  %-60s %s%s\n", what, ok ? "ok" : "FAIL  ", ok ? "" : info.c_str());
  if (!ok) ++fails;
}
deckboy::core::UpscaleInput base(int w, int h, int scale, const char* model = "general") {
  deckboy::core::UpscaleInput in;
  in.source = "src.mp4";
  in.dest = "out.mp4";
  in.workDir = "work";
  in.tool = "realesrgan-ncnn-vulkan";
  in.modelDir = "models";
  in.model = model;
  in.scale = scale;
  in.width = w;
  in.height = h;
  in.fps = 30.0;
  in.seconds = 2.0;
  return in;
}
std::string size(const deckboy::core::UpscalePlan& p) {
  return std::to_string(p.targetWidth) + "x" + std::to_string(p.targetHeight);
}
bool has(const std::vector<std::string>& v, const std::string& s) {
  for (const auto& a : v) if (a == s) return true;
  return false;
}
}  // namespace

int main() {
  using deckboy::core::planUpscale;
  std::printf("check: the AI upscale plan\n");
  auto p = planUpscale(base(320, 180, 4));
  check(p.problem.empty() && size(p) == "1280x720", "320x180 at 4x is 1280x720", size(p) + " " + p.problem);
  check(p.steps.size() == 3, "three steps: extract, upscale, join");
  check(p.modelName == "realesrgan-x4plus" && p.modelScale == 4, "general is realesrgan-x4plus at 4x");
  check(!has(p.steps[2], "-vf"), "made at the size wanted: no rescale in the join");
  check(p.frames == 60, "2 s at 30 is 60 frames", std::to_string(p.frames));

  p = planUpscale(base(1920, 1080, 4));
  check(size(p) == "3840x2160", "1080p at 4x is held to 3840x2160", size(p));
  check(has(p.steps[2], "-vf"), "and scaled down in the join");

  p = planUpscale(base(640, 360, 2));
  check(size(p) == "1280x720" && p.modelScale == 4 && has(p.steps[2], "-vf"),
        "general at 2x is made at 4x and scaled to 2x", size(p));

  p = planUpscale(base(640, 360, 3, "animation"));
  check(size(p) == "1920x1080" && p.modelName == "realesr-animevideov3" && p.modelScale == 3 && !has(p.steps[2], "-vf"),
        "animation at 3x is made at 3x", size(p));

  p = planUpscale(base(720, 576, 4));
  check(p.targetWidth % 2 == 0 && p.targetHeight % 2 == 0 && p.targetWidth <= 3840 && p.targetHeight <= 2160,
        "an odd aspect stays even and inside UHD", size(p));

  auto in = base(320, 180, 4);
  in.audio = false;
  p = planUpscale(in);
  check(!has(p.steps[2], "1:a?"), "no sound: none mapped");

  in = base(320, 180, 4);
  in.tool.clear();
  check(!planUpscale(in).problem.empty(), "no upscaler: refused, with the reason");
  check(!planUpscale(base(0, 0, 4)).problem.empty(), "an unknown size: refused");
  check(!planUpscale(base(320, 180, 5)).problem.empty(), "a scale of 5: refused");
  check(!planUpscale(base(320, 180, 2, "cartoon")).problem.empty(), "an unknown model: refused");
  check(!planUpscale(base(3840, 2160, 2)).problem.empty(), "UHD already: refused");

  std::printf(fails ? "the AI upscale plan: %d FAILED\n" : "the AI upscale plan: all ok\n", fails);
  return fails ? 1 : 0;
}
