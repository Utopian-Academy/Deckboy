// SPDX-License-Identifier: GPL-3.0-or-later
// fake_ndi.cpp -- a stand-in for NDI's library, for tools/check_pocket_ndi.py.
//
// It answers the calls Deckboy makes to send (initialize, send_create, video,
// audio, connections, tally) and writes what it was handed to the file named
// by FAKE_NDI_LOG, one line per call:
//   C <name>                                  a sender made
//   D                                         a sender destroyed
//   V <w> <h> <fourcc> <stride> <N> <D> <r> <g> <b> <mean> <ns>
//                                             a picture: the centre pixel, the mean
//                                             brightness of the frame, when it came
//   A <rate> <channels> <samples> <peak> <onset> <ns>
//                                             sound: the loudest sample, the first
//                                             above 2000 (-1 if none), when it came
// How many receivers are "connected" and the tally are read from the files
// FAKE_NDI_LOG.connections ("0", "1"...) and FAKE_NDI_LOG.tally ("program",
// "preview" or nothing), so a check can change them while Pocket runs.
// Not NDI, and nothing of NDI's: only the shapes its public headers give.
//
//   g++ -shared -fPIC -I native/extras/ndi-sdk/include tools/fake_ndi.cpp -o libfake_ndi.so

#include <cstddef>   // NDI's headers use NULL without it
#include <Processing.NDI.Lib.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <time.h>

namespace {
std::mutex gLock;
int gSender = 0;

long long nowNs() {
  timespec t {};
  clock_gettime(CLOCK_MONOTONIC, &t);
  return static_cast<long long>(t.tv_sec) * 1000000000LL + t.tv_nsec;
}

void logLine(const std::string& line) {
  const char* path = std::getenv("FAKE_NDI_LOG");
  if (!path) return;
  std::lock_guard<std::mutex> hold(gLock);
  if (FILE* f = std::fopen(path, "a")) {
    std::fputs((line + "\n").c_str(), f);
    std::fclose(f);
  }
}

std::string sideFile(const char* suffix) {
  const char* path = std::getenv("FAKE_NDI_LOG");
  if (!path) return "";
  std::string text;
  if (FILE* f = std::fopen((std::string(path) + suffix).c_str(), "r")) {
    char buf[64] = {};
    const size_t n = std::fread(buf, 1, sizeof buf - 1, f);
    std::fclose(f);
    text.assign(buf, n);
  }
  while (!text.empty() && (text.back() == '\n' || text.back() == ' ')) text.pop_back();
  return text;
}
}  // namespace

PROCESSINGNDILIB_API bool NDIlib_initialize(void) { return true; }
PROCESSINGNDILIB_API void NDIlib_destroy(void) {}
PROCESSINGNDILIB_API const char* NDIlib_version(void) { return "Fake NDI 6.0 (test)"; }

PROCESSINGNDILIB_API NDIlib_send_instance_t NDIlib_send_create(const NDIlib_send_create_t* create) {
  logLine(std::string("C ") + (create && create->p_ndi_name ? create->p_ndi_name : "-"));
  return reinterpret_cast<NDIlib_send_instance_t>(&gSender);
}

PROCESSINGNDILIB_API void NDIlib_send_destroy(NDIlib_send_instance_t) { logLine("D"); }

PROCESSINGNDILIB_API void NDIlib_send_send_video_v2(NDIlib_send_instance_t, const NDIlib_video_frame_v2_t* f) {
  if (!f || !f->p_data) return;
  const uint8_t* centre = f->p_data + static_cast<size_t>(f->yres / 2) * static_cast<size_t>(f->line_stride_in_bytes) +
                          static_cast<size_t>(f->xres / 2) * 4u;
  char fourcc[5] = {};
  std::memcpy(fourcc, &f->FourCC, 4);
  long long sum = 0, count = 0;
  for (int y = 0; y < f->yres; y += 8) {
    const uint8_t* row = f->p_data + static_cast<size_t>(y) * static_cast<size_t>(f->line_stride_in_bytes);
    for (int x = 0; x < f->xres; x += 8, ++count) sum += (row[x * 4] + row[x * 4 + 1] + row[x * 4 + 2]) / 3;
  }
  char line[200];
  std::snprintf(line, sizeof line, "V %d %d %s %d %d %d %d %d %d %lld %lld", f->xres, f->yres, fourcc, f->line_stride_in_bytes,
                f->frame_rate_N, f->frame_rate_D, centre[0], centre[1], centre[2], count ? sum / count : 0LL, nowNs());
  logLine(line);
}

PROCESSINGNDILIB_API void NDIlib_util_send_send_audio_interleaved_16s(NDIlib_send_instance_t,
                                                                     const NDIlib_audio_frame_interleaved_16s_t* a) {
  if (!a || !a->p_data) return;
  int peak = 0, onset = -1;
  for (int i = 0; i < a->no_samples * a->no_channels; ++i) {
    const int v = std::abs(static_cast<int>(a->p_data[i]));
    peak = std::max(peak, v);
    if (onset < 0 && v > 2000) onset = i / a->no_channels;
  }
  char line[128];
  std::snprintf(line, sizeof line, "A %d %d %d %d %d %lld", a->sample_rate, a->no_channels, a->no_samples, peak, onset, nowNs());
  logLine(line);
}

PROCESSINGNDILIB_API int NDIlib_send_get_no_connections(NDIlib_send_instance_t, uint32_t) {
  return std::atoi(sideFile(".connections").c_str());
}

PROCESSINGNDILIB_API bool NDIlib_send_get_tally(NDIlib_send_instance_t, NDIlib_tally_t* tally, uint32_t) {
  if (!tally) return false;
  const std::string t = sideFile(".tally");
  tally->on_program = t == "program";
  tally->on_preview = t == "preview";
  return true;
}
