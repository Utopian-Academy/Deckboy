// SPDX-License-Identifier: GPL-3.0-or-later
// Silent decoder fixture runner: never opens an audio device.
#include "engine/libav_decoder.hpp"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
int main(int argc, char** argv) {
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
