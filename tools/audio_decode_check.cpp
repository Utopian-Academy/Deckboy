// SPDX-License-Identifier: GPL-3.0-or-later
// Silent decoder fixture runner: never opens an audio device.
#include "engine/libav_decoder.hpp"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>
#include <vector>
namespace {
// No UI or GPU: a shifted-timestamp, all-intra red-then-blue fixture.
int checkVideoOrigin(const std::string& path) {
  using namespace deckboy::libav;
  VideoOpenParams p;
  p.path = path;
  p.startSeconds = 1.0;
  p.format = FramePixelFormat::RGBA32;
  p.randomAccess = true;
  VideoPipeline decoder;
  if (!decoder.open(p)) return 30;
  auto isBlue = [](const DecodedFrame& f) {
    return f.pixels.size() >= 4 && f.pixels[0] < 32 && f.pixels[2] > 220;
  };
  for (int pass = 0; pass < 2; ++pass) {
    if (pass && !decoder.rewind()) return 31;
    DecodedFrame frame;
    int frames = 0;
    while (decoder.nextFrame(frame)) {
      if (!isBlue(frame)) {
        std::fprintf(stderr, "in-point/rewind decoded pre-roll at PTS %.6f\n", frame.presentationSeconds);
        return 32;
      }
      ++frames;
    }
    if (frames < 49 || frames > 51) {
      std::fprintf(stderr, "in-point/rewind decoded %d frames (expected 50)\n", frames);
      return 33;
    }
  }
  DecodedFrame frame;
  if (!decoder.frameAt(0.2, frame) || frame.pixels.size() < 4 ||
      frame.pixels[0] < 220 || frame.pixels[2] > 32) return 34;
  if (!decoder.frameAt(1.5, frame) || !isBlue(frame)) return 35;
  std::puts("video in-point, rewind and frame-at use the media time origin");
  return 0;
}
int checkCancellation(const std::string& path) {
  using namespace deckboy::libav;
  // A pending decoder is constructed on the desk but opened on a worker.
  // STOP can arrive before the worker calls open (even for all mono tracks).
  for (bool mono : {false, true}) {
    AudioOpenParams params;
    params.path = path;
    params.allMonoTracks = mono;
    AudioPipeline decoder;
    decoder.requestStop();
    if (decoder.open(params) || decoder.rewind()) {
      std::fprintf(stderr, "pre-cancelled audio decoder opened (all mono=%d)\n", mono ? 1 : 0);
      return 20;
    }
  }
  VideoOpenParams videoParams;
  videoParams.path = path;
  videoParams.format = FramePixelFormat::RGBA32;
  VideoPipeline video;
  video.requestStop();
  if (video.open(videoParams)) return 21;

  // A stopped join cannot release samples that were already waiting in its
  // filter output, or try to copy from an empty output buffer.
  {
    AudioOpenParams p;
    p.path = path;
    p.allMonoTracks = true;
    AudioPipeline decoder;
    if (!decoder.open(p)) return 24;
    std::int16_t oneFrame[2] = {};
    if (decoder.read(oneFrame, 2) != 2) return 25;
    decoder.requestStop();
    if (decoder.read(oneFrame, 2) != 0) return 26;
  }

  // Race cancellation with opening and reopening the actual mono join.
  // A late cancellation may arrive after an open has succeeded, but it may
  // never be lost on a subsequent rewind, nor dereference freed join state.
  for (int i = 0; i < 32; ++i) {
    AudioOpenParams p;
    p.path = path;
    p.allMonoTracks = true;
    AudioPipeline decoder;
    const bool alreadyOpen = (i & 1) != 0;
    if (alreadyOpen && !decoder.open(p)) return 22;
    std::atomic<bool> entered {false};
    std::atomic<bool> done {false};
    std::thread opener([&] {
      entered.store(true);
      if (alreadyOpen ? decoder.rewind() : decoder.open(p)) { decoder.rewind(); }
      done.store(true);
    });
    while (!entered.load()) { std::this_thread::yield(); }
    std::this_thread::sleep_for(std::chrono::microseconds((i % 4) * 500));
    do {
      decoder.requestStop();
      std::this_thread::yield();
    } while (!done.load());
    opener.join();
    if (decoder.rewind()) return 23;
  }
  std::puts("cancelled decoder opens and 32 open/rewind cancellation races pass");
  return 0;
}
}  // namespace

int main(int argc, char** argv) {
  if (argc == 3 && std::string(argv[1]) == "--video-origin-check") { return checkVideoOrigin(argv[2]); }
  if (argc == 3 && std::string(argv[1]) == "--cancel-check") { return checkCancellation(argv[2]); }
  // file, output.raw, mono|keep|legacy[:track], start, speed, rewind [max frames, tape 0|1]
  if (argc != 7 && argc != 9) return 2;
  deckboy::libav::AudioOpenParams p;
  p.path = argv[1];
  std::string mode = argv[3];
  const std::size_t colon = mode.find(':');
  if (colon != std::string::npos) {
    p.audioTrack = std::atoi(mode.c_str() + colon + 1);
    mode.resize(colon);
  }
  p.allMonoTracks = mode == "mono";
  p.preserveChannels = mode == "keep";
  p.startSeconds = std::atof(argv[4]); p.speed = std::atof(argv[5]);
  const std::size_t maxFrames = argc == 9 ? static_cast<std::size_t>(std::atoll(argv[7])) : 0;
  if (argc == 9) p.tape = std::atoi(argv[8]) != 0;
  deckboy::libav::AudioPipeline decoder;
  const auto start = std::chrono::steady_clock::now();
  if (!decoder.open(p)) return 3;
  FILE* output = std::fopen(argv[2], "wb");
  if (!output) return 4;
  const int channels = decoder.channels();
  std::vector<std::int16_t> samples(1024 * channels);
  std::size_t total = 0;
  const int passes = std::atoi(argv[6]) ? 2 : 1;
  for (int pass = 0; pass < passes; ++pass) {
    if (pass && !decoder.rewind()) return 5;
    for (;;) {
      const int got = decoder.read(samples.data(), static_cast<int>(samples.size()));
      if (got < 0 || got % channels) return 6;
      if (!got) break;
      if (std::fwrite(samples.data(), sizeof(samples[0]), got, output) != static_cast<std::size_t>(got)) return 7;
      total += got / channels;
      if (maxFrames && total >= maxFrames) break;
    }
  }
  std::fclose(output);
  const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
  std::printf("{\"channels\":%d,\"frames\":%zu,\"seconds\":%.6f}\n", channels, total, seconds);
  return 0;
}
