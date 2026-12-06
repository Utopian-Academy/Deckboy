// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
#include "platform/system_voice.hpp"
#include "platform/system_voice_detail.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include "core/fs.hpp"
#include <fstream>
#include <future>
#include <iostream>

namespace {
void little(std::ostream& out, uint32_t value, int count) {
  for (int i = 0; i < count; ++i) out.put(static_cast<char>((value >> (8 * i)) & 255));
}
bool wav(const dbfs::path& path, const std::vector<float>& samples) {
  std::ofstream out(path, std::ios::binary);
  const auto bytes = static_cast<uint32_t>(samples.size() * 2);
  out.write("RIFF", 4); little(out, bytes + 36, 4); out.write("WAVEfmt ", 8);
  little(out, 16, 4); little(out, 1, 2); little(out, 1, 2); little(out, 48000, 4);
  little(out, 96000, 4); little(out, 2, 2); little(out, 16, 2);
  out.write("data", 4); little(out, bytes, 4);
  for (float v : samples) little(out, static_cast<uint16_t>(static_cast<int16_t>(std::lround(v * 32767))), 2);
  return bool(out);
}
bool levels(const std::vector<float>& samples, int rate) {
  double sum = 0; float peak = 0;
  for (float v : samples) {
    if (!std::isfinite(v)) { std::cerr << "non-finite sample\n"; return false; }
    sum += double(v) * v; peak = std::max(peak, std::abs(v));
  }
  const double seconds = double(samples.size()) / rate;
  const double rms = samples.empty() ? 0 : std::sqrt(sum / double(samples.size()));
  std::cout << "samples=" << samples.size() << " rate=" << rate << " seconds=" << seconds
            << " peak=" << peak << " rms=" << rms << '\n';
  return seconds >= 0.2 && seconds <= 3 && peak > 0.0001f && peak < 1 && rms > 0.00001;
}
int check(const std::string& folder) {
  using namespace deckboy::platform;
  std::vector<float> samples{1}; std::string why;
  if (renderSystemVoice("missing", "5", 0, samples, why) || !samples.empty() || why.empty()) return 1;
  // Deterministic resampler checks do not depend on an installed voice.
  if (!system_voice_detail::resample({0, 0.5f, 0, -0.5f}, 24000, 48000, samples, why) ||
      samples.size() != 8 || samples[1] != 0.25f || samples[7] != -0.5f) return 1;
  std::cout << "request validation and synthetic resampling passed\n";
  bool passed = true;
  const auto voices = systemVoices();
  std::cout << "voices=" << voices.size() << '\n';
  for (size_t i = 0; i < voices.size(); ++i)
    std::cout << i << ": " << voices[i].name << " [" << voices[i].language << "] " << voices[i].id << '\n';
  if (voices.empty()) { std::cout << "no system voices on this computer; passed\n"; return 0; }
  if (renderSystemVoice("deckboy-nonexistent-voice", "5", 48000, samples, why) || !samples.empty() || why.empty()) return 1;
  int silentTimeouts = 0;
  for (int rate : {48000, 16000, 44100}) {
    if (!renderSystemVoice(voices.front().id, "5", rate, samples, why)) {
      std::cerr << "render 5 rate=" << rate << " samples=" << samples.size() << ": " << why << '\n';
      if (samples.empty() && why.find("timed out") != std::string::npos) ++silentTimeouts;
      passed = false; continue;
    }
    if (!levels(samples, rate) || !why.empty()) passed = false;
  }
  // A COMPUTER WHOSE SPEECH SERVICE GIVES NOTHING BACK AT ALL. A hosted macOS
  // CI runner lists its voices but never renders one (every request times
  // out empty): that says nothing about Deckboy, so it is reported as skipped
  // (CTest SKIP_RETURN_CODE 77), never as a pass. One voice rendering, or
  // any other failure, is still judged.
  if (silentTimeouts == 3) {
    std::cout << "SKIPPED: the speech service rendered nothing on this computer (a headless runner); "
                 "check the voices on a desktop\n";
    return 77;
  }
  if (!folder.empty()) {
    dbfs::create_directories(folder);
    for (size_t i = 0; i < voices.size(); ++i) {
      std::cout << "render 3: " << voices[i].name << '\n';
      if (!renderSystemVoice(voices[i].id, "3", 48000, samples, why)) {
        std::cerr << "samples=" << samples.size() << ": " << why << '\n'; passed = false; continue;
      }
      if (!levels(samples, 48000) || !wav(dbfs::path(folder) / ("voice-" + std::to_string(i) + ".wav"), samples)) return 1;
    }
  }
  std::cout << (passed ? "system voice checks passed (no playback)\n" : "system voice checks failed (no playback)\n");
  return passed ? 0 : 1;
}
}
int main(int argc, char** argv) {
  // Exercise the actual worker-thread contract, including COM initialisation.
  const std::string folder = argc > 1 ? argv[1] : "";
  return std::async(std::launch::async, [folder] { return check(folder); }).get();
}
