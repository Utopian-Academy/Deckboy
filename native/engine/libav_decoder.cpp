// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// ============================================================================
// libav_decoder.cpp — In-process libav* decode pipelines. See the header for
// the architecture; docs/GPU_DECODE_PLAN.md for the plan this implements.
// ============================================================================

#if DECKBOY_INPROC_DECODE

#include "engine/libav_decoder.hpp"
#include "engine/card_picture.hpp"
#include "engine/first_picture.hpp"
#include "engine/guarded_file.hpp"
#include "engine/hap_decoder.hpp"
#include "engine/shared_picture.hpp"
#include "engine/stage_timings.hpp"

#include "core/constants.hpp"
#include "core/player_audio_speed.hpp"
#include "core/hdr_to_sdr.hpp"
#include "core/io_utils.hpp"          // readSome, for PipeDemuxer

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <future>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

// d3d11.h must be included as C++ (it defines operator overloads) BEFORE the
// extern "C" libav block — hwcontext_d3d11va.h includes it and would drag it
// into C linkage otherwise.
#ifdef _WIN32
#include <d3d10_1.h>  // ID3D10Multithread (the interface ffmpeg itself uses)
#include <d3d11.h>
#include <d3d11_4.h>
#endif

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavfilter/avfilter.h>
#include <libavfilter/buffersink.h>
#include <libavfilter/buffersrc.h>
#include <libavformat/avformat.h>
#include <libavutil/channel_layout.h>
#include <libavutil/display.h>
#include <libavutil/hwcontext.h>
#include <libavutil/imgutils.h>
#include <libavutil/opt.h>
#include <libavutil/pixdesc.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>
#ifdef _WIN32
#include <libavutil/hwcontext_d3d11va.h>
#endif
#if defined(__linux__)
#include <libavutil/hwcontext_drm.h>
#endif
}

#if defined(__APPLE__)
// Outside the extern "C" block: CoreVideo is a C API but its headers are not
// written to be dragged into one.
#include <CoreVideo/CoreVideo.h>
#endif

namespace deckboy::libav {

// WHICH SCALER, for a picture that may not need one. The fast one is not
// exact at its own size: it steps across a line a hair short of one pixel at a
// time and is half a pixel off by the end of 1920. A clip that only changes
// its format here (ProRes, 10-bit, 4:2:2, 4:4:4) lost the finest detail in the
// middle and the right of the picture. The plain one copies a line of the same
// width as it is, for the same time (MEASURED, 1080p 4:2:2 10-bit to NV12:
// 2.7 ms and 2.8). A picture that does change size keeps the fast one.
int scalerFlags(int srcW, int dstW) {
  return srcW == dstW ? SWS_BILINEAR : SWS_FAST_BILINEAR;
}

// SPARE BYTES PAST A SCALER'S DESTINATION. sws_scale writes in whole SIMD
// blocks: converting a 200x120 JPEG to RGBA it wrote 32 bytes past the last
// row (measured 2026-11-25). Every buffer it writes into keeps this much
// capacity beyond its size, so those bytes land in memory the buffer owns.
constexpr std::size_t kScalerSlack = 256;

namespace {

// Give up after this many consecutive failed packets/frames — a corrupt file
// must degrade to EOF (deck reracks), never spin or crash.
constexpr int kMaxConsecutiveErrors = 40;
// Packet budget for priming the first frame in open(). Generous enough for
// long GOPs + hw decoder latency, small enough to fail fast on garbage.
constexpr int kPrimePacketBudget = 600;

// Cue positions are relative to the beginning of the file, just like the
// CLI's -ss. Transport streams (among others) often begin at a nonzero
// timestamp. Use the common container origin, not each stream's own start,
// so a delayed audio track keeps its offset relative to the picture.
double mediaTimeOrigin(const AVFormatContext* fmt) {
  return fmt->start_time == AV_NOPTS_VALUE ? 0.0
    : static_cast<double>(fmt->start_time) / AV_TIME_BASE;
}

int64_t seekTimestamp(const AVFormatContext* fmt, AVRational timeBase, double seconds) {
  return static_cast<int64_t>((mediaTimeOrigin(fmt) + seconds) / av_q2d(timeBase));
}

// Back to a stream's in-point (or its start), on the open demuxer: the seek
// a LOOP makes, which used to be a whole new pipeline. Lands on the keyframe
// at or before the target; the caller drops anything earlier.
bool seekStreamTo(AVFormatContext* fmt, int stream, AVRational timeBase, double startSeconds) {
  if (!fmt || stream < 0) {
    return false;
  }
  if (!std::isfinite(startSeconds) || startSeconds < 0.0 ||
      timeBase.num <= 0 || timeBase.den <= 0) return false;
  const long double target =
      (static_cast<long double>(mediaTimeOrigin(fmt)) + startSeconds) /
      av_q2d(timeBase);
  // Guard the floating-to-integer conversion in seekTimestamp, including
  // callers supplied with a finite but absurdly large position.
  if (!std::isfinite(target) ||
      target >= static_cast<long double>(INT64_MAX) ||
      target <= static_cast<long double>(INT64_MIN)) return false;
  const AVStream* st = fmt->streams[stream];
  const int64_t ts = startSeconds > 0.001
    ? seekTimestamp(fmt, timeBase, startSeconds)
    : (st->start_time != AV_NOPTS_VALUE ? st->start_time : 0);
  if (avformat_seek_file(fmt, stream, INT64_MIN, ts, ts, 0) >= 0) {
    return true;
  }
  return av_seek_frame(fmt, stream, ts, AVSEEK_FLAG_BACKWARD) >= 0;
}

double streamTimeSeconds(int64_t ts, AVRational timeBase) {
  if (ts == AV_NOPTS_VALUE) {
    return -1.0;
  }
  return static_cast<double>(ts) * av_q2d(timeBase);
}

int decodeThreadCount(bool hwDecode) {
  int cores = SDL_GetNumLogicalCPUCores();
  if (hwDecode) {
    // The GPU does the heavy lifting; extra threads only fight the render
    // loop for the few cores the Pocket has.
    return 2;
  }
  return std::clamp(cores / 2, 2, 8);
}

#ifdef _WIN32
// Enable D3D11 multithread protection on a device we share with SDL's
// renderer: the decode thread drives the video/immediate context while the
// main thread renders and copies on the same device, and the D3D runtime
// must serialize them. Without this the shared-device path crashes or
// deadlocks at random — so adoption REFUSES devices where it can't be
// enabled (the pipeline then decodes on its own device, CPU output).
// Note: requires SDL_HINT_RENDER_DIRECT3D_THREADSAFE=1 at app init — SDL
// otherwise creates its device D3D11_CREATE_DEVICE_SINGLETHREADED and the
// multithread interfaces are unavailable.
bool enableMultithreadProtection(ID3D11Device* device) {
  // ffmpeg's own device_create path uses the D3D10 interface QI'd from the
  // device; the 11.4 interface off the immediate context is the newer route.
  // Accept whichever the runtime provides.
  ID3D10Multithread* mt10 = nullptr;
  if (SUCCEEDED(device->QueryInterface(__uuidof(ID3D10Multithread),
                                       reinterpret_cast<void**>(&mt10))) && mt10) {
    mt10->SetMultithreadProtected(TRUE);
    mt10->Release();
    return true;
  }
  bool enabled = false;
  ID3D11DeviceContext* immediate = nullptr;
  device->GetImmediateContext(&immediate);
  if (immediate) {
    ID3D11Multithread* mt11 = nullptr;
    if (SUCCEEDED(immediate->QueryInterface(__uuidof(ID3D11Multithread),
                                            reinterpret_cast<void**>(&mt11))) && mt11) {
      mt11->SetMultithreadProtected(TRUE);
      mt11->Release();
      enabled = true;
    }
    immediate->Release();
  }
  return enabled;
}

// Wrap an existing ID3D11Device (the SDL output renderer's) in an ffmpeg
// hw-device context for zero-copy decode.
AVBufferRef* adoptD3D11Device(void* devicePtr) {
  if (!devicePtr) {
    return nullptr;
  }
  auto* device = reinterpret_cast<ID3D11Device*>(devicePtr);
  if (!enableMultithreadProtection(device)) {
    return nullptr;  // sharing would be unsafe — decode on our own device
  }
  AVBufferRef* ref = av_hwdevice_ctx_alloc(AV_HWDEVICE_TYPE_D3D11VA);
  if (!ref) {
    return nullptr;
  }
  auto* hwctx = reinterpret_cast<AVHWDeviceContext*>(ref->data);
  auto* d3dctx = reinterpret_cast<AVD3D11VADeviceContext*>(hwctx->hwctx);
  device->AddRef();  // the hw ctx owns one reference now
  d3dctx->device = device;
  if (av_hwdevice_ctx_init(ref) < 0) {
    av_buffer_unref(&ref);
    return nullptr;
  }
  return ref;
}
#endif

// Rotation side data means the CLI (which autorotates) and libav (which does
// not) would show different pictures. Those files stay on the CLI path.
// Clockwise quarter turns that make a file upright (0-3), or -1 for a turn
// that is not a whole quarter. ffmpeg's display matrix angle is anticlockwise.
int streamQuarterTurns(const AVStream* stream) {
  const AVPacketSideData* sd = av_packet_side_data_get(
    stream->codecpar->coded_side_data, stream->codecpar->nb_coded_side_data,
    AV_PKT_DATA_DISPLAYMATRIX);
  if (!sd || sd->size < 9 * sizeof(int32_t)) {
    return 0;
  }
  const double rotation = av_display_rotation_get(reinterpret_cast<const int32_t*>(sd->data));
  if (!std::isfinite(rotation)) return 0;
  double cw = std::fmod(-rotation, 360.0);
  if (cw < 0) cw += 360.0;
  const int q = static_cast<int>(std::lround(cw / 90.0)) % 4;
  return std::abs(cw - q * 90.0) < 1.0 || std::abs(cw - 360.0) < 1.0 ? q : -1;
}

bool streamHasRotation(const AVStream* stream) {
  const AVPacketSideData* sd = av_packet_side_data_get(
    stream->codecpar->coded_side_data, stream->codecpar->nb_coded_side_data,
    AV_PKT_DATA_DISPLAYMATRIX);
  if (!sd || sd->size < 9 * sizeof(int32_t)) {
    return false;
  }
  double rotation = av_display_rotation_get(reinterpret_cast<const int32_t*>(sd->data));
  return std::isfinite(rotation) && std::abs(rotation) > 1.0;
}

// ── WHICH HARDWARE DECODER THIS PLATFORM HAS ─────────────────────────────────
//
// One per platform, because that is how it is: D3D11VA on Windows,
// VideoToolbox on macOS, VAAPI on Linux. NONE means "decode in software",
// which is what an unknown platform gets -- and what any of the three gets
// when the machine turns out not to have the thing after all, since creating
// the device is what asks.
//
// This used to be Windows-only, with a bare `useHw = false` for everybody
// else, and the effect was that a Mac or a Linux box decoded 4K on the CPU
// while a perfectly good decoder sat next to it doing nothing.
//
// DECKBOY_NO_HW_DECODE=1 forces software, which is how the hardware path gets
// MEASURED: the same code, the same download, the same swscale, with only the
// decoder swapped. Comparing against the ffmpeg subprocess instead compares
// two different programs and answers a different question.
AVHWDeviceType preferredHwDeviceType() {
  static const bool disabled = [] {
    const char* env = std::getenv("DECKBOY_NO_HW_DECODE");
    return env && env[0] && env[0] != '0';
  }();
  if (disabled) {
    return AV_HWDEVICE_TYPE_NONE;
  }
#if defined(_WIN32)
  return AV_HWDEVICE_TYPE_D3D11VA;
#elif defined(__APPLE__)
  return AV_HWDEVICE_TYPE_VIDEOTOOLBOX;
#elif defined(__ANDROID__)
  // The phone's decoders are MediaCodec, which ffmpeg exposes as separate
  // decoders (mediacodecDecoderFor), not as a device to attach.
  return AV_HWDEVICE_TYPE_NONE;
#elif defined(__linux__)
  return AV_HWDEVICE_TYPE_VAAPI;
#else
  return AV_HWDEVICE_TYPE_NONE;
#endif
}

// A DECODER HAS A DEVICE TO ITSELF, and keeps it for the next one.
//
// A driver call that never returns holds its device's lock for ever. While the
// decoders borrowed the output's device, that stopped the output's next draw,
// and with one device for all of them it stopped every other clip. On its own
// it stops one decoder, which is set aside (VideoPipeline::Worker).
//
// Making a device costs: a creation on the main thread at every loop and TAKE,
// and its teardown holding the driver's process-wide lock, stalled the
// programme 80-110 ms on an NVIDIA laptop. So they are made on a worker's
// thread, never destroyed while they are good, and used again; two are made
// before the first clip (prepareDecodeDevices). Past kMostDevices the least
// busy one is shared: ffmpeg's D3D11VA, VAAPI and VideoToolbox contexts all
// serve several decoders at once.
struct DecodeDevice {
  AVBufferRef* hw = nullptr;
  std::uint64_t adapter = 0;     // which card (Windows); 0 = the system's first
  // Guarded by the pool's mutex:
  int users = 0;
  int stuck = 0;                 // decoders set aside while they hold it
  bool lost = false;             // Windows reset the card: never used again
  bool picturesOnly = false;     // a software device (bridgeForTest): it shares pictures and decodes nothing
  ~DecodeDevice() { if (hw) av_buffer_unref(&hw); }
  bool removed() const {
#ifdef _WIN32
    if (!hw) return false;
    const auto* ctx = reinterpret_cast<const AVHWDeviceContext*>(hw->data);
    if (ctx->type != AV_HWDEVICE_TYPE_D3D11VA) return false;
    ID3D11Device* device = reinterpret_cast<const AVD3D11VADeviceContext*>(ctx->hwctx)->device;
    return device && device->GetDeviceRemovedReason() != S_OK;
#else
    return false;
#endif
  }
};

#ifdef _WIN32
// The card an output draws on, so its decoder is on the same one: pictures
// are shared between two devices of one card only.
IDXGIAdapter* adapterOf(void* d3dDevice, std::uint64_t* luid) {
  if (!d3dDevice) return nullptr;
  IDXGIDevice* dxgi = nullptr;
  if (FAILED(reinterpret_cast<ID3D11Device*>(d3dDevice)->QueryInterface(__uuidof(IDXGIDevice),
                                                                        reinterpret_cast<void**>(&dxgi))) || !dxgi) {
    return nullptr;
  }
  IDXGIAdapter* adapter = nullptr;
  if (FAILED(dxgi->GetAdapter(&adapter))) adapter = nullptr;
  dxgi->Release();
  DXGI_ADAPTER_DESC desc {};
  if (adapter && luid && SUCCEEDED(adapter->GetDesc(&desc))) {
    *luid = (static_cast<std::uint64_t>(static_cast<std::uint32_t>(desc.AdapterLuid.HighPart)) << 32) |
            desc.AdapterLuid.LowPart;
  }
  return adapter;
}

// DECKBOY_TEST_DECODE_BRIDGE=1: pictures decoded on the processor travel the
// card's road too (SharedPictures), so a machine without a decoder can test it.
bool bridgeForTest() {
  static const bool on = [] {
    const char* v = std::getenv("DECKBOY_TEST_DECODE_BRIDGE");
    return v && *v && *v != '0';
  }();
  return on;
}
#endif

#ifdef _WIN32
// A device with no video decoder in ffmpeg's terms, for bridgeForTest: ffmpeg
// takes none without one, and nothing is asked of it but its textures.
AVBufferRef* softwareDeviceForTest(ID3D11Device* device) {
  if (!enableMultithreadProtection(device)) return nullptr;
  AVBufferRef* const ref = av_hwdevice_ctx_alloc(AV_HWDEVICE_TYPE_D3D11VA);
  if (!ref) return nullptr;
  auto* const ctx = reinterpret_cast<AVD3D11VADeviceContext*>(reinterpret_cast<AVHWDeviceContext*>(ref->data)->hwctx);
  static std::recursive_mutex* const held = new std::recursive_mutex;
  device->AddRef();
  ctx->device = device;
  device->GetImmediateContext(&ctx->device_context);
  ctx->lock_ctx = held;
  ctx->lock = [](void* with) { static_cast<std::recursive_mutex*>(with)->lock(); };
  ctx->unlock = [](void* with) { static_cast<std::recursive_mutex*>(with)->unlock(); };
  return ref;
}
#endif

class DecodeDevices {
 public:
  static constexpr int kMostDevices = 4;

  // Never on the main thread: it may make one, inside the driver.
  std::shared_ptr<DecodeDevice> take(void* outputDevice) {
    std::uint64_t card = 0;
#ifdef _WIN32
    if (IDXGIAdapter* adapter = adapterOf(outputDevice, &card)) adapter->Release();
#endif
    {
      std::lock_guard<std::mutex> hold(mutex_);
      if (std::shared_ptr<DecodeDevice> idle = pick(card, true)) return idle;
      if (none(card)) return {};
    }
    std::shared_ptr<DecodeDevice> made = make(outputDevice, card);   // the driver's own time, with nobody waiting
    std::lock_guard<std::mutex> hold(mutex_);
    if (made) {
      made->users = 1;
      all_.push_back(made);
      answered_.push_back(card);
      return made;
    }
    // Asked once: a machine without a decoder is not asked again at every cue.
    // One that has had a device before is, because its card may be resetting.
    if (std::find(answered_.begin(), answered_.end(), card) == answered_.end()) refused_.push_back(card);
    return pick(card, false);
  }

  void giveBack(const std::shared_ptr<DecodeDevice>& device) {
    if (!device) return;
    const bool lost = device->removed();
    std::lock_guard<std::mutex> hold(mutex_);
    --device->users;
    device->lost = device->lost || lost;
    if (device->lost && device->users <= 0) forget(device);
  }

  // A decoder on it did not come back (or did, after all).
  void setAside(const std::shared_ptr<DecodeDevice>& device, bool aside) {
    if (!device) return;
    std::lock_guard<std::mutex> hold(mutex_);
    device->stuck += aside ? 1 : -1;
  }

  void prepare(void* outputDevice, int count) {
    std::vector<std::shared_ptr<DecodeDevice>> made;
    for (int i = 0; i < count; ++i) {
      if (std::shared_ptr<DecodeDevice> one = take(outputDevice)) made.push_back(std::move(one));
    }
    for (const auto& one : made) giveBack(one);
  }

 private:
  bool none(std::uint64_t card) const { return std::find(refused_.begin(), refused_.end(), card) != refused_.end(); }

  void forget(const std::shared_ptr<DecodeDevice>& device) {
    all_.erase(std::remove(all_.begin(), all_.end(), device), all_.end());
  }

  std::shared_ptr<DecodeDevice> pick(std::uint64_t card, bool mayMakeAnother) {
    std::shared_ptr<DecodeDevice> best;
    int good = 0;
    for (const auto& one : all_) {
      if (one->adapter != card || one->stuck > 0) continue;
      if (!one->lost && one->users == 0 && one->removed()) one->lost = true;
      if (one->lost) continue;
      ++good;
      if (!best || one->users < best->users) best = one;
    }
    if (best && best->users > 0 && mayMakeAnother && good < kMostDevices) return {};
    if (best) ++best->users;
    return best;
  }

  static std::shared_ptr<DecodeDevice> make(void* outputDevice, std::uint64_t card) {
    auto device = std::make_shared<DecodeDevice>();
    device->adapter = card;
#ifdef _WIN32
    if (outputDevice) {
      IDXGIAdapter* adapter = adapterOf(outputDevice, nullptr);
      ID3D11Device* d3d = nullptr;
      HRESULT hr = D3D11CreateDevice(adapter, adapter ? D3D_DRIVER_TYPE_UNKNOWN : D3D_DRIVER_TYPE_HARDWARE, nullptr,
                                     D3D11_CREATE_DEVICE_VIDEO_SUPPORT, nullptr, 0, D3D11_SDK_VERSION, &d3d,
                                     nullptr, nullptr);
      if (FAILED(hr) && bridgeForTest()) {   // the software device decodes nothing, and has no such flag
        hr = D3D11CreateDevice(adapter, adapter ? D3D_DRIVER_TYPE_UNKNOWN : D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr,
                               0, D3D11_SDK_VERSION, &d3d, nullptr, nullptr);
      }
      if (adapter) adapter->Release();
      if (SUCCEEDED(hr) && d3d) device->hw = adoptD3D11Device(d3d);
      if (SUCCEEDED(hr) && d3d && !device->hw && bridgeForTest()) {
        device->hw = softwareDeviceForTest(d3d);
        device->picturesOnly = device->hw != nullptr;
      }
      if (d3d) d3d->Release();
      return device->hw ? device : nullptr;
    }
#else
    (void) outputDevice;
#endif
    // This call is what ASKS the machine. VAAPI wants a DRM render node and
    // fails without one; VideoToolbox wants nothing and fails only on a Mac
    // that cannot; a failure here is a fallback to software, not a broken cue.
    if (av_hwdevice_ctx_create(&device->hw, preferredHwDeviceType(), nullptr, nullptr, 0) < 0) return nullptr;
    return device;
  }

  std::mutex mutex_;
  std::vector<std::shared_ptr<DecodeDevice>> all_;
  std::vector<std::uint64_t> answered_, refused_;
};

// Never destroyed: a decoder set aside may still hold a device at the end.
DecodeDevices& decodeDevices() {
  static DecodeDevices* const pool = new DecodeDevices;
  return *pool;
}

// The format a frame arrives in from that decoder: an opaque handle to a
// surface the GPU owns, not pixels anybody can read without asking for them.
AVPixelFormat hwPixelFormat() {
  if (preferredHwDeviceType() == AV_HWDEVICE_TYPE_NONE) {
    return AV_PIX_FMT_NONE;
  }
#if defined(_WIN32)
  return AV_PIX_FMT_D3D11;
#elif defined(__APPLE__)
  return AV_PIX_FMT_VIDEOTOOLBOX;
#elif defined(__ANDROID__)
  return AV_PIX_FMT_NONE;
#elif defined(__linux__)
  return AV_PIX_FMT_VAAPI;
#else
  return AV_PIX_FMT_NONE;
#endif
}

// The name to say out loud, for --decode-bench and the logs. "hardware" on its
// own is not a useful answer when the question is why a machine is slow.
#if defined(__ANDROID__)
bool androidHwDecodeDisabled();
#endif

const char* hwDeviceName() {
#if defined(__ANDROID__)
  if (!androidHwDecodeDisabled()) return "mediacodec";
#endif
  const AVHWDeviceType type = preferredHwDeviceType();
  if (type == AV_HWDEVICE_TYPE_NONE) {
    return "software";
  }
  const char* name = av_hwdevice_get_type_name(type);
  return name ? name : "hardware";
}

#if defined(__ANDROID__)
// ── ANDROID: THE PHONE'S OWN DECODERS ────────────────────────────────────────
//
// MediaCodec, as ffmpeg's separate "*_mediacodec" decoders -- the same shape
// as a Pi's V4L2 decoders below. With no output surface they hand frames over
// in ordinary memory (NV12 on most phones), so everything after the decoder is
// the software path unchanged. Needs the Java VM (av_jni_set_java_vm), which
// Pocket sets at start. DECKBOY_NO_HW_DECODE=1 turns it off, as everywhere.
bool androidHwDecodeDisabled() {
  static const bool disabled = [] {
    const char* env = std::getenv("DECKBOY_NO_HW_DECODE");
    return env && env[0] && env[0] != '0';
  }();
  return disabled;
}

const AVCodec* mediacodecDecoderFor(AVCodecID id) {
  const char* name = nullptr;
  switch (id) {
    case AV_CODEC_ID_H264:       name = "h264_mediacodec"; break;
    case AV_CODEC_ID_HEVC:       name = "hevc_mediacodec"; break;
    case AV_CODEC_ID_AV1:        name = "av1_mediacodec"; break;
    case AV_CODEC_ID_VP8:        name = "vp8_mediacodec"; break;
    case AV_CODEC_ID_VP9:        name = "vp9_mediacodec"; break;
    case AV_CODEC_ID_MPEG2VIDEO: name = "mpeg2_mediacodec"; break;
    case AV_CODEC_ID_MPEG4:      name = "mpeg4_mediacodec"; break;
    default: return nullptr;
  }
  return avcodec_find_decoder_by_name(name);
}
#endif

#if defined(__linux__) && !defined(__ANDROID__)
// ── THE OTHER KIND OF LINUX HARDWARE DECODER ─────────────────────────────────
//
// VAAPI is a hwaccel: the ordinary decoder with the heavy lifting handed to a
// device. A Raspberry Pi (and most other ARM boards) has none of that; its
// decoder is a V4L2 memory-to-memory device, which ffmpeg exposes as a
// SEPARATE decoder -- "h264_v4l2m2m" -- rather than as a device to attach.
// Measured on a Pi 3, Totoro 1080p24: software decode showed 18.5 fps and
// skipped 10% of frames on 2.2 cores; mpv with v4l2m2m dropped none.
//
// Used only when VAAPI is not there, so a desktop Linux box keeps the path it
// had. Its frames arrive in ordinary memory, so everything after the decoder
// is the software path unchanged.
bool vaapiAvailable() {
  static const bool available = [] {
    AVBufferRef* probe = nullptr;
    if (av_hwdevice_ctx_create(&probe, AV_HWDEVICE_TYPE_VAAPI, nullptr, nullptr, 0) < 0) {
      return false;
    }
    av_buffer_unref(&probe);
    return true;
  }();
  return available;
}

// Offered DRM_PRIME (the decoder's own buffers) and the format the frame
// would otherwise be read out into; take DRM_PRIME when it is there.
AVPixelFormat pickDrmPrimeFormat(AVCodecContext* ctx, const AVPixelFormat* formats) {
  for (const AVPixelFormat* p = formats; *p != AV_PIX_FMT_NONE; ++p) {
    if (*p == AV_PIX_FMT_DRM_PRIME) {
      return *p;
    }
  }
  return avcodec_default_get_format(ctx, formats);
}

const AVCodec* v4l2m2mDecoderFor(AVCodecID id) {
  const char* name = nullptr;
  switch (id) {
    case AV_CODEC_ID_H264:       name = "h264_v4l2m2m"; break;
    case AV_CODEC_ID_HEVC:       name = "hevc_v4l2m2m"; break;
    case AV_CODEC_ID_MPEG2VIDEO: name = "mpeg2_v4l2m2m"; break;
    case AV_CODEC_ID_MPEG4:      name = "mpeg4_v4l2m2m"; break;
    case AV_CODEC_ID_VP8:        name = "vp8_v4l2m2m"; break;
    case AV_CODEC_ID_VP9:        name = "vp9_v4l2m2m"; break;
    default: return nullptr;
  }
  return avcodec_find_decoder_by_name(name);
}
#endif

bool codecSupportsHw(const AVCodec* codec) {
  const AVHWDeviceType want = preferredHwDeviceType();
  if (want == AV_HWDEVICE_TYPE_NONE) {
    return false;
  }
  for (int i = 0;; ++i) {
    const AVCodecHWConfig* config = avcodec_get_hw_config(codec, i);
    if (!config) {
      return false;
    }
    if ((config->methods & AV_CODEC_HW_CONFIG_METHOD_HW_DEVICE_CTX) &&
        config->device_type == want) {
      return true;
    }
  }
}

AVPixelFormat pickDecodeFormat(AVCodecContext* ctx, const AVPixelFormat* formats) {
  bool wantHw = ctx->opaque != nullptr;  // opaque flags "hw requested" (see below)
  if (wantHw) {
    const AVPixelFormat want = hwPixelFormat();
    for (const AVPixelFormat* p = formats; *p != AV_PIX_FMT_NONE; ++p) {
      if (*p == want) {
        return *p;
      }
    }
  }
  return avcodec_default_get_format(ctx, formats);
}

struct SharedAvFrameDeleter {
  void operator()(void* p) const {
    auto* frame = reinterpret_cast<AVFrame*>(p);
    av_frame_free(&frame);
  }
};

#ifdef _WIN32
// PICTURES TWO DEVICES SHARE. The decoder's own device copies each picture into
// one of these, on the card, and the output's device reads it: neither ever
// takes the other's lock, and nothing crosses to the processor. A keyed mutex
// puts the copy before the read, and the read before the next copy into the
// same picture, on the card's own clock.
//
// Made, filled and released by the decoder's worker alone. Whoever shows a
// picture holds a lease (DecodedFrame::gpuFrameRef) and only says when it is
// done with it, which no driver can hold up.
class SharedPictures : public std::enable_shared_from_this<SharedPictures> {
 public:
  struct Picture {
    ID3D11Texture2D* decoderSide = nullptr;
    IDXGIKeyedMutex* decoderKey = nullptr;
    ID3D11Texture2D* outputSide = nullptr;   // the same memory, on the output's device
    ID3D11UnorderedAccessView* made = nullptr;   // for one the card makes (card_picture.hpp)
    HANDLE handle = nullptr;                 // its name to any other device of this card
    struct Opened { ID3D11Device* device; ID3D11Texture2D* texture; std::chrono::steady_clock::time_point used; };
    std::vector<Opened> opened;              // where else it has been looked at: a second output, one opened since
    bool leased = false;
  };
  struct Lease {
    std::shared_ptr<SharedPictures> home;
    Picture* picture = nullptr;
    ~Lease() { if (home) home->giveBack(picture); }
  };

  SharedPictures(std::shared_ptr<DecodeDevice> decoder, void* output, const D3D11_TEXTURE2D_DESC& of)
      : decoder_(std::move(decoder)), output_(reinterpret_cast<ID3D11Device*>(output)) {
    output_->AddRef();
    desc_ = {};
    desc_.Width = of.Width;
    desc_.Height = of.Height;
    desc_.MipLevels = 1;
    desc_.ArraySize = 1;
    desc_.Format = of.Format;
    desc_.SampleDesc.Count = 1;
    desc_.Usage = D3D11_USAGE_DEFAULT;
    // A render target too: Direct3D 11's video processor reads nothing else
    // (gpu_effects.cpp, videoProcess).
    desc_.BindFlags = D3D11_BIND_SHADER_RESOURCE | (planar() ? D3D11_BIND_RENDER_TARGET : D3D11_BIND_UNORDERED_ACCESS);
    desc_.MiscFlags = D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX;
  }
  ~SharedPictures() {
    for (const auto& one : pictures_) release(*one);
    if (staging_) staging_->Release();
    output_->Release();
  }

  bool fits(const D3D11_TEXTURE2D_DESC& of) const {
    return of.Width == desc_.Width && of.Height == desc_.Height && of.Format == desc_.Format;
  }

  // One nobody is showing. Waits for one when all are out, as a decoder waits
  // for a surface; null when stopped, or when the card will not make one.
  std::shared_ptr<Lease> take(const std::atomic<bool>& stop) {
    std::unique_lock<std::mutex> hold(mutex_);
    while (!stop.load()) {
      Picture* free = nullptr;
      for (const auto& one : pictures_) {
        if (!one->leased) { free = one.get(); break; }
      }
      if (!free && pictures_.size() < kMost) {
        hold.unlock();
        std::unique_ptr<Picture> made = make();
        hold.lock();
        if (!made) return {};
        pictures_.push_back(std::move(made));
        free = pictures_.back().get();
      }
      if (free) {
        free->leased = true;
        forgetClosed(*free);
        auto lease = std::make_shared<Lease>();
        lease->home = shared_from_this();
        lease->picture = free;
        return lease;
      }
      back_.wait_for(hold, std::chrono::milliseconds(20));
    }
    return {};
  }

  // The decoder's worker: `draw` puts the picture in, on the decoder's device.
  template <class Draw>
  bool fill(Lease& lease, const std::atomic<bool>& stop, Draw&& draw) {
    Picture& p = *lease.picture;
    HRESULT got = static_cast<HRESULT>(WAIT_TIMEOUT);
    while (got == static_cast<HRESULT>(WAIT_TIMEOUT)) {
      if (stop.load()) return false;
      got = p.decoderKey->AcquireSync(0, 50);
    }
    if (got != S_OK) return false;
    auto* ctx = reinterpret_cast<AVD3D11VADeviceContext*>(reinterpret_cast<AVHWDeviceContext*>(decoder_->hw->data)->hwctx);
    ctx->lock(ctx->lock_ctx);
    draw(ctx->device_context, p);
    ctx->unlock(ctx->lock_ctx);
    const bool ok = p.decoderKey->ReleaseSync(0) == S_OK;
    ctx->lock(ctx->lock_ctx);
    ctx->device_context->Flush();   // to the card now, not with this device's next picture
    ctx->unlock(ctx->lock_ctx);
    return ok;
  }

  // The picture as another device of the same card sees it: every output draws
  // the clip straight from the card, not only the one it was started for. A
  // second output, or one opened while the clip played, brought every frame
  // back to the processor (19 a second at 4K) or had a second decoder opened.
  ID3D11Texture2D* on(Lease& lease, ID3D11Device* device) {
    if (device == output_) return lease.picture->outputSide;
    std::lock_guard<std::mutex> hold(openedMutex_);
    const auto now = std::chrono::steady_clock::now();
    Picture& p = *lease.picture;
    for (auto& one : p.opened) {
      if (one.device == device) { one.used = now; return one.texture; }
    }
    if (refused_ == device) return nullptr;
    ID3D11Texture2D* texture = nullptr;
    if (FAILED(device->OpenSharedResource(p.handle, __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&texture))) || !texture) {
      refused_ = device;   // on another card
      return nullptr;
    }
    device->AddRef();
    p.opened.push_back({device, texture, now});
    return texture;
  }

  // Until every lease is back: then this may go, and with it the last calls
  // into the driver, on the worker's thread and nobody else's.
  void waitForAll() {
    std::unique_lock<std::mutex> hold(mutex_);
    back_.wait(hold, [&] {
      return std::none_of(pictures_.begin(), pictures_.end(), [](const auto& one) { return one->leased; });
    });
  }

  // A picture into memory, through the output's device: for the desk's
  // preview, the scopes and outputs on another device. `take2` gets the rows.
  template <class Take>
  bool read(const Lease& lease, Take&& take2) {
    std::lock_guard<std::mutex> hold(staging2_);
    if (!staging_) {
      D3D11_TEXTURE2D_DESC d = desc_;
      d.Usage = D3D11_USAGE_STAGING;
      d.BindFlags = 0;
      d.MiscFlags = 0;
      d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
      if (FAILED(output_->CreateTexture2D(&d, nullptr, &staging_))) staging_ = nullptr;
      if (!staging_) return false;
    }
    ID3D11DeviceContext* ctx = nullptr;
    output_->GetImmediateContext(&ctx);
    if (!ctx) return false;
    bool ok = false;
    {
      SharedPictureRead key(lease.picture->outputSide);
      if (key) {
        ctx->CopyResource(staging_, lease.picture->outputSide);
        ok = true;
      }
    }
    D3D11_MAPPED_SUBRESOURCE map {};
    if (ok) ok = SUCCEEDED(ctx->Map(staging_, 0, D3D11_MAP_READ, 0, &map));
    if (ok) {
      const auto* luma = static_cast<const std::uint8_t*>(map.pData);
      take2(luma, luma + static_cast<std::size_t>(map.RowPitch) * desc_.Height, static_cast<int>(map.RowPitch));
      ctx->Unmap(staging_, 0);
    }
    ctx->Release();
    return ok;
  }

 private:
  // The queue, the pictures on screen and held for a transition, and the
  // desk's own: more than a pipeline ever has out at once.
  static constexpr std::size_t kMost = kMaxVideoFrames + 18;

  bool planar() const { return desc_.Format == DXGI_FORMAT_NV12 || desc_.Format == DXGI_FORMAT_P010; }

  std::unique_ptr<Picture> make() {
    auto* ctx = reinterpret_cast<AVD3D11VADeviceContext*>(reinterpret_cast<AVHWDeviceContext*>(decoder_->hw->data)->hwctx);
    auto p = std::make_unique<Picture>();
    IDXGIResource* shared = nullptr;
    HANDLE handle = nullptr;
    const bool ok =
      SUCCEEDED(ctx->device->CreateTexture2D(&desc_, nullptr, &p->decoderSide)) && p->decoderSide &&
      SUCCEEDED(p->decoderSide->QueryInterface(__uuidof(IDXGIKeyedMutex), reinterpret_cast<void**>(&p->decoderKey))) &&
      SUCCEEDED(p->decoderSide->QueryInterface(__uuidof(IDXGIResource), reinterpret_cast<void**>(&shared))) &&
      SUCCEEDED(shared->GetSharedHandle(&handle)) && handle && (p->handle = handle) &&
      SUCCEEDED(output_->OpenSharedResource(handle, __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&p->outputSide))) &&
      p->outputSide &&
      (planar() || SUCCEEDED(ctx->device->CreateUnorderedAccessView(p->decoderSide, nullptr, &p->made)));
    if (shared) shared->Release();
    if (!ok) {
      release(*p);
      return nullptr;
    }
    return p;
  }
  // An output that has not looked for three seconds was closed.
  void forgetClosed(Picture& p) {
    std::lock_guard<std::mutex> hold(openedMutex_);
    const auto now = std::chrono::steady_clock::now();
    for (auto it = p.opened.begin(); it != p.opened.end();) {
      if (now - it->used < std::chrono::seconds(3)) { ++it; continue; }
      it->texture->Release();
      it->device->Release();
      it = p.opened.erase(it);
    }
  }
  static void release(Picture& p) {
    for (auto& one : p.opened) {
      one.texture->Release();
      one.device->Release();
    }
    if (p.outputSide) p.outputSide->Release();
    if (p.made) p.made->Release();
    if (p.decoderKey) p.decoderKey->Release();
    if (p.decoderSide) p.decoderSide->Release();
    p = Picture {};
  }
  void giveBack(Picture* picture) {
    {
      std::lock_guard<std::mutex> hold(mutex_);
      picture->leased = false;
    }
    back_.notify_all();
  }

  std::shared_ptr<DecodeDevice> decoder_;
  ID3D11Device* output_;
  D3D11_TEXTURE2D_DESC desc_;
  std::mutex mutex_;
  std::condition_variable back_;
  std::vector<std::unique_ptr<Picture>> pictures_;
  std::mutex openedMutex_;
  ID3D11Device* refused_ = nullptr;   // only compared
  std::mutex staging2_;
  ID3D11Texture2D* staging_ = nullptr;
};

// Cards that would not share a picture between two devices, said once. Their
// decoders borrow the output's device, as every one did before.
std::atomic<bool>& cardWillNotShare() {
  static std::atomic<bool> refused {[] {
    const char* v = std::getenv("DECKBOY_DECODE_BORROW");   // the A/B for the copy's cost
    return v && *v && *v != '0';
  }()};
  return refused;
}
#endif

} // namespace

// ============================================================================
// VideoPipeline
// ============================================================================

struct VideoPipeline::Impl {
  // WHERE THIS CLIP'S TIME GOES, this frame and the worst of each: reading the
  // file, the decoder itself, and handing its picture over (converted, or
  // copied where the output's device sees it, waiting for a free one included).
  struct Costs {
    std::atomic<std::uint32_t> readUs {0}, decodeUs {0}, handUs {0}, waitUs {0};
    std::atomic<std::uint64_t> readSum {0}, decodeSum {0}, handSum {0}, frames {0};
    void begin() { readUs = 0; decodeUs = 0; handUs = 0; waitUs = 0; }
  } costs;
  static std::uint32_t since(std::chrono::steady_clock::time_point from) {
    return static_cast<std::uint32_t>(std::chrono::duration_cast<std::chrono::microseconds>(
      std::chrono::steady_clock::now() - from).count());
  }

  VideoOpenParams params;
  std::shared_ptr<void> outputDevice;   // params.d3dDevice, for as long as this may use it
  std::atomic<bool> interrupt {false};
  // Datamosh. `seenFirstKey` is load-bearing: a decoder needs one real
  // keyframe after open or seek or it never produces a picture at all, so the
  // first one always passes and only later ones are dropped.
  std::atomic<bool> datamosh {false};
  // An HDR output is open: HDR frames carry their linear-light copy too.
  std::atomic<bool> hdrLinear {false};
  deckboy::core::hdr::LinearBufferPool linearPool;
  bool seenFirstKey = false;

  // HAP is demuxed, never sent to avcodec: its frames are already GPU-ready
  // block data, and ffmpeg would unpack them to RGB on the CPU. When this is
  // set, nextFrame reads packets and runs the vendored decoder instead.
  bool hapMode = false;
  std::vector<std::uint8_t> hapRgba;

  std::unique_ptr<GuardedFile> guard;   // the file, when it is on a network drive; closed after fmtCtx
  AVFormatContext* fmtCtx = nullptr;
  AVCodecContext* codecCtx = nullptr;
  AVBufferRef* hwDevice = nullptr;
  std::shared_ptr<DecodeDevice> ownDevice;   // the pool's, while this decoder runs on it
#ifdef _WIN32
  std::shared_ptr<SharedPictures> pictures;  // zero-copy frames, on the output's device too
  deckboy::cardpicture::Maker maker;         // pictures the card makes (card_picture.hpp)
  bool cardWontMake = false;
  std::shared_ptr<const DecodedFrame> smallNow;   // the desk's picture of the clip
  double smallAt = 0.0;
  std::uint64_t smallSerial = 0;
#endif
  bool shares = false;          // frames go through `pictures`; else they are the decoder's own surfaces
  bool wontShare = false;       // the card refused: open() starts again on the output's device
  bool cardLost = false;        // Windows reset the card under this decoder
  SwsContext* swsCtx = nullptr;
  int quarterTurns = 0;                  // a rotated file (Android): clockwise quarter turns
  std::vector<std::uint8_t> turnScratch;
  // HDR (PQ/HLG) sources: reshaped to 16-bit 4:4:4 and converted by Deckboy's
  // own HDR->SDR (core/hdr_to_sdr.hpp), rebuilt when the source's tags change.
  SwsContext* hdrSwsCtx = nullptr;
  std::vector<std::uint16_t> hdrPlanes;
  std::shared_ptr<deckboy::core::hdr::Converter> hdrConverter;   // shared with the frames being converted
  std::shared_ptr<PixelPool> hdrPixels = std::make_shared<PixelPool>();   // their RGBA pictures
  // HDR frames being converted while the next one is decoded and brought off
  // the card. One after the other, the two together took a 4K clip past its
  // frame's time on a laptop, though neither did alone.
  std::deque<std::future<DecodedFrame>> ahead;
  std::atomic<bool> halfRate {false};      // see VideoPipeline::setHalfRate
  std::atomic<bool> convertsHdr {false};   // an HDR frame has been converted here
  bool letGo = false;                      // the last frame was let go for it
  bool mayRunAhead = false;   // nextFrame() is asking: a seek or a loop wants its frame now
  bool ranAhead = false;      // the frame just decoded went to `ahead`
  AVFrame* downloads[4] = {};   // what comes off the card, into the same memory again
  long long hdrConverterKey = -1;
  AVPacket* packet = nullptr;
  AVFrame* frame = nullptr;
  AVFrame* swFrame = nullptr;

  int streamIndex = -1;
  AVRational timeBase {1, 1};
  bool zeroCopy = false;      // hw decode on the caller-supplied device
  bool drmFormatWarned = false;   // said once: a DRM-PRIME layout the importer cannot take
  // Hardware decode happened, whether or not the frames avoided a copy. Kept
  // separately from zeroCopy because on two of the three platforms the answer
  // is yes to one and no to the other, and reporting only zeroCopy made a
  // VideoToolbox or VAAPI decode indistinguishable from software.
  bool hwDecode = false;
  bool drainSent = false;
  bool finished = false;
  bool havePending = false;
  DecodedFrame pendingFrame;  // primed by open()
  double dropBeforeSeconds = -1.0;  // seek target: drop earlier frames
  int consecutiveErrors = 0;

  static int interruptCb(void* opaque) {
    return reinterpret_cast<Impl*>(opaque)->interrupt.load() ? 1 : 0;
  }

#ifdef _WIN32
  std::vector<std::shared_ptr<SharedPictures>> spent;
#endif
  // The worker's last act: its pictures, once nobody shows them any more.
  void waitForPictures() {
#ifdef _WIN32
    for (const auto& one : spent) one->waitForAll();
    spent.clear();
#endif
  }

  void closeAll() {
    if (swsCtx) { sws_freeContext(swsCtx); swsCtx = nullptr; }
    if (hdrSwsCtx) { sws_freeContext(hdrSwsCtx); hdrSwsCtx = nullptr; }
    ahead.clear();   // waits for the frames being converted
    for (AVFrame*& f : downloads) av_frame_free(&f);
    swFrame = nullptr;
    if (frame) { av_frame_free(&frame); }
    if (packet) { av_packet_free(&packet); }
    if (codecCtx) { avcodec_free_context(&codecCtx); }
    if (fmtCtx) { avformat_close_input(&fmtCtx); }
    guard.reset();
#ifdef _WIN32
    maker.release();   // before the device it is on
    cardWontMake = false;
#endif
    if (hwDevice) { av_buffer_unref(&hwDevice); }
    if (ownDevice) { decodeDevices().giveBack(ownDevice); ownDevice.reset(); }
#ifdef _WIN32
    if (pictures) { spent.push_back(std::move(pictures)); }   // someone may still be showing them
    pictures.reset();
    smallNow.reset();
#endif
    shares = false;
    streamIndex = -1;
    zeroCopy = false;
    hwDecode = false;
    drainSent = false;
    finished = false;
    havePending = false;
    pendingFrame = DecodedFrame{};
    consecutiveErrors = 0;
  }

  // Back to the in-point on the same open pipeline, for a loop: a seek and a
  // decoder flush, milliseconds, where opening the file again took long
  // enough to empty the frame queue at the seam.
  bool rewind() { return seekTo(params.rewindSeconds >= 0.0 ? params.rewindSeconds : params.startSeconds); }

  bool seekTo(double seconds) {
    if (!std::isfinite(seconds) || seconds < 0 || interrupt.load() || !fmtCtx || streamIndex < 0) {
      return false;
    }
    if (!seekStreamTo(fmtCtx, streamIndex, timeBase, seconds)) {
      return false;
    }
    ahead.clear();
    if (codecCtx) {
      avcodec_flush_buffers(codecCtx);
    }
    drainSent = false;
    finished = false;
    havePending = false;
    pendingFrame = DecodedFrame{};
    consecutiveErrors = 0;
    seenFirstKey = false;
    dropBeforeSeconds = seconds > 0.001 ? seconds : -1.0;
#ifdef _WIN32
    if (seconds != params.rewindSeconds) smallNow.reset();   // the desk's with the first one after a jump
#endif
    return true;
  }

  // See VideoOpenParams::randomAccess.
  bool frameAt(double seconds, DecodedFrame& out) {
    if (interrupt.load() || !fmtCtx || streamIndex < 0) {
      return false;
    }
    const int64_t ts = seekTimestamp(fmtCtx, timeBase, std::max(0.0, seconds));
    if (av_seek_frame(fmtCtx, streamIndex, ts, AVSEEK_FLAG_BACKWARD) < 0) {
      return false;
    }
    ahead.clear();
    drainSent = false;
    finished = false;
    havePending = false;
    consecutiveErrors = 0;
    if (hapMode) {
      return readHapFrame(out);
    }
    avcodec_flush_buffers(codecCtx);
    dropBeforeSeconds = std::max(0.0, seconds);
    for (int budget = 0; budget < 64; ++budget) {
      const int produced = pumpOnce(out);
      if (produced != 0) {
        return produced > 0;
      }
    }
    return false;
  }

  // Pull one HAP packet and expand it. Output is ordinary RGBA32 in the same
  // DecodedFrame the rest of the engine already handles, so nothing downstream
  // needs to know this cue came from HAP.
  bool readHapFrame(DecodedFrame& out) {
    const AVStream* stream = fmtCtx->streams[streamIndex];
    const int width = stream->codecpar->width;
    const int height = stream->codecpar->height;
    if (width <= 0 || height <= 0) {
      return false;
    }
    while (true) {
      if (interrupt.load()) {
        finished = true;
        return false;
      }
      const int readErr = av_read_frame(fmtCtx, packet);
      if (readErr < 0) {
        finished = true;
        return false;
      }
      if (packet->stream_index != streamIndex) {
        av_packet_unref(packet);
        continue;
      }
      deckboy::hap::Frame hapFrame;
      std::string hapError;
      const bool ok =
        deckboy::hap::decodeFrame(packet->data,
                                  static_cast<std::size_t>(packet->size),
                                  hapFrame, hapError) &&
        deckboy::hap::decompressToRgba(hapFrame, width, height, hapRgba,
                                       hapError);
      const double pts = packet->pts != AV_NOPTS_VALUE
                           ? packet->pts * av_q2d(timeBase)
                           : 0.0;
      av_packet_unref(packet);
      if (!ok) {
        if (++consecutiveErrors > kMaxConsecutiveErrors) {
          finished = true;
          return false;
        }
        continue;
      }
      consecutiveErrors = 0;
      out.width = width;
      out.height = height;
      out.format = FramePixelFormat::RGBA32;
      out.pixels = hapRgba;
      out.presentationSeconds = pts;
      return true;
    }
  }

  // The stream carries alpha, and a hardware frame came down without it.
  bool sourceAlpha = false;
  bool alphaLost = false;

  bool openInternal(bool tryHw) {
    closeAll();

    fmtCtx = avformat_alloc_context();
    if (!fmtCtx) {
      return false;
    }
    fmtCtx->interrupt_callback.callback = &Impl::interruptCb;
    fmtCtx->interrupt_callback.opaque = this;
    if (openMedia(&fmtCtx, params.path, interrupt, guard) < 0) {
      fmtCtx = nullptr;  // avformat_open_input frees on failure
      return false;
    }
    if (avformat_find_stream_info(fmtCtx, nullptr) < 0) {
      return false;
    }
    const AVCodec* codec = nullptr;
    streamIndex = findPicture(fmtCtx, &codec);
    if (streamIndex < 0 || !codec) {
      return false;
    }
    if (params.randomAccess) {
      tryHw = false;
      for (unsigned i = 0; i < fmtCtx->nb_streams; ++i) {
        if (static_cast<int>(i) != streamIndex) fmtCtx->streams[i]->discard = AVDISCARD_ALL;
      }
    }
    AVStream* stream = fmtCtx->streams[streamIndex];
#ifdef _WIN32
    if (params.hdrGradeOnCard) {
      const auto trc = stream->codecpar->color_trc;
      const bool stays = trc == AVCOL_TRC_SMPTE2084 ||
                         (trc == AVCOL_TRC_ARIB_STD_B67 && deckboy::cardpicture::trusted() && !cardWillNotShare().load());
      params.format = stays ? FramePixelFormat::NV12 : FramePixelFormat::RGBA32;
      if (!stays) params.d3dDevice = nullptr;   // as a graded SDR clip always was
    }
#endif
    if (streamHasRotation(stream)) {
#if defined(__ANDROID__)
      // A phone's own portrait clips are stored sideways with a rotation
      // note, and Android has no ffmpeg program to fall back to: turn the
      // picture here instead (CPU frames, RGBA). The desk keeps the
      // program, which has always autorotated.
      quarterTurns = streamQuarterTurns(stream);
      if (quarterTurns < 0) return false;
#else
      // An HDR clip is turned as it is converted (Converter::convert420).
      // Through the program every 4K frame was brought off the card, turned by
      // it and sent here as 25 MB before one could be let go, which left a
      // 60 fps portrait clip short of even 30. Everything else, a mirrored
      // picture and a turn that is not a quarter stay with the program, which
      // turns whatever it is given.
      if (!turnsHere(stream)) return false;
      quarterTurns = streamQuarterTurns(stream);
#endif
    }
    timeBase = stream->time_base;

    // HAP: skip the decoder entirely. Everything below this point sets up
    // avcodec, which is exactly what must not happen for HAP.
    hapMode = stream->codecpar->codec_id == AV_CODEC_ID_HAP;
    if (hapMode) {
      packet = av_packet_alloc();
      if (!packet) {
        return false;
      }
      if (params.startSeconds > 0.001) {
        const int64_t ts =
          seekTimestamp(fmtCtx, timeBase, params.startSeconds);
        // HAP is all-intra, so any frame is a valid seek target: no need to
        // decode forward from a keyframe, and no dropBeforeSeconds pass.
        av_seek_frame(fmtCtx, streamIndex, ts, AVSEEK_FLAG_BACKWARD);
      }
      DecodedFrame primed;
      if (!readHapFrame(primed)) {
        return false;
      }
      pendingFrame = std::move(primed);
      havePending = true;
      return true;
    }

    // A PICTURE WITH AN ALPHA CHANNEL (ProRes 4444, QuickTime Animation, a
    // VP9 or PNG clip with alpha). On a Mac, VideoToolbox decodes ProRes 4444
    // with its alpha (ffmpeg asks it for AYUV64 when the stream has alpha),
    // so it stays on the hardware -- and if a frame ever comes down without
    // its alpha, the first one fails the open and the clip reopens in software
    // (alphaLost, the prime below). Elsewhere the hardware decoders have no
    // alpha to give, so such a clip decodes in software from the start.
    alphaLost = false;
    const AVPixFmtDescriptor* sourceDesc = av_pix_fmt_desc_get(static_cast<AVPixelFormat>(stream->codecpar->format));
    sourceAlpha = sourceDesc && (sourceDesc->flags & AV_PIX_FMT_FLAG_ALPHA);
#if defined(__APPLE__)
    // ProRes 4444 / 4444 XQ may report no pixel format before decoding.
    // Use software for these alpha-capable tags rather than risk an opaque
    // VideoToolbox surface being accepted as an ordinary NV12 frame.
    const auto tag = stream->codecpar->codec_tag;
    const bool prores4444 = stream->codecpar->codec_id == AV_CODEC_ID_PRORES &&
                           (tag == 0x68347061u || tag == 0x78347061u); // ap4h, ap4x
    if (sourceAlpha || prores4444) tryHw = false;
#else
    if (sourceAlpha) tryHw = false;
#endif

#if defined(__ANDROID__)
    // The phone's hardware decoder. One that will not take this stream fails
    // at avcodec_open2, and the ordinary software decoder below runs instead.
    // Never for datamosh: it needs the decoder to see broken references.
    if (tryHw && !datamosh.load() && !androidHwDecodeDisabled()) {
      if (const AVCodec* mc = mediacodecDecoderFor(stream->codecpar->codec_id)) {
        codecCtx = avcodec_alloc_context3(mc);
        if (codecCtx && avcodec_parameters_to_context(codecCtx, stream->codecpar) >= 0) {
          codecCtx->opaque = nullptr;
          codecCtx->get_format = &pickDecodeFormat;
          if (avcodec_open2(codecCtx, mc, nullptr) >= 0) {
            hwDecode = true;
            zeroCopy = false;
            return finishOpen();
          }
        }
        avcodec_free_context(&codecCtx);
      }
    }
#endif

#if defined(__linux__) && !defined(__ANDROID__)
    // A V4L2 decoder (the Pi's) when there is no VAAPI. A device that will
    // not take this stream fails at avcodec_open2, and the ordinary decoder
    // below runs as before. Never for datamosh, for the reason given there.
    if (tryHw && !datamosh.load() && preferredHwDeviceType() != AV_HWDEVICE_TYPE_NONE &&
        !vaapiAvailable()) {
      if (const AVCodec* m2m = v4l2m2mDecoderFor(stream->codecpar->codec_id)) {
        codecCtx = avcodec_alloc_context3(m2m);
        if (codecCtx && avcodec_parameters_to_context(codecCtx, stream->codecpar) >= 0) {
          // Ask for NV12, which the copy below moves with two memcpys; a
          // device that cannot give it hands over what it can and swscale
          // converts, as for any software frame.
          if (params.format == FramePixelFormat::NV12) {
            codecCtx->pix_fmt = AV_PIX_FMT_NV12;
          }
          codecCtx->opaque = nullptr;
          codecCtx->get_format = params.drmPrime ? &pickDrmPrimeFormat : &pickDecodeFormat;
          if (avcodec_open2(codecCtx, m2m, nullptr) >= 0) {
            hwDecode = true;
            // Confirmed per frame in convertFrame: a decoder that does not
            // offer DRM_PRIME hands over ordinary frames, read out as before.
            zeroCopy = params.drmPrime;
            return finishOpen();
          }
        }
        avcodec_free_context(&codecCtx);
      }
    }
#endif

    codecCtx = avcodec_alloc_context3(codec);
    if (!codecCtx ||
        avcodec_parameters_to_context(codecCtx, stream->codecpar) < 0) {
      return false;
    }

    // Datamosh decodes in SOFTWARE on purpose. A hardware decoder handed
    // P-frames with no valid reference is driver-dependent - it may smear, it
    // may error, it may reset - and an error run trips kMaxConsecutiveErrors
    // and kills the decode outright. libavcodec conceals predictably and
    // identically on every machine, which is what an effect needs.
    bool useHw = tryHw && codecSupportsHw(codec) && !datamosh.load();
    if (useHw) {
#ifdef _WIN32
      // ZERO-COPY: the frame stays on the card. The decoder has a device of its
      // own and each frame is copied, on the card, into a picture the output's
      // device can read (SharedPictures). It used to decode on the output's own
      // device, so a decoder the driver never let go of stopped the output too,
      // and the two waited for each other's lock on every frame. Elsewhere the
      // frame is downloaded -- which still moves the expensive half, the decode
      // itself, off the CPU.
      //
      // NOT FOR A PICTURE THAT COMES OFF THE CARD ANYWAY: an HLG clip and a
      // turned one are converted on the processor. On the output's own device
      // every one of those copies, and the opening of the decoder, held the
      // lock the output draws under, so the output waited for the clip.
      // ...unless the card makes them itself (card_picture.hpp), which takes a
      // device of the decoder's own.
      const bool leavesTheCard = (quarterTurns != 0 || stream->codecpar->color_trc == AVCOL_TRC_ARIB_STD_B67) &&
                                 (cardWillNotShare().load() || !deckboy::cardpicture::trusted());
      const bool stays = params.d3dDevice && params.format == FramePixelFormat::NV12 && !leavesTheCard;
      if (stays && cardWillNotShare().load()) {
        hwDevice = adoptD3D11Device(params.d3dDevice);
        zeroCopy = hwDevice != nullptr;
      }
#endif
      if (!hwDevice) {
        ownDevice = decodeDevices().take(params.d3dDevice);
        hwDevice = ownDevice && !ownDevice->picturesOnly ? av_buffer_ref(ownDevice->hw) : nullptr;
#if defined(_WIN32)
        shares = stays && hwDevice != nullptr;
        zeroCopy = shares;
#elif defined(__APPLE__)
        // macOS CAN zero-copy without a shared device: a VideoToolbox frame is
        // an IOSurface-backed CVPixelBuffer and any Metal device can wrap it.
        // The NV12 condition is the same one Windows applies -- the RGBA path
        // exists for the CPU effects chain and has to stay on the CPU.
        zeroCopy = hwDevice != nullptr && params.format == FramePixelFormat::NV12;
#else
        zeroCopy = false;
#endif
      }
      useHw = hwDevice != nullptr;
    }
    hwDecode = useHw;
    if (useHw) {
      codecCtx->hw_device_ctx = av_buffer_ref(hwDevice);
      // Surfaces the decoder pool must cover beyond its own reorder needs:
      // MediaEngine's frame queue plus in-flight display/copy frames.
      // Shared frames leave the pool as soon as they are copied.
      codecCtx->extra_hw_frames = shares ? 4 : kMaxVideoFrames + 6;
      codecCtx->opaque = this;  // flags "hw requested" for pickDecodeFormat
    } else {
      zeroCopy = false;
      codecCtx->opaque = nullptr;
    }
    codecCtx->get_format = &pickDecodeFormat;
    codecCtx->thread_count = decodeThreadCount(useHw);
    if (params.randomAccess) {
      codecCtx->thread_type = FF_THREAD_SLICE;
      codecCtx->flags |= AV_CODEC_FLAG_LOW_DELAY;
    }
    if (avcodec_open2(codecCtx, codec, nullptr) < 0) {
      return false;
    }
    return finishOpen();
  }

  // Everything after the decoder is open, whichever decoder it is: buffers,
  // the seek to the cue's start, and one frame primed to prove it all works.
  bool finishOpen() {
    packet = av_packet_alloc();
    frame = av_frame_alloc();
    if (!packet || !frame) {
      return false;
    }

    if (params.startSeconds > 0.001) {
      int64_t ts = seekTimestamp(fmtCtx, timeBase, params.startSeconds);
      if (av_seek_frame(fmtCtx, streamIndex, ts, AVSEEK_FLAG_BACKWARD) >= 0) {
        dropBeforeSeconds = params.startSeconds;
      }
    }

    // Prime the first frame so open() proves the whole pipeline works —
    // validation-before-decode for corrupt files, and the hw→sw retry gate.
    for (int budget = 0; budget < kPrimePacketBudget; ++budget) {
      if (interrupt.load()) {
        return false;
      }
      int produced = pumpOnce(pendingFrame);
      if (alphaLost) {
        return false;   // the hardware dropped the alpha: open() retries in software
      }
      if (wontShare) {
        return false;   // open() retries on the output's own device
      }
      if (produced > 0) {
        havePending = true;
        return true;
      }
      if (produced < 0) {
        return false;  // EOF or fatal before any frame
      }
    }
    return false;
  }

  // Drive demux+decode until one frame is produced.
  // Returns 1 = frame written to `out`, 0 = keep pumping, -1 = EOF/fatal.
  int pumpOnce(DecodedFrame& out) {
    if (finished) {
      return -1;
    }
    const auto askedAt = std::chrono::steady_clock::now();
    int recv = avcodec_receive_frame(codecCtx, frame);
    { const std::uint32_t us = since(askedAt); costs.decodeUs += us; costs.decodeSum += us; }
    if (recv == 0) {
      consecutiveErrors = 0;
      const auto convertStarted = std::chrono::steady_clock::now();
      bool converted = convertFrame(out);
      // Counted inside decodeNs as well; the reader subtracts.
      stageTimings().convertNs += static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(
          std::chrono::steady_clock::now() - convertStarted).count());
      { const std::uint32_t us = since(convertStarted); costs.handUs += us; costs.handSum += us; }
      if (converted) ++costs.frames;
      av_frame_unref(frame);
      return converted ? 1 : 0;  // dropped pre-seek frames keep pumping
    }
    if (recv == AVERROR_EOF) {
      finished = true;
      return -1;
    }
    if (recv != AVERROR(EAGAIN)) {
      if (++consecutiveErrors > kMaxConsecutiveErrors) {
        finished = true;
        return -1;
      }
      return 0;
    }

    // Decoder wants input.
    if (drainSent) {
      return 0;
    }
    while (true) {
      if (interrupt.load()) {
        finished = true;
        return -1;
      }
      const auto readAt = std::chrono::steady_clock::now();
      int readErr = av_read_frame(fmtCtx, packet);
      { const std::uint32_t us = since(readAt); costs.readUs += us; costs.readSum += us; }
      if (readErr == AVERROR_EOF) {
        avcodec_send_packet(codecCtx, nullptr);
        drainSent = true;
        return 0;
      }
      if (readErr < 0) {
        if (++consecutiveErrors > kMaxConsecutiveErrors) {
          finished = true;
          return -1;
        }
        return 0;
      }
      if (packet->stream_index != streamIndex) {
        av_packet_unref(packet);
        continue;
      }
      // ---- Datamosh -------------------------------------------------------
      // Withhold keyframes from the decoder. The following P-frames still
      // carry their motion vectors and residuals, but the reference they
      // compensate against is now whatever was on screen before, so the old
      // picture is dragged along the new motion. The decoder does the work;
      // there is no pixel maths here.
      if (packet->flags & AV_PKT_FLAG_KEY) {
        if (datamosh.load() && seenFirstKey) {
          av_packet_unref(packet);
          continue;
        }
        seenFirstKey = true;
      }
      const auto sentAt = std::chrono::steady_clock::now();
      int sendErr = avcodec_send_packet(codecCtx, packet);
      { const std::uint32_t us = since(sentAt); costs.decodeUs += us; costs.decodeSum += us; }
      av_packet_unref(packet);
      if (sendErr < 0 && sendErr != AVERROR(EAGAIN)) {
        if (++consecutiveErrors > kMaxConsecutiveErrors) {
          finished = true;
          return -1;
        }
      }
      return 0;
    }
  }

  int sourceYcbcrMatrix() const {
    // An RGB file converted to NV12 has YCbCr samples, not an identity
    // (GBR) matrix. Choose the same SDR matrix for the actual conversion
    // and the output metadata; retain explicitly tagged YUV matrices.
    return frame->colorspace == AVCOL_SPC_UNSPECIFIED || frame->colorspace == AVCOL_SPC_RGB
      ? (frame->height <= 576 ? AVCOL_SPC_SMPTE170M : AVCOL_SPC_BT709) : frame->colorspace;
  }

  SDL_Colorspace sourceColorspace() const {
    const bool sd = frame->height <= 576;
    const int matrix = sourceYcbcrMatrix();
    const int primaries = frame->color_primaries == AVCOL_PRI_UNSPECIFIED
      ? (sd ? AVCOL_PRI_SMPTE170M : AVCOL_PRI_BT709) : frame->color_primaries;
    const int transfer = frame->color_trc == AVCOL_TRC_UNSPECIFIED
      ? AVCOL_TRC_BT709 : frame->color_trc;
    return static_cast<SDL_Colorspace>(SDL_DEFINE_COLORSPACE(SDL_COLOR_TYPE_YCBCR,
      frame->color_range == AVCOL_RANGE_JPEG ? SDL_COLOR_RANGE_FULL : SDL_COLOR_RANGE_LIMITED,
      primaries, transfer, matrix, frame->chroma_location));
  }

  // A frame to bring one off the card into: the last one's memory when nobody
  // holds it (25 MB at 4K, slow to be given), else a new one.
  AVFrame* downloadFrame() {
    AVFrame* free = nullptr;
    for (AVFrame*& f : downloads) {
      if (!f && !(f = av_frame_alloc())) return nullptr;
      if (f->buf[0] && !av_frame_is_writable(f)) continue;
      free = f;
      if (f->buf[0]) break;
    }
    if (!free) {
      free = downloads[0];
      av_frame_unref(free);
    }
    const auto* pool = reinterpret_cast<const AVHWFramesContext*>(frame->hw_frames_ctx->data);
    if (free->buf[0] && (free->width != frame->width || free->height != frame->height || pool->sw_format != downloadFormat)) {
      av_frame_unref(free);
    }
    downloadFormat = pool->sw_format;
    // What the last picture carried beside its samples goes.
    while (free->nb_side_data > 0) {
      const int had = free->nb_side_data;
      av_frame_remove_side_data(free, free->side_data[0]->type);
      if (free->nb_side_data >= had) break;
    }
    return free;
  }
  AVPixelFormat downloadFormat = AV_PIX_FMT_NONE;

  // A rotated file that convertHdrFrame takes straight, whatever decodes it:
  // 4:2:0 HDR, a plain quarter turn, at its own size.
  bool turnsHere(const AVStream* stream) const {
    const AVCodecParameters* par = stream->codecpar;
    const int turns = streamQuarterTurns(stream);
    if (turns <= 0 || (par->color_trc != AVCOL_TRC_SMPTE2084 && par->color_trc != AVCOL_TRC_ARIB_STD_B67)) return false;
    if (par->format != AV_PIX_FMT_YUV420P10LE && par->format != AV_PIX_FMT_YUV420P12LE) return false;
    const AVPacketSideData* sd = av_packet_side_data_get(par->coded_side_data, par->nb_coded_side_data,
                                                         AV_PKT_DATA_DISPLAYMATRIX);
    const auto* m = reinterpret_cast<const std::int32_t*>(sd->data);
    if (static_cast<double>(m[0]) * m[4] - static_cast<double>(m[1]) * m[3] < 0.0) return false;   // mirrored
    const int upW = turns % 2 == 1 ? par->height : par->width, upH = turns % 2 == 1 ? par->width : par->height;
    return upW % 2 == 0 && upH % 2 == 0 && (params.targetWidth <= 0 || params.targetWidth == upW) &&
           (params.targetHeight <= 0 || params.targetHeight == upH);
  }

  // An HDR frame (already in system memory) to SDR RGBA at dstW x dstH:
  // swscale only reshapes it to 16-bit 4:4:4 Y'CbCr (no matrix, no range
  // change), then core/hdr_to_sdr.hpp does the colour.
  // `turns` (clockwise quarters) is taken only where the frame goes straight in;
  // `turned` says whether it was, and dstW x dstH is the size before the turn.
  bool convertHdrFrame(AVFrame* src, DecodedFrame& out, int dstW, int dstH, int turns = 0, bool* turned = nullptr) {
    namespace h = deckboy::core::hdr;
    const auto srcFormat = static_cast<AVPixelFormat>(src->format);
    const std::size_t plane = static_cast<std::size_t>(dstW) * dstH;
    h::Source source;
    source.transfer = frame->color_trc == AVCOL_TRC_SMPTE2084 ? h::Transfer::Pq : h::Transfer::Hlg;
    // An HDR tag with no primaries tag is BT.2020 in practice.
    source.bt2020Primaries = frame->color_primaries == AVCOL_PRI_BT2020 ||
                             frame->color_primaries == AVCOL_PRI_UNSPECIFIED;
    if (frame->colorspace == AVCOL_SPC_BT709) { source.kr = 0.2126; source.kb = 0.0722; }
    source.fullRange = frame->color_range == AVCOL_RANGE_JPEG;
    const AVPixFmtDescriptor* desc = av_pix_fmt_desc_get(srcFormat);
    source.bitDepth = desc ? std::clamp(static_cast<int>(desc->comp[0].depth), 8, 16) : 10;
    const long long key = (static_cast<long long>(source.transfer == h::Transfer::Pq) << 40) |
                          (static_cast<long long>(source.bt2020Primaries) << 32) |
                          (static_cast<long long>(frame->colorspace) << 16) |
                          (static_cast<long long>(source.fullRange) << 8) | source.bitDepth;
    if (!hdrConverter || key != hdrConverterKey) {
      hdrConverter = std::make_shared<h::Converter>(source);
      hdrConverterKey = key;
    }
    // 4:2:0 at its own size, off a card (P010) or the processor: straight in.
    // Anything else (4:2:2, 4:4:4, another size) goes through swscale to
    // 16-bit 4:4:4 first.
    const bool card = srcFormat == AV_PIX_FMT_P010LE;
    const bool straight = (card || srcFormat == AV_PIX_FMT_YUV420P10LE || srcFormat == AV_PIX_FMT_YUV420P12LE) &&
                          src->width == dstW && src->height == dstH && src->linesize[0] > 0 && src->linesize[1] > 0 &&
                          hdrConverter->takes420();
    if (turned) *turned = straight;
    if (!straight) {
      hdrSwsCtx = sws_getCachedContext(hdrSwsCtx, src->width, src->height, srcFormat,
                                       dstW, dstH, AV_PIX_FMT_YUV444P16LE, scalerFlags(src->width, dstW),
                                       nullptr, nullptr, nullptr);
      if (!hdrSwsCtx) return false;
      hdrPlanes.reserve(plane * 3 + kScalerSlack);   // see kScalerSlack
      hdrPlanes.resize(plane * 3);
      std::uint8_t* planes[4] = {reinterpret_cast<std::uint8_t*>(hdrPlanes.data()),
                                 reinterpret_cast<std::uint8_t*>(hdrPlanes.data() + plane),
                                 reinterpret_cast<std::uint8_t*>(hdrPlanes.data() + plane * 2), nullptr};
      int lines[4] = {dstW * 2, dstW * 2, dstW * 2, 0};
      if (sws_scale(hdrSwsCtx, src->data, src->linesize, 0, src->height, planes, lines) != dstH) return false;
    }
    out.format = FramePixelFormat::RGBA32;
    out.colorspace = SDL_COLORSPACE_SRGB;
    convertsHdr.store(true, std::memory_order_relaxed);
    out.pixelHome = hdrPixels;
    out.pixels = hdrPixels->take(plane * 4);
    // FOR AN HDR OUTPUT, the highlights too: the same pass also writes the
    // picture in linear light, which the HDR output draws instead of the SDR
    // pixels (everything else keeps those).
    std::shared_ptr<std::vector<std::uint16_t>> linear;
    if (hdrLinear.load(std::memory_order_relaxed)) {
      linear = linearPool.take(plane * 4);
    }
    if (straight) {
      auto samples = [src](int which) { return reinterpret_cast<const std::uint16_t*>(src->data[which]); };
      h::Converter::Planes420 in;
      in.y = samples(0);
      in.cb = samples(1);
      in.cr = card ? in.cb + 1 : samples(2);
      in.yStride = src->linesize[0] / 2;
      in.cStride = src->linesize[1] / 2;
      in.step = card ? 2 : 1;
      in.down = card ? 6 : 0;
      if (mayRunAhead) {
        if (AVFrame* held = av_frame_clone(src)) {   // the same samples, kept until they are read
          out.hdrLinear = linear;
          ahead.push_back(std::async(std::launch::async, [held, in, dstW, dstH, linear, turns, converter = hdrConverter,
                                                          made = std::move(out)]() mutable {
            AVFrame* done = held;
            converter->convert420(in, dstW, dstH, made.pixels.data(), (turns % 2 == 1 ? dstH : dstW) * 4, linear ? linear->data() : nullptr, turns);
            av_frame_free(&done);
            return std::move(made);
          }));
          ranAhead = true;
          return true;
        }
      }
      hdrConverter->convert420(in, dstW, dstH, out.pixels.data(), (turns % 2 == 1 ? dstH : dstW) * 4, linear ? linear->data() : nullptr, turns);
    } else {
      hdrConverter->convert(hdrPlanes.data(), hdrPlanes.data() + plane, hdrPlanes.data() + plane * 2,
                            dstW, dstW, dstH, out.pixels.data(), dstW * 4, linear ? linear->data() : nullptr);
    }
    out.hdrLinear = std::move(linear);
    return true;
  }

  // Fill `out` from the decoded `frame`. Returns false when the frame is
  // dropped (pre-seek-target) — the caller keeps pumping.
  // A rotated file: scale to the size it has before turning, in RGBA, then
  // turn it into the frame upright (quarterTurns clockwise).
  bool convertTurned(AVFrame* src, AVPixelFormat srcFormat, DecodedFrame& out, int dstW, int dstH) {
    const bool sideways = (quarterTurns % 2) == 1;
    const int sw = sideways ? dstH : dstW;
    const int sh = sideways ? dstW : dstH;
    out.format = FramePixelFormat::RGBA32;
    out.colorspace = SDL_COLORSPACE_SRGB;
    out.pixels.resize(static_cast<std::size_t>(dstW) * dstH * 4);
    turnScratch.reserve(static_cast<std::size_t>(sw) * sh * 4 + kScalerSlack);   // see kScalerSlack
    turnScratch.resize(static_cast<std::size_t>(sw) * sh * 4);
    swsCtx = sws_getCachedContext(swsCtx, src->width, src->height, srcFormat, sw, sh, AV_PIX_FMT_RGBA,
                                  scalerFlags(src->width, sw), nullptr, nullptr, nullptr);
    if (!swsCtx) return false;
    const int matrix = frame->colorspace == AVCOL_SPC_UNSPECIFIED
      ? (frame->height <= 576 ? SWS_CS_ITU601 : SWS_CS_ITU709) : frame->colorspace;
    const int* coefficients = sws_getCoefficients(matrix);
    const int fullRange = frame->color_range == AVCOL_RANGE_JPEG ? 1 : 0;
    sws_setColorspaceDetails(swsCtx, coefficients, fullRange, coefficients, 1, 0, 1 << 16, 1 << 16);
    std::uint8_t* dstData[4] = {turnScratch.data(), nullptr, nullptr, nullptr};
    int dstLinesize[4] = {sw * 4, 0, 0, 0};
    if (sws_scale(swsCtx, src->data, src->linesize, 0, src->height, dstData, dstLinesize) != sh) return false;
    const auto* in = reinterpret_cast<const std::uint32_t*>(turnScratch.data());
    auto* o = reinterpret_cast<std::uint32_t*>(out.pixels.data());
    for (int y = 0; y < sh; ++y) {
      const std::uint32_t* row = in + static_cast<std::size_t>(y) * sw;
      for (int x = 0; x < sw; ++x) {
        int ox = x, oy = y;
        if (quarterTurns == 1) { ox = sh - 1 - y; oy = x; }
        else if (quarterTurns == 2) { ox = sw - 1 - x; oy = sh - 1 - y; }
        else if (quarterTurns == 3) { ox = y; oy = sw - 1 - x; }
        o[static_cast<std::size_t>(oy) * dstW + ox] = row[x];
      }
    }
    return true;
  }

#ifdef _WIN32
  // A frame for the output, in a picture both devices see (SharedPictures).
  template <class Draw>
  bool share(DecodedFrame& out, const D3D11_TEXTURE2D_DESC& of, FramePixelFormat format, double seconds, Draw&& draw) {
    if (pictures && !pictures->fits(of)) spent.push_back(std::move(pictures));   // the clip changed size
    if (!pictures) pictures = std::make_shared<SharedPictures>(ownDevice, params.d3dDevice, of);
    const auto waited = std::chrono::steady_clock::now();
    std::shared_ptr<SharedPictures::Lease> lease = pictures->take(interrupt);
    costs.waitUs += since(waited);
    if (!lease || !pictures->fill(*lease, interrupt, draw)) {
      if (interrupt.load()) return false;
      if (ownDevice->removed()) {
        cardLost = finished = true;
      } else {
        wontShare = true;
      }
      return false;
    }
    out = DecodedFrame{};
    const bool planes = format == FramePixelFormat::NV12 || format == FramePixelFormat::P010;
    out.width = planes ? frame->width & ~1 : static_cast<int>(of.Width);
    out.height = planes ? frame->height & ~1 : static_cast<int>(of.Height);
    out.format = format;
    out.presentationSeconds = seconds;
    out.colorspace = planes ? sourceColorspace() : format == FramePixelFormat::RGB10 ? SDL_COLORSPACE_HDR10 : SDL_COLORSPACE_SRGB;
    out.gpuTexture = lease->picture->outputSide;
    out.gpuFrameRef = std::move(lease);
    out.gpuShared = true;
    out.gpuDevice = params.d3dDevice;
    out.gpuKind = DecodedFrame::GpuKind::D3D11Texture;
    return out.width > 0 && out.height > 0;
  }
#endif

#ifdef _WIN32
  // ── MADE ON THE CARD (engine/card_picture.hpp) ───────────────────────────

  deckboy::cardpicture::Constants cardConstants(bool tenBit, int outW, int outH) const {
    deckboy::cardpicture::Constants c;
    c.outWidth = static_cast<std::uint32_t>(outW);
    c.outHeight = static_cast<std::uint32_t>(outH);
    c.srcWidth = static_cast<std::uint32_t>(frame->width & ~1);
    c.srcHeight = static_cast<std::uint32_t>(frame->height & ~1);
    c.turns = static_cast<std::uint32_t>(quarterTurns);
    using T = deckboy::cardpicture::Transfer;
    c.transfer = static_cast<std::uint32_t>(frame->color_trc == AVCOL_TRC_SMPTE2084 ? T::Pq
                                            : frame->color_trc == AVCOL_TRC_ARIB_STD_B67 ? T::Hlg : T::Sdr);
    const bool hdr = c.transfer != 0;
    // As convertHdrFrame reads the same tags; an SDR picture's as its colourspace says.
    c.bt2020 = !hdr || frame->color_primaries == AVCOL_PRI_BT2020 || frame->color_primaries == AVCOL_PRI_UNSPECIFIED;
    const int matrix = hdr ? static_cast<int>(frame->colorspace) : sourceYcbcrMatrix();
    if (matrix == AVCOL_SPC_BT709) { c.kr = 0.2126f; c.kb = 0.0722f; }
    else if (hdr || matrix == AVCOL_SPC_BT2020_NCL) { c.kr = 0.2627f; c.kb = 0.0593f; }
    else { c.kr = 0.299f; c.kb = 0.114f; }
    deckboy::cardpicture::signalRange(c, tenBit, frame->color_range == AVCOL_RANGE_JPEG);
    return c;
  }

  // An HLG clip, or one on its side: ready to draw, upright, without leaving
  // the card. False: this card will not (or not yet be trusted to), and the
  // processor does it.
  bool madeOnCard(DecodedFrame& out, double seconds) {
    auto* framesCtx = reinterpret_cast<AVHWFramesContext*>(frame->hw_frames_ctx->data);
    const bool ten = framesCtx->sw_format == AV_PIX_FMT_P010;
    if (!ten && framesCtx->sw_format != AV_PIX_FMT_NV12) return false;
    auto* decoded = reinterpret_cast<ID3D11Texture2D*>(frame->data[0]);
    const UINT slice = static_cast<UINT>(reinterpret_cast<intptr_t>(frame->data[1]));
    const bool sideways = quarterTurns % 2 == 1;
    const int w = (sideways ? frame->height : frame->width) & ~1, h = (sideways ? frame->width : frame->height) & ~1;
    return makeOnCard(out, seconds, w, h, ten, [&](ID3D11Device* device, ID3D11DeviceContext* ctx) {
      return maker.take(device, ctx, decoded, slice);
    });
  }

  template <class Take>
  bool makeOnCard(DecodedFrame& out, double seconds, int w, int h, bool ten, Take&& take) {
    auto* ctx = reinterpret_cast<AVD3D11VADeviceContext*>(reinterpret_cast<AVHWDeviceContext*>(ownDevice->hw->data)->hwctx);
    ctx->lock(ctx->lock_ctx);
    const bool taken = take(ctx->device, ctx->device_context);
    ctx->unlock(ctx->lock_ctx);
    if (!taken) {
      if (!cardWontMake) std::fprintf(stderr, "decoder: this card will not make the clip's pictures; the processor does\n");
      cardWontMake = true;
      return false;
    }
    const auto constants = cardConstants(ten, w, h);
    const bool hdr = constants.transfer != 0;
    D3D11_TEXTURE2D_DESC of {};
    of.Width = static_cast<UINT>(w);
    of.Height = static_cast<UINT>(h);
    of.Format = hdr ? DXGI_FORMAT_R10G10B10A2_UNORM : DXGI_FORMAT_R8G8B8A8_UNORM;
    return share(out, of, hdr ? FramePixelFormat::RGB10 : FramePixelFormat::RGBA32, seconds,
                 [&](ID3D11DeviceContext* c, SharedPictures::Picture& to) {
                   maker.make(c, to.made, constants);
                   smallPicture(c, nullptr, 0, seconds, ten);
                 }) && withSmall(out);
  }

  // THE DESK'S OWN PICTURE of this clip, fifteen a second, 480 across: brought
  // back by this worker, so the desk never waits for the card (a 4K picture
  // came off it on the main loop for every frame while the multiview was up).
  void smallPicture(ID3D11DeviceContext* ctx, ID3D11Texture2D* decoded, UINT slice, double seconds, bool tenBit) {
    auto* device = reinterpret_cast<AVD3D11VADeviceContext*>(reinterpret_cast<AVHWDeviceContext*>(ownDevice->hw->data)->hwctx)->device;
    std::vector<std::uint8_t> pixels;
    int w = 0, h = 0;
    const bool first = !smallNow;
    if (maker.smallBack(ctx, false, pixels, w, h)) setSmall(std::move(pixels), w, h);
    if (!deckboy::cardpicture::trusted() || cardWontMake || (!first && std::abs(seconds - smallAt) < 0.066)) return;
    if (decoded) {
      D3D11_TEXTURE2D_DESC of {};
      decoded->GetDesc(&of);
      tenBit = of.Format == DXGI_FORMAT_P010;
      if (!maker.take(device, ctx, decoded, slice)) { cardWontMake = true; return; }
    }
    const bool sideways = quarterTurns % 2 == 1;
    const int fullW = sideways ? frame->height : frame->width, fullH = sideways ? frame->width : frame->height;
    if (fullW <= 0 || fullH <= 0) return;
    const double scale = std::min(1.0, 480.0 / std::max(fullW, fullH));
    if (!maker.small(device, ctx, cardConstants(tenBit, std::max(2, static_cast<int>(fullW * scale) & ~1),
                                                std::max(2, static_cast<int>(fullH * scale) & ~1)))) return;
    smallAt = seconds;
    // The first of a clip, or after a seek: with its frame, whatever it takes.
    if (first && maker.smallBack(ctx, true, pixels, w, h)) setSmall(std::move(pixels), w, h);
  }
  void setSmall(std::vector<std::uint8_t>&& pixels, int w, int h) {
    auto made = std::make_shared<DecodedFrame>();
    made->width = w;
    made->height = h;
    made->format = FramePixelFormat::RGBA32;
    made->colorspace = SDL_COLORSPACE_SRGB;
    made->pixels = std::move(pixels);
    made->index = ++smallSerial;
    smallNow = std::move(made);
  }
  bool withSmall(DecodedFrame& out) const {
    out.deskPicture = smallNow;
    return true;
  }
#endif

#ifdef _WIN32
  // The HDR half of bridgeForTest: a 10-bit picture decoded on the processor,
  // put on the card as a hardware decoder hands HDR10 over (P010), or, where
  // the card has no such textures, as the one the card makes of a phone's clip.
  bool hdrOnCardForTest(DecodedFrame& out, double seconds) {
    if (!bridgeForTest() || !params.d3dDevice || params.softwareOnly || datamosh.load() || quarterTurns != 0 ||
        params.format != FramePixelFormat::NV12 || frame->format != AV_PIX_FMT_YUV420P10LE) {
      return false;
    }
    const auto refused = [](const char* why) {
      std::fprintf(stderr, "test: no HDR picture on the card, because %s\n", why);
      return false;
    };
    if (!ownDevice) ownDevice = decodeDevices().take(params.d3dDevice);
    if (!ownDevice) return refused("there is no device for it");
    if (cardWillNotShare().load()) return refused("this card shares none");
    const int w = frame->width & ~1, h = frame->height & ~1;
    const std::size_t luma = static_cast<std::size_t>(w) * h;
    const auto row = [&](int plane, int y) {
      return reinterpret_cast<const std::uint16_t*>(frame->data[plane] + static_cast<std::ptrdiff_t>(y) * frame->linesize[plane]);
    };
    D3D11_TEXTURE2D_DESC of {};
    of.Width = static_cast<UINT>(w);
    of.Height = static_cast<UINT>(h);
    UINT can = 0;
    const bool planes = SUCCEEDED(reinterpret_cast<ID3D11Device*>(params.d3dDevice)->CheckFormatSupport(DXGI_FORMAT_P010, &can)) &&
                        (can & D3D11_FORMAT_SUPPORT_TEXTURE2D) != 0;
    of.Format = planes ? DXGI_FORMAT_P010 : DXGI_FORMAT_R10G10B10A2_UNORM;
    std::vector<std::uint16_t> p010(planes ? luma + luma / 2 : 0);
    std::vector<std::uint32_t> rgb(planes ? 0 : luma);
    for (int y = 0; y < h; ++y) {
      const std::uint16_t* const from = row(0, y);
      const std::uint16_t* const u = row(1, y / 2);
      const std::uint16_t* const v = row(2, y / 2);
      if (planes) {
        for (int x = 0; x < w; ++x) p010[static_cast<std::size_t>(y) * w + x] = static_cast<std::uint16_t>(from[x] << 6);
        if (y % 2 != 0) continue;
        std::uint16_t* const to = p010.data() + luma + static_cast<std::size_t>(y / 2) * w;
        for (int x = 0; x < w / 2; ++x) {
          to[x * 2] = static_cast<std::uint16_t>(u[x] << 6);
          to[x * 2 + 1] = static_cast<std::uint16_t>(v[x] << 6);
        }
        continue;
      }
      // BT.2020, video range, as the clips of the checks are.
      for (int x = 0; x < w; ++x) {
        const double light = (from[x] - 64) / 876.0, cb = (u[x / 2] - 512) / 896.0, cr = (v[x / 2] - 512) / 896.0;
        const auto code = [](double value) { return static_cast<std::uint32_t>(std::lround(std::clamp(value, 0.0, 1.0) * 1023.0)); };
        rgb[static_cast<std::size_t>(y) * w + x] = code(light + 1.4746 * cr) | (code(light - 0.16455 * cb - 0.57135 * cr) << 10) |
                                                   (code(light + 1.8814 * cb) << 20) | (3u << 30);
      }
    }
    if (!share(out, of, planes ? FramePixelFormat::P010 : FramePixelFormat::RGB10, seconds,
               [&](ID3D11DeviceContext* ctx, SharedPictures::Picture& to) {
                 const void* const pixels = planes ? static_cast<const void*>(p010.data()) : rgb.data();
                 ctx->UpdateSubresource(to.decoderSide, 0, nullptr, pixels, of.Width * (planes ? 2 : 4), 0);
               })) {
      return interrupt.load() ? false : refused("the two devices would not share it");
    }
    zeroCopy = true;
    return true;
  }
#endif

  bool convertFrame(DecodedFrame& out) {
    const bool ok = convertPicture(out);
#ifdef _WIN32
    if (ok && bridgeForTest() && params.d3dDevice && !params.softwareOnly && !datamosh.load() && !out.isGpu() &&
        out.format == FramePixelFormat::NV12) {
      if (!ownDevice) ownDevice = decodeDevices().take(params.d3dDevice);
      if (!ownDevice) return true;
      D3D11_TEXTURE2D_DESC of {};
      of.Width = static_cast<UINT>(out.width);
      of.Height = static_cast<UINT>(out.height);
      of.Format = DXGI_FORMAT_NV12;
      DecodedFrame shared;
      if (!share(shared, of, out.format, out.presentationSeconds, [&](ID3D11DeviceContext* ctx, SharedPictures::Picture& to) {
            ctx->UpdateSubresource(to.decoderSide, 0, nullptr, out.pixels.data(), of.Width, 0);
          })) {
        std::fprintf(stderr, "test: the shared picture could not be made\n");
        return false;
      }
      shared.width = out.width;
      shared.height = out.height;
      shared.colorspace = out.colorspace;
      out = std::move(shared);
      zeroCopy = true;
    }
#endif
    return ok;
  }

  bool convertPicture(DecodedFrame& out) {
    if (dropBeforeSeconds >= 0.0) {
      if (frame->best_effort_timestamp != AV_NOPTS_VALUE) {
        const double pts = streamTimeSeconds(frame->best_effort_timestamp, timeBase) - mediaTimeOrigin(fmtCtx);
        double durSec = frame->duration > 0
          ? static_cast<double>(frame->duration) * av_q2d(timeBase)
          : 0.0;
        if (pts + durSec <= dropBeforeSeconds + 1e-6) {
          return false;
        }
      }
      dropBeforeSeconds = -1.0;  // reached the target — stop checking
    }

    // Real presentation time (display order) so telecined / variable-rate
    // video schedules by its actual timestamps rather than a constant-fps
    // counter (which drifts against the audio clock on 3:2-pulldown DVD MPEG-2).
    const double ptsSeconds = streamTimeSeconds(frame->best_effort_timestamp, timeBase);

    // HDR ON AN SDR OUTPUT (tools/check_hdr_sources.py, 2026-10-15). Handed
    // to SDL as a BT.2020 PQ/HLG texture, the conversion is SDL's:
    //  - Direct3D 11 + PQ: right to within a few code values. KEPT zero-copy:
    //    it is the 4K60 case, and the CPU conversion below cannot keep up at
    //    4K (36 ms a frame on 12 cores). Measured with Windows HDR on; an SDR
    //    desktop is unmeasured.
    //  - Direct3D 11 + HLG: dim and washed out (reference white at 192 of 255)
    //  - the software renderer: black, PQ or HLG
    // so everything but D3D11 + PQ is converted here (core/hdr_to_sdr.hpp),
    // the same on every platform, at the cost of the download.
    const bool hdrSource = frame->color_trc == AVCOL_TRC_SMPTE2084 ||
                           frame->color_trc == AVCOL_TRC_ARIB_STD_B67;
    [[maybe_unused]] const bool sdlHandlesHdr = frame->color_trc == AVCOL_TRC_SMPTE2084;  // D3D11 only, below
    // Only a frame with a time of its own: the picture after it goes by that,
    // where one without would take this one's place and the clip would run slow.
    if (hdrSource && halfRate.load(std::memory_order_relaxed) && convertsHdr.load(std::memory_order_relaxed) &&
        frame->best_effort_timestamp != AV_NOPTS_VALUE) {
      letGo = !letGo;
      if (letGo) return false;
    }

#ifdef _WIN32
    // Zero-copy needs a surface layout the compositor can wrap as an SDL
    // texture. Two qualify, and the surface's own software format says which:
    //
    //   NV12 → 8-bit content (SDL_PIXELFORMAT_NV12 / DXGI_FORMAT_NV12)
    //   P010 → 10-bit content (SDL_PIXELFORMAT_P010 / DXGI_FORMAT_P010),
    //          which is what HEVC Main 10, VP9 Profile 2 and AV1 10-bit decode
    //          to on d3d11va
    //
    // P010 used to fall through to the CPU path below, because handing a P010
    // surface to an NV12 texture renders a flat green frame and SDL had no
    // P010 renderer support when that was written. SDL 3.4's D3D11 backend
    // advertises P010 and maps it to DXGI_FORMAT_P010, so a 10-bit surface can
    // now be wrapped directly and skip the full-resolution GPU→CPU download,
    // the swscale pass and the re-upload. Measured on 4K60 HEVC: 39.6fps on
    // the CPU path against 59.99 zero-copy, and the CPU path also discarded
    // the extra depth by converting down to 8-bit NV12 on the way through.
    //
    // Anything that is neither still falls through to the CPU transfer below.
    if (shares && !cardWontMake && ownDevice && frame->format == AV_PIX_FMT_D3D11 && frame->hw_frames_ctx &&
        (quarterTurns != 0 || (hdrSource && !sdlHandlesHdr))) {
      if (madeOnCard(out, ptsSeconds)) return true;
      if (interrupt.load() || wontShare || cardLost) return false;
    }
    if (sdlHandlesHdr && hdrOnCardForTest(out, ptsSeconds)) return true;
    if ((!hdrSource || sdlHandlesHdr) && quarterTurns == 0 && frame->format == AV_PIX_FMT_D3D11 && zeroCopy && frame->hw_frames_ctx) {
      auto* framesCtx = reinterpret_cast<AVHWFramesContext*>(frame->hw_frames_ctx->data);
      const bool wrappable = framesCtx &&
                             (framesCtx->sw_format == AV_PIX_FMT_NV12 ||
                              framesCtx->sw_format == AV_PIX_FMT_P010);
      if (wrappable && shares) {
        auto* decoded = reinterpret_cast<ID3D11Texture2D*>(frame->data[0]);
        const UINT slice = static_cast<UINT>(reinterpret_cast<intptr_t>(frame->data[1]));
        D3D11_TEXTURE2D_DESC of {};
        decoded->GetDesc(&of);
        return share(out, of, framesCtx->sw_format == AV_PIX_FMT_P010 ? FramePixelFormat::P010 : FramePixelFormat::NV12,
                     ptsSeconds, [&](ID3D11DeviceContext* ctx, SharedPictures::Picture& to) {
                       ctx->CopySubresourceRegion(to.decoderSide, 0, 0, 0, 0, decoded, slice, nullptr);
                       smallPicture(ctx, decoded, slice, ptsSeconds, false);
                     }) && withSmall(out);
      }
      if (wrappable) {
        AVFrame* ref = av_frame_clone(frame);
        if (!ref) {
          return false;
        }
        out = DecodedFrame{};
        out.width = frame->width & ~1;
        out.height = frame->height & ~1;
        out.format = framesCtx->sw_format == AV_PIX_FMT_P010
                       ? FramePixelFormat::P010
                       : FramePixelFormat::NV12;
        out.presentationSeconds = ptsSeconds;
        out.colorspace = sourceColorspace();
        out.gpuFrameRef = std::shared_ptr<void>(ref, SharedAvFrameDeleter{});
        out.gpuTexture = ref->data[0];
        out.gpuSubresource = static_cast<int>(reinterpret_cast<intptr_t>(ref->data[1]));
        out.gpuDevice = params.d3dDevice;
        out.gpuKind = DecodedFrame::GpuKind::D3D11Texture;
        return out.width > 0 && out.height > 0;
      }
    }
#endif

#if defined(__APPLE__)
    // ── ZERO-COPY ON macOS ──────────────────────────────────────────────
    //
    // A VideoToolbox frame carries a CVPixelBufferRef in data[3], backed by an
    // IOSurface, and SDL3's Metal renderer can wrap one directly
    // (SDL_PROP_TEXTURE_CREATE_METAL_PIXELBUFFER_POINTER). So the picture goes
    // decoder -> texture with no download, no swscale and no re-upload --
    // which at 4K is most of the cost, far more than the decode itself.
    //
    // SIMPLER THAN THE WINDOWS PATH, and worth saying why: an IOSurface can be
    // wrapped by ANY Metal device, so there is no device to match and no
    // GPU-copy into a texture of our own. The frame IS the texture.
    //
    // ONLY THE FORMATS WE KNOW. A 10-bit decode produces a different pixel
    // buffer type, and handing an unexpected one to a texture that assumes
    // NV12 is precisely how 10-bit HEVC came out flat green on Windows
    // (v0.79.10). Anything else falls through to the CPU path below, which is
    // correct for every format rather than fast for two.
    if (!hdrSource && frame->format == AV_PIX_FMT_VIDEOTOOLBOX && zeroCopy && frame->data[3]) {
      auto* pixelBuffer = reinterpret_cast<CVPixelBufferRef>(frame->data[3]);
      const OSType pixelType = CVPixelBufferGetPixelFormatType(pixelBuffer);
      const bool wrappable =
        pixelType == kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange ||
        pixelType == kCVPixelFormatType_420YpCbCr8BiPlanarFullRange;
      if (wrappable) {
        AVFrame* ref = av_frame_clone(frame);
        if (!ref) {
          return false;
        }
        out = DecodedFrame{};
        out.width = frame->width & ~1;
        out.height = frame->height & ~1;
        out.format = FramePixelFormat::NV12;
        out.colorspace = sourceColorspace();
        out.presentationSeconds = ptsSeconds;
        // The AVFrame ref owns the pixel buffer; holding it is what keeps the
        // IOSurface alive while a texture is wrapped around it.
        out.gpuFrameRef = std::shared_ptr<void>(ref, SharedAvFrameDeleter{});
        out.gpuTexture = ref->data[3];
        out.gpuKind = DecodedFrame::GpuKind::CVPixelBuffer;
        return out.width > 0 && out.height > 0;
      }
    }
#endif

    // CPU output. Hardware frames transfer down first; then swscale (or a
    // straight plane copy) into the packed layout the engine expects.
#if defined(__linux__)
    // The decoder's own buffer, passed on unread: the renderer imports it
    // (engine/drm_prime_import.hpp). Reading it here is what a Pi 3 cannot
    // do in time.
    //
    // ONLY THE LAYOUTS THE IMPORTER KNOWS, as on Windows and macOS: 8-bit
    // NV12 or three-plane 4:2:0. engine/drm_prime_import.hpp picks NV12 or
    // YU12 from the plane count alone, so a 10-bit surface (NV15, P030, P010)
    // was imported as 8-bit: the import failed on every frame and the last
    // picture stayed up, or it drew a wrong one. Anything else goes to the
    // CPU path below, which reads it out through the frame's hardware context
    // (and says so once).
    const auto* drmDesc = frame->format == AV_PIX_FMT_DRM_PRIME
                            ? reinterpret_cast<const AVDRMFrameDescriptor*>(frame->data[0]) : nullptr;
    constexpr std::uint32_t kDrmNv12 = 0x3231564Eu;   // 'N','V','1','2'
    constexpr std::uint32_t kDrmYu12 = 0x32315559u;   // 'Y','U','1','2'
    const bool drmImportable = drmDesc && drmDesc->nb_layers >= 1 &&
                               (drmDesc->layers[0].format == kDrmNv12 || drmDesc->layers[0].format == kDrmYu12);
    if (drmDesc && zeroCopy && !drmImportable && !drmFormatWarned) {
      drmFormatWarned = true;
      std::fprintf(stderr, "[decode] zero-copy display skipped: surface fourcc 0x%08x is not NV12 or YU12; "
                   "reading frames out instead\n",
                   drmDesc->nb_layers >= 1 ? static_cast<unsigned>(drmDesc->layers[0].format) : 0u);
    }
    if (frame->format == AV_PIX_FMT_DRM_PRIME && zeroCopy && frame->data[0] && drmImportable) {
      AVFrame* ref = av_frame_clone(frame);
      if (!ref) {
        return false;
      }
      out = DecodedFrame{};
      out.width = frame->width & ~1;
      out.height = frame->height & ~1;
      out.format = FramePixelFormat::NV12;
      out.colorspace = sourceColorspace();
      out.presentationSeconds = ptsSeconds;
      out.gpuFrameRef = std::shared_ptr<void>(ref, SharedAvFrameDeleter{});
      out.gpuTexture = ref->data[0];   // AVDRMFrameDescriptor*
      out.gpuKind = DecodedFrame::GpuKind::DrmPrime;
      return out.width > 0 && out.height > 0;
    }
#endif

    AVFrame* src = frame;
    if (frame->hw_frames_ctx) {
      swFrame = downloadFrame();
      if (!swFrame) return false;
      if (av_hwframe_transfer_data(swFrame, frame, 0) < 0) {
        av_frame_unref(swFrame);
        return false;
      }
      if (sourceAlpha) {
        const AVPixFmtDescriptor* got = av_pix_fmt_desc_get(static_cast<AVPixelFormat>(swFrame->format));
        if (!got || !(got->flags & AV_PIX_FMT_FLAG_ALPHA)) {
          alphaLost = true;   // see openInternal: a software decode keeps it
          return false;
        }
      }
      av_frame_copy_props(swFrame, frame);
      src = swFrame;
    }
    // A DRM-PRIME frame with no hardware context to read it through holds a
    // descriptor, not pixels: never hand that to the scaler.
    if (src->format == AV_PIX_FMT_DRM_PRIME) {
      return false;
    }
    // Upright: a quarter turn swaps the sides the file is stored with.
    const bool swapped = (quarterTurns % 2) == 1;
    int dstW = params.targetWidth > 0 ? params.targetWidth : swapped ? src->height : src->width;
    int dstH = params.targetHeight > 0 ? params.targetHeight : swapped ? src->width : src->height;
    dstW &= ~1;
    dstH &= ~1;
    const std::size_t bytes = frameBufferSize(params.format, dstW, dstH);
    if (bytes == 0) {
      return false;
    }
    out = DecodedFrame{};
    out.width = dstW;
    out.height = dstH;
    out.format = params.format;
    out.colorspace = params.format == FramePixelFormat::NV12 ? sourceColorspace() : SDL_COLORSPACE_SRGB;
    out.presentationSeconds = ptsSeconds;
    if (!hdrSource) {   // an HDR frame's memory comes from its pool
      out.pixels.reserve(bytes + kScalerSlack);   // see kScalerSlack
      out.pixels.resize(bytes);
    }

    if (hdrSource) {
      if (quarterTurns == 0) return convertHdrFrame(src, out, dstW, dstH);
      // A TURNED HDR FILE (a phone's portrait HDR10 or HLG clip): converted at
      // its stored, sideways size, then turned upright as convertTurned turns
      // an SDR one. Returning straight from the HDR path drew it sideways and
      // squashed into the upright frame.
      const bool sideways = (quarterTurns % 2) == 1;
      const int sw = sideways ? dstH : dstW, sh = sideways ? dstW : dstH;
      // Straight in, it is turned on the way out; only what swscale has had to
      // reshape first (4:4:4, another size) is turned below. That one is not
      // converted beside the next frame: convertHdrFrame does so only straight.
      bool turned = false;
      const std::size_t here = ahead.size();
      if (!convertHdrFrame(src, out, sw, sh, quarterTurns, &turned)) return false;
      if (turned || ahead.size() != here) return true;
      DecodedFrame flat = std::move(out);
      out = DecodedFrame{};
      out.width = dstW;
      out.height = dstH;
      out.presentationSeconds = ptsSeconds;
      if (flat.pixels.size() < static_cast<std::size_t>(sw) * sh * 4) return false;
      out.format = flat.format;
      out.colorspace = flat.colorspace;
      out.pixels.assign(static_cast<std::size_t>(dstW) * dstH * 4, 0);
      // Turned the same way: the SDR pixels (4 bytes each) and, for an HDR
      // output, the linear-light copy (8 bytes each).
      std::shared_ptr<std::vector<std::uint16_t>> linear;
      if (flat.hdrLinear && flat.hdrLinear->size() >= static_cast<std::size_t>(sw) * sh * 4) {
        linear = linearPool.take(static_cast<std::size_t>(dstW) * dstH * 4);
      }
      const auto* in = reinterpret_cast<const std::uint32_t*>(flat.pixels.data());
      auto* o = reinterpret_cast<std::uint32_t*>(out.pixels.data());
      const auto* linIn = linear ? reinterpret_cast<const std::uint64_t*>(flat.hdrLinear->data()) : nullptr;
      auto* linOut = linear ? reinterpret_cast<std::uint64_t*>(linear->data()) : nullptr;
      for (int y = 0; y < sh; ++y) {
        const std::size_t rowAt = static_cast<std::size_t>(y) * sw;
        for (int x = 0; x < sw; ++x) {
          int ox = x, oy = y;
          if (quarterTurns == 1) { ox = sh - 1 - y; oy = x; }
          else if (quarterTurns == 2) { ox = sw - 1 - x; oy = sh - 1 - y; }
          else if (quarterTurns == 3) { ox = y; oy = sw - 1 - x; }
          const std::size_t at = static_cast<std::size_t>(oy) * dstW + ox;
          o[at] = in[rowAt + x];
          if (linOut) linOut[at] = linIn[rowAt + x];
        }
      }
      out.hdrLinear = std::move(linear);
      return true;
    }

    const auto srcFormat = static_cast<AVPixelFormat>(src->format);
    if (quarterTurns > 0) {
      return convertTurned(src, srcFormat, out, dstW, dstH);
    }
    if (params.format == FramePixelFormat::NV12 && srcFormat == AV_PIX_FMT_NV12 &&
        src->width == dstW && src->height == dstH) {
      // Fast path: same-size NV12 — the skip-the-no-op-scale win.
      std::uint8_t* dstY = out.pixels.data();
      std::uint8_t* dstUV = dstY + static_cast<std::size_t>(dstW) * dstH;
      for (int y = 0; y < dstH; ++y) {
        std::memcpy(dstY + static_cast<std::size_t>(y) * dstW,
                    src->data[0] + static_cast<std::size_t>(y) * src->linesize[0], dstW);
      }
      for (int y = 0; y < dstH / 2; ++y) {
        std::memcpy(dstUV + static_cast<std::size_t>(y) * dstW,
                    src->data[1] + static_cast<std::size_t>(y) * src->linesize[1], dstW);
      }
      return true;
    }

    // PLANAR 4:2:0 TO NV12 IS AN INTERLEAVE, not a conversion: the same
    // samples, with the two chroma planes woven into one. Software H.264 and
    // a Raspberry Pi's V4L2 decoder both hand over planar frames, and the
    // general scaler took that path at full cost on every frame.
    if (params.format == FramePixelFormat::NV12 &&
        (srcFormat == AV_PIX_FMT_YUV420P || srcFormat == AV_PIX_FMT_YUVJ420P) &&
        src->width == dstW && src->height == dstH) {
      std::uint8_t* dstY = out.pixels.data();
      std::uint8_t* dstUV = dstY + static_cast<std::size_t>(dstW) * dstH;
      for (int y = 0; y < dstH; ++y) {
        std::memcpy(dstY + static_cast<std::size_t>(y) * dstW,
                    src->data[0] + static_cast<std::size_t>(y) * src->linesize[0], dstW);
      }
      const int chromaW = dstW / 2;
      for (int y = 0; y < dstH / 2; ++y) {
        const std::uint8_t* u = src->data[1] + static_cast<std::size_t>(y) * src->linesize[1];
        const std::uint8_t* v = src->data[2] + static_cast<std::size_t>(y) * src->linesize[2];
        std::uint8_t* uv = dstUV + static_cast<std::size_t>(y) * dstW;
        for (int x = 0; x < chromaW; ++x) {
          uv[2 * x] = u[x];
          uv[2 * x + 1] = v[x];
        }
      }
      return true;
    }

    const AVPixelFormat dstFormat =
      params.format == FramePixelFormat::NV12 ? AV_PIX_FMT_NV12 : AV_PIX_FMT_RGBA;
    // A JPEG's own formats (YUVJ...) are the plain ones, full range, and the
    // range is set below. The scaler renames them inside itself, so asked for
    // one by that name its cached context never matched, and every frame of a
    // Motion JPEG clip built a new one.
    const AVPixelFormat plainFormat = srcFormat == AV_PIX_FMT_YUVJ420P ? AV_PIX_FMT_YUV420P
                                    : srcFormat == AV_PIX_FMT_YUVJ422P ? AV_PIX_FMT_YUV422P
                                    : srcFormat == AV_PIX_FMT_YUVJ444P ? AV_PIX_FMT_YUV444P : srcFormat;
    swsCtx = sws_getCachedContext(swsCtx, src->width, src->height, plainFormat,
                                  dstW, dstH, dstFormat, scalerFlags(src->width, dstW),
                                  nullptr, nullptr, nullptr);
    if (!swsCtx) {
      return false;
    }
    const int matrix = params.format == FramePixelFormat::NV12
      ? sourceYcbcrMatrix()
      : frame->colorspace == AVCOL_SPC_UNSPECIFIED
        ? (frame->height <= 576 ? SWS_CS_ITU601 : SWS_CS_ITU709) : frame->colorspace;
    const int* coefficients = sws_getCoefficients(matrix);
    const int fullRange = frame->color_range == AVCOL_RANGE_JPEG ? 1 : 0;
    if (sws_setColorspaceDetails(swsCtx, coefficients, fullRange, coefficients,
        params.format == FramePixelFormat::NV12 ? fullRange : 1, 0, 1 << 16, 1 << 16) < 0)
      return false;
    std::uint8_t* dstData[4] = {out.pixels.data(), nullptr, nullptr, nullptr};
    int dstLinesize[4] = {0, 0, 0, 0};
    if (params.format == FramePixelFormat::NV12) {
      dstData[1] = out.pixels.data() + static_cast<std::size_t>(dstW) * dstH;
      dstLinesize[0] = dstW;
      dstLinesize[1] = dstW;
    } else {
      dstLinesize[0] = dstW * 4;
    }
    return sws_scale(swsCtx, src->data, src->linesize, 0, src->height,
                     dstData, dstLinesize) == dstH;
  }
};

// THE DECODER'S OWN THREAD.
//
// A driver cannot be told to let go. So everything it might hold on to -- the
// decoder, its device, its pictures, the file -- lives here, on a thread that
// belongs to no playlist, and VideoPipeline only asks it for things and waits.
// The wait ends when the answer is there OR when somebody says stop, so a
// TAKE, STOP, seek or quit never waits for the driver.
//
// A worker that does not come back is SET ASIDE: it keeps all it owns, alive
// and untouched, because the driver may still be writing there. If the call
// returns after all, the worker closes the decoder, hands its device back and
// goes. Past kMostStuck of them, clips decode in software (driverGaveUp).
struct VideoPipeline::Worker : std::enable_shared_from_this<VideoPipeline::Worker> {
  enum class Op { None, Open, Next, Rewind, Seek, At };

  Impl impl;
  std::mutex mutex;
  std::condition_variable forWorker, forCaller;
  Op op = Op::None;           // asked, or being done
  std::chrono::steady_clock::time_point askedAt {};
  bool result = false;
  double seconds = 0.0;
  DecodedFrame frame;
  bool started = false;
  bool closing = false;
  bool closed = false;        // the decoder and its file are gone
  bool aside = false;
  std::uint64_t handed = 0;   // frames given since open (the test wedge counts them)
  std::shared_ptr<DecodeDevice> deviceNow;   // for whoever sets it aside
  std::atomic<bool> zeroCopy {false}, hwDecode {false}, lost {false};

  static constexpr int kMostStuck = 4;
  struct Aside {
    std::shared_ptr<Worker> worker;
    std::chrono::steady_clock::time_point since;
    bool told = false;
  };
  struct Everyone {
    std::mutex mutex;
    std::condition_variable gone;
    int running = 0;                 // worker threads not yet over
    std::vector<Aside> aside;
  };
  // Never destroyed: a stuck worker outlives main().
  static Everyone& everyone() {
    static Everyone* const all = new Everyone;
    return *all;
  }

  // Decoders the driver has not let go of for two seconds. One that only had
  // a long frame to finish is not one of them.
  static int stuck() {
    Everyone& all = everyone();
    std::lock_guard<std::mutex> hold(all.mutex);
    int count = 0;
    const auto now = std::chrono::steady_clock::now();
    for (Aside& one : all.aside) {
      if (now - one.since < std::chrono::seconds(2)) continue;
      ++count;
      if (!one.told) {
        one.told = true;
        std::fprintf(stderr, "decoder: a call into the graphics driver has not come back; it was set aside with its "
                     "device, and the clip goes on without it\n");
      }
    }
    return count;
  }

  void start() {
    if (started) return;
    started = true;
    {
      Everyone& all = everyone();
      std::lock_guard<std::mutex> hold(all.mutex);
      ++all.running;
    }
    std::thread([self = shared_from_this()]() mutable {
      deckboyReleaseSdlStateAtThreadExit();
      self->run();
      self.reset();   // its last member goes here, on this thread
      Everyone& all = everyone();
      std::lock_guard<std::mutex> hold(all.mutex);
      --all.running;
      all.gone.notify_all();
    }).detach();
  }

  // Ask, and wait for the answer or for a stop. False when stopped: what was
  // asked may still be going on in there, and nobody reads it any more.
  bool ask(Op what, double at = 0.0) {
    std::unique_lock<std::mutex> hold(mutex);
    if (!started || closing || impl.interrupt.load() || op != Op::None) return false;
    op = what;
    askedAt = std::chrono::steady_clock::now();
    seconds = at;
    forWorker.notify_one();
    forCaller.wait(hold, [&] { return op == Op::None || impl.interrupt.load(); });
    return op == Op::None && result;
  }

  void stop() {
    impl.interrupt.store(true);
    { std::lock_guard<std::mutex> hold(mutex); }   // whoever waits is waiting by now
    forCaller.notify_all();
  }

  // The decoder closed, or a quarter of a second gone: long enough for any
  // healthy one (a Pi has only one hardware decoder, and the next clip needs
  // it free), short enough for a show.
  void close() {
    impl.interrupt.store(true);
    std::unique_lock<std::mutex> hold(mutex);
    if (!started || closing) return;
    closing = true;
    forWorker.notify_one();
    // One that has been in the same call for longer than that already is not
    // about to come out of it: a TAKE off a hung clip waits for nothing.
    const bool longGone = op != Op::None && std::chrono::steady_clock::now() - askedAt > std::chrono::milliseconds(400);
    if (forCaller.wait_for(hold, std::chrono::milliseconds(longGone ? 5 : 250), [&] { return closed; })) return;
    aside = true;
    decodeDevices().setAside(deviceNow, true);
    Everyone& all = everyone();
    std::lock_guard<std::mutex> list(all.mutex);
    all.aside.push_back({shared_from_this(), std::chrono::steady_clock::now()});
  }

  void run() {
    std::unique_lock<std::mutex> hold(mutex);
    while (true) {
      forWorker.wait(hold, [&] { return op != Op::None || closing; });
      if (op == Op::None) break;
      const Op what = op;
      const double at = seconds;
      hold.unlock();
      DecodedFrame made;
      const bool ok = perform(what, at, made);
      hold.lock();
      frame = std::move(made);
      result = ok;
      lost.store(impl.cardLost);
      op = Op::None;
      forCaller.notify_all();
      if (closing) break;
    }
    frame = DecodedFrame{};
    hold.unlock();
    impl.closeAll();
    hold.lock();
    closed = true;
    forCaller.notify_all();
    const bool wasAside = aside;
    const std::shared_ptr<DecodeDevice> device = std::move(deviceNow);
    hold.unlock();
    if (wasAside) {
      decodeDevices().setAside(device, false);
      Everyone& all = everyone();
      std::lock_guard<std::mutex> list(all.mutex);
      for (auto it = all.aside.begin(); it != all.aside.end(); ++it) {
        if (it->worker.get() != this) continue;
        if (it->told) std::fprintf(stderr, "decoder: the graphics driver let go after all; that decoder is closed\n");
        all.aside.erase(it);
        break;
      }
    }
    impl.waitForPictures();
  }

  bool perform(Op what, double at, DecodedFrame& out) {
    switch (what) {
      case Op::Open: {
        const bool ok = open();
        zeroCopy.store(impl.zeroCopy);
        hwDecode.store(impl.hwDecode);
        return ok;
      }
      case Op::Next:
        impl.costs.begin();
        wedgeForTest();
        if (!next(out)) return false;
        ++handed;
        return true;
      case Op::Rewind: return impl.rewind();
      case Op::Seek: return impl.seekTo(at);
      case Op::At: return impl.frameAt(at, out);
      case Op::None: break;
    }
    return false;
  }

  bool open() {
    const bool hardware = !impl.params.softwareOnly && stuck() < kMostStuck;
    const auto attempt = [&](bool hw) {
      const bool ok = impl.openInternal(hw);
      std::lock_guard<std::mutex> hold(mutex);
      deviceNow = impl.ownDevice;
      return ok;
    };
    if (hardware && attempt(true)) return true;
#ifdef _WIN32
    if (impl.wontShare && !impl.interrupt.load()) {
      impl.wontShare = false;
      if (!cardWillNotShare().exchange(true)) {
        std::fprintf(stderr, "decoder: this graphics card will not share a picture between two devices; "
                     "clips decode on the output's own\n");
      }
      if (attempt(true)) return true;
    }
#endif
    if (impl.interrupt.load()) return false;
    return attempt(false);   // hw failed — retry pure software
  }

  bool next(DecodedFrame& out);

  // DECKBOY_TEST_DECODE_WEDGE="frame:times:deaf": from that frame of a decode
  // on, a call that ignores stop, as a driver's does, for the first so many
  // decodes that get there; "lock" also takes the device's lock with it, and
  // "=seconds" lets go after that long. (Without a third part it is the
  // engine's own wedge, which does stop: decoderWedgedForTest.) A software
  // decode never goes into the driver, so it never sticks.
  void wedgeForTest() {
    struct Spec { std::uint64_t frame = 0; std::atomic<int> left {0}; bool lock = false; double seconds = 1.0e9; };
    static Spec* const spec = [] {
      auto* s = new Spec;
      const char* text = std::getenv("DECKBOY_TEST_DECODE_WEDGE");
      const char* first = text ? std::strchr(text, ':') : nullptr;
      const char* second = first ? std::strchr(first + 1, ':') : nullptr;
      if (!second) return s;
      s->frame = std::strtoull(text, nullptr, 10);
      s->left.store(std::atoi(first + 1));
      s->lock = std::strncmp(second + 1, "lock", 4) == 0;
      if (const char* eq = std::strchr(second, '=')) s->seconds = std::max(0, std::atoi(eq + 1));
      return s;
    }();
    if (spec->left.load() <= 0 || handed < spec->frame || impl.params.softwareOnly || stuck() >= kMostStuck ||
        spec->left.fetch_sub(1) <= 0) {
      return;
    }
    std::fprintf(stderr, "test: a decoder is stuck from here on%s\n", spec->lock ? ", with its device's lock" : "");
#ifdef _WIN32
    ID3D10Multithread* held = nullptr;
    if (spec->lock) {
      ID3D11Device* device = impl.hwDevice
        ? reinterpret_cast<AVD3D11VADeviceContext*>(reinterpret_cast<AVHWDeviceContext*>(impl.hwDevice->data)->hwctx)->device
        : nullptr;
      if (device) device->QueryInterface(__uuidof(ID3D10Multithread), reinterpret_cast<void**>(&held));
      if (held) held->Enter();
    }
#endif
    const auto until = std::chrono::steady_clock::now() + std::chrono::duration<double>(spec->seconds);
    while (std::chrono::steady_clock::now() < until) std::this_thread::sleep_for(std::chrono::milliseconds(20));
#ifdef _WIN32
    if (held) {
      held->Leave();
      held->Release();
    }
#endif
  }
};

VideoPipeline::VideoPipeline() : worker_(std::make_shared<Worker>()) {}
VideoPipeline::~VideoPipeline() { close(); }

bool VideoPipeline::open(const VideoOpenParams& params) {
  // The opening worker may not have started when the desk cancels it. Do
  // not start any file or hardware work once this pipeline is stopped.
  if (worker_->impl.interrupt.load()) return false;
  worker_->impl.params = params;
  // Must be set before openInternal: it decides hardware vs software decode.
  worker_->impl.datamosh.store(params.datamosh);
#ifdef _WIN32
  outputDevice_ = holdDecodeDevice(params.d3dDevice);   // as long as pictures may be made on it
  worker_->impl.outputDevice = outputDevice_;
#endif
  worker_->start();
  return worker_->ask(Worker::Op::Open);
}

bool VideoPipeline::Worker::next(DecodedFrame& out) {
  if (impl.havePending) {
    out = std::move(impl.pendingFrame);
    impl.pendingFrame = DecodedFrame{};
    impl.havePending = false;
    return true;
  }
  if (impl.hapMode) {
    // No decoder to pump: one packet in, one frame out.
    return !impl.finished && impl.readHapFrame(out);
  }
  const auto asked = std::chrono::steady_clock::now();
  auto& ahead = impl.ahead;
  while (!impl.interrupt.load()) {
    if (ahead.size() >= 2 || (impl.finished && !ahead.empty())) {
      out = ahead.front().get();
      ahead.pop_front();
      StageTimings& t = stageTimings();
      t.decodeNs += static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now() - asked).count());
      t.decoded += 1;
      return true;
    }
    impl.mayRunAhead = true;
    impl.ranAhead = false;
    int produced = impl.pumpOnce(out);
    impl.mayRunAhead = false;
    if (impl.ranAhead) continue;
    if (produced > 0 && !ahead.empty()) {   // converted at once, but others are before it
      std::promise<DecodedFrame> ready;
      ready.set_value(std::move(out));
      ahead.push_back(ready.get_future());
      continue;
    }
    if (produced > 0) {
      StageTimings& t = stageTimings();
      t.decodeNs += static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now() - asked).count());
      t.decoded += 1;
      return true;
    }
    if (produced < 0 && ahead.empty()) {
      // A card that Windows reset gives errors until the file runs out: that
      // is not the end of the clip.
      if (impl.ownDevice && impl.ownDevice->removed()) impl.cardLost = true;
      return false;
    }
  }
  return false;
}

bool VideoPipeline::nextFrame(DecodedFrame& out) {
  if (!worker_->ask(Worker::Op::Next)) return false;
  out = std::move(worker_->frame);
  worker_->frame = DecodedFrame{};
  return true;
}

FramePixelFormat VideoPipeline::format() const { return worker_->impl.params.format; }

bool VideoPipeline::reaches(void* d3dDevice) const {
#ifdef _WIN32
  std::shared_ptr<DecodeDevice> device;
  {
    std::lock_guard<std::mutex> hold(worker_->mutex);
    device = worker_->deviceNow;
  }
  if (!d3dDevice || !device || !device->hw || !worker_->zeroCopy.load()) return false;
  const auto cardOf = [](ID3D11Device* one) {
    std::uint64_t luid = 0;
    if (IDXGIAdapter* adapter = adapterOf(one, &luid)) adapter->Release();
    return luid;
  };
  const auto* ctx = reinterpret_cast<const AVHWDeviceContext*>(device->hw->data);
  return ctx->type == AV_HWDEVICE_TYPE_D3D11VA &&
         cardOf(reinterpret_cast<const AVD3D11VADeviceContext*>(ctx->hwctx)->device) ==
           cardOf(reinterpret_cast<ID3D11Device*>(d3dDevice));
#else
  (void) d3dDevice;
  return false;
#endif
}

std::string VideoPipeline::frameCosts() const {
  const auto& c = worker_->impl.costs;
  char said[160];
  std::snprintf(said, sizeof(said), "reading %.1f, decoding %.1f, handing it over %.1f (%.1f of that waiting for a free picture)",
                c.readUs.load() / 1000.0, c.decodeUs.load() / 1000.0, c.handUs.load() / 1000.0, c.waitUs.load() / 1000.0);
  return said;
}

std::string VideoPipeline::averageCosts() const {
  const auto& c = worker_->impl.costs;
  const double n = std::max<double>(1.0, static_cast<double>(c.frames.load())) * 1000.0;
  char said[160];
  std::snprintf(said, sizeof(said), "%llu pictures, on average reading %.2f ms, decoding %.2f, handing over %.2f",
                static_cast<unsigned long long>(c.frames.load()), static_cast<double>(c.readSum.load()) / n,
                static_cast<double>(c.decodeSum.load()) / n, static_cast<double>(c.handSum.load()) / n);
  return said;
}

bool VideoPipeline::zeroCopyActive() const { return worker_->zeroCopy.load(); }
bool VideoPipeline::cardLost() const { return worker_->lost.load(); }

const char* VideoPipeline::hardwareDecodeName() const {
  return worker_->hwDecode.load() ? hwDeviceName() : "software";
}

void* VideoPipeline::device() const {
  return worker_->zeroCopy.load() ? outputDevice_.get() : nullptr;
}

bool VideoPipeline::rewind() { return worker_->ask(Worker::Op::Rewind); }
bool VideoPipeline::seekTo(double seconds) { return worker_->ask(Worker::Op::Seek, seconds); }

bool VideoPipeline::frameAt(double seconds, DecodedFrame& out) {
  if (!worker_->ask(Worker::Op::At, seconds)) return false;
  out = std::move(worker_->frame);
  worker_->frame = DecodedFrame{};
  return true;
}

void VideoPipeline::requestStop() { worker_->stop(); }

void VideoPipeline::setDatamosh(bool enabled) { worker_->impl.datamosh.store(enabled); }
void VideoPipeline::setHdrLinear(bool enabled) { worker_->impl.hdrLinear.store(enabled); }

void VideoPipeline::close() { worker_->close(); }

bool decodersBorrow() {
#ifdef _WIN32
  return cardWillNotShare().load();
#else
  return false;
#endif
}
int stuckDecoders() { return VideoPipeline::Worker::stuck(); }
int mostStuckDecoders() { return VideoPipeline::Worker::kMostStuck; }

void prepareDecodeDevices(void* outputDevice) {
  std::shared_ptr<void> held = holdDecodeDevice(outputDevice);
  if (preferredHwDeviceType() == AV_HWDEVICE_TYPE_NONE) return;
  std::thread([held]() { decodeDevices().prepare(held.get(), 2); }).detach();
}

bool finishDecoders(int milliseconds) {
  auto& all = VideoPipeline::Worker::everyone();
  std::unique_lock<std::mutex> hold(all.mutex);
  return all.gone.wait_for(hold, std::chrono::milliseconds(milliseconds), [&] { return all.running == 0; });
}

// ============================================================================
// AudioPipeline
// ============================================================================

// One demuxer and one clock for split mono. The graph pads timestamp gaps and
// short streams before joining; atempo runs ONCE on the joined channels.
struct MonoAudioJoin {
  struct Track { int index; AVCodecContext* decoder; AVFilterContext* source; };
  AudioOpenParams params;
  // Belongs to the AudioPipeline, and outlives this join. Open/rewind may
  // create or destroy a join while another thread requests cancellation;
  // the canceller must not have to look at the join's object or its pointer.
  const std::atomic<bool>& interrupted;
  explicit MonoAudioJoin(const std::atomic<bool>& stop) : interrupted(stop) {}
  std::unique_ptr<GuardedFile> guard;   // the file, when it is on a network drive; closed after format
  AVFormatContext* format = nullptr;
  AVFilterGraph* graph = nullptr;
  AVFilterContext* sink = nullptr;
  AVPacket* packet = nullptr;
  AVFrame* frame = nullptr;
  std::vector<Track> tracks;
  std::vector<std::int16_t> pending;
  std::size_t offset = 0;
  bool eof = false;
  double origin = 0.0;
  ~MonoAudioJoin() { close(); }
  void close() {
    for (auto& t : tracks) avcodec_free_context(&t.decoder);
    tracks.clear();
    av_frame_free(&frame);
    av_packet_free(&packet);
    avfilter_graph_free(&graph);
    sink = nullptr;
    avformat_close_input(&format);
    guard.reset();
    pending.clear(); offset = 0; eof = false;
  }
  bool open(const AudioOpenParams& p) {
    if (interrupted.load()) return false;
    close(); params = p;
    if (interrupted.load()) return false;
    format = avformat_alloc_context();
    if (!format) return false;
    format->interrupt_callback = {[](void* ctx) {
      return static_cast<MonoAudioJoin*>(ctx)->interrupted.load() ? 1 : 0;
    }, this};
    if (openMedia(&format, p.path, interrupted, guard) < 0 ||
        avformat_find_stream_info(format, nullptr) < 0) return false;
    origin = format->start_time == AV_NOPTS_VALUE ? 0.0
      : static_cast<double>(format->start_time) / AV_TIME_BASE;
    for (unsigned i = 0; i < format->nb_streams; ++i) {
      const auto* par = format->streams[i]->codecpar;
      if (par->codec_type != AVMEDIA_TYPE_AUDIO) continue;
      if (par->ch_layout.nb_channels != 1 || tracks.size() == static_cast<std::size_t>(kMaxCueAudioSources)) return false;
      const AVCodec* codec = avcodec_find_decoder(par->codec_id);
      AVCodecContext* decoder = codec ? avcodec_alloc_context3(codec) : nullptr;
      if (!decoder) return false;
      tracks.push_back({static_cast<int>(i), decoder, nullptr});
      if (avcodec_parameters_to_context(decoder, par) < 0 ||
          avcodec_open2(decoder, codec, nullptr) < 0) return false;
    }
    if (tracks.size() < 2 || format->duration == AV_NOPTS_VALUE) return false;
    const double duration = static_cast<double>(format->duration) / AV_TIME_BASE;
    if (!(duration > p.startSeconds)) return false;
    graph = avfilter_graph_alloc();
    if (!graph) return false;
    graph->nb_threads = 1;
    if (avfilter_graph_create_filter(&sink, avfilter_get_by_name("abuffersink"),
                                     "joined", nullptr, nullptr, graph) < 0) return false;
    AVFilterInOut* outputs = nullptr;
    AVFilterInOut* inputs = avfilter_inout_alloc();
    if (!inputs) return false;
    inputs->name = av_strdup("out"); inputs->filter_ctx = sink; inputs->pad_idx = 0;
    std::string chain;
    bool valid = true;
    for (std::size_t i = 0; i < tracks.size() && valid; ++i) {
      auto& t = tracks[i];
      const auto tb = format->streams[t.index]->time_base;
      const char* sample = av_get_sample_fmt_name(t.decoder->sample_fmt);
      if (!sample) { valid = false; break; }
      const std::string name = "in" + std::to_string(i);
      const std::string args = "time_base=" + std::to_string(tb.num) + "/" + std::to_string(tb.den)
        + ":sample_rate=" + std::to_string(t.decoder->sample_rate)
        + ":sample_fmt=" + sample + ":channel_layout=mono";
      if (avfilter_graph_create_filter(&t.source, avfilter_get_by_name("abuffer"),
                                       name.c_str(), args.c_str(), nullptr, graph) < 0) {
        valid = false; break;
      }
      AVFilterInOut* out = avfilter_inout_alloc();
      if (!out) { valid = false; break; }
      out->name = av_strdup(name.c_str()); out->filter_ctx = t.source;
      out->pad_idx = 0; out->next = outputs; outputs = out;
      chain += "[" + name + "]asetpts=PTS-" + std::to_string(origin) + "/TB,aresample="
        + std::to_string(p.sampleRate) + ":async=1:first_pts=0,apad=whole_dur="
        + std::to_string(duration) + ",atrim=start=" + std::to_string(p.startSeconds)
        + ":end=" + std::to_string(duration)
        + ",asetpts=PTS-STARTPTS,asetnsamples=n=1024:p=1"
        // amerge (more than eight, below) needs each input's layout named.
        + (tracks.size() > 8 ? ",aformat=channel_layouts=mono" : "") + "[a" + std::to_string(i) + "];";
    }
    for (std::size_t i = 0; i < tracks.size(); ++i) chain += "[a" + std::to_string(i) + "]";
    if (tracks.size() <= 8) {
      AVChannelLayout layout {};
      av_channel_layout_default(&layout, static_cast<int>(tracks.size()));
      char layoutName[128] {};
      av_channel_layout_describe(&layout, layoutName, sizeof(layoutName));
      chain += "join=inputs=" + std::to_string(tracks.size()) + ":channel_layout=" + layoutName + ":map=";
      for (std::size_t i = 0; i < tracks.size(); ++i) {
        char channel[32] {};
        av_channel_name(channel, sizeof(channel), av_channel_layout_channel_from_index(&layout, static_cast<unsigned>(i)));
        chain += (i ? "|" : "") + std::to_string(i) + ".0-" + channel;
      }
      av_channel_layout_uninit(&layout);
    } else {
      // MORE THAN EIGHT: most counts have no named layout (9, 11, 13...),
      // so join has no channel names to map onto. amerge lays the tracks
      // side by side in order without one; every track is padded to the
      // same length above, so none is cut short.
      chain += "amerge=inputs=" + std::to_string(tracks.size());
    }
    // Equal-sized input blocks keep join from losing the last partial block of
    // a shorter/resampled track. Remove that block's padding after the join.
    chain += ",atrim=duration=" + std::to_string(duration - p.startSeconds);
    chain += "," + deckboy::core::playerAudioSpeedFilter(p.speed, p.tape, p.sampleRate);
    chain += ",aformat=sample_fmts=s16:sample_rates=" + std::to_string(p.sampleRate) + "[out]";
    const int parsed = valid ? avfilter_graph_parse_ptr(graph, chain.c_str(), &inputs, &outputs, nullptr) : -1;
    avfilter_inout_free(&inputs); avfilter_inout_free(&outputs);
    if (parsed < 0 || avfilter_graph_config(graph, nullptr) < 0) return false;
    packet = av_packet_alloc(); frame = av_frame_alloc();
    return packet && frame;
  }
  bool receive(Track& t) {
    while (!interrupted.load()) {
      const int err = avcodec_receive_frame(t.decoder, frame);
      if (err == AVERROR(EAGAIN) || err == AVERROR_EOF) return true;
      if (err < 0) return false;
      frame->pts = frame->best_effort_timestamp;
      const int added = av_buffersrc_add_frame_flags(t.source, frame, AV_BUFFERSRC_FLAG_KEEP_REF);
      av_frame_unref(frame);
      if (added < 0) return false;
    }
    return false;
  }
  int read(std::int16_t* out, int maximum) {
    const int width = static_cast<int>(tracks.size());
    if (interrupted.load() || width <= 0) return 0;
    maximum -= maximum % width;
    if (maximum <= 0) return 0;
    while (pending.empty() && !interrupted.load()) {
      int err = av_buffersink_get_frame(sink, frame);
      if (err == 0) {
        const auto* data = reinterpret_cast<const std::int16_t*>(frame->data[0]);
        pending.assign(data, data + static_cast<std::size_t>(frame->nb_samples) * width);
        av_frame_unref(frame); offset = 0; break;
      }
      if (err == AVERROR_EOF) return 0;
      if (err != AVERROR(EAGAIN) || eof) return -1;
      err = av_read_frame(format, packet);
      if (err == AVERROR_EOF) {
        for (auto& t : tracks) {
          if (avcodec_send_packet(t.decoder, nullptr) < 0 || !receive(t) ||
              av_buffersrc_add_frame_flags(t.source, nullptr, 0) < 0) return -1;
        }
        eof = true;
      } else if (err < 0) { return -1;
      } else {
        bool ok = true;
        for (auto& t : tracks) if (t.index == packet->stream_index) {
          ok = avcodec_send_packet(t.decoder, packet) >= 0 && receive(t); break;
        }
        av_packet_unref(packet);
        if (!ok) return -1;
      }
    }
    // A stop may have ended the receive loop before it produced a frame.
    // Do not form a pointer into an empty vector or release queued sound.
    if (pending.empty() || interrupted.load()) return 0;
    const std::size_t count = std::min(pending.size() - offset, static_cast<std::size_t>(maximum));
    std::memcpy(out, pending.data() + offset, count * sizeof(*out));
    offset += count;
    if (offset == pending.size()) { pending.clear(); offset = 0; }
    return static_cast<int>(count);
  }
};

struct AudioPipeline::Impl {
  AudioOpenParams params;
  double originalStartSeconds = 0.0;
  std::atomic<bool> interrupt {false};
  // Destruction order matters: the join's cancellation reference must
  // remain valid until after the join itself has been destroyed.
  std::unique_ptr<MonoAudioJoin> monoJoin;

  std::unique_ptr<GuardedFile> guard;   // the file, when it is on a network drive; closed after fmtCtx
  AVFormatContext* fmtCtx = nullptr;
  AVCodecContext* codecCtx = nullptr;
  AVPacket* packet = nullptr;
  AVFrame* frame = nullptr;
  AVFrame* filtFrame = nullptr;

  SwrContext* swrCtx = nullptr;          // speed == 1 path
  AVFilterGraph* filterGraph = nullptr;  // speed != 1 path (atempo chain)
  AVFilterContext* filterSrc = nullptr;
  AVFilterContext* filterSink = nullptr;
  bool useFilter = false;
  // A VERY SLOW speed feeds the filter a slice of a decoded frame at a time.
  // One 21 ms packet at 0.0001x is over three minutes of output, and atempo
  // makes all of it at once: 1.6 s of CPU on a fast machine (measured
  // 12-09), long enough on a slow one that the speed played silence for
  // seconds, and some 60 MB staged per packet. A slice gives about 4096
  // output samples, made as read() asks for them.
  AVFrame* pendingIn = nullptr;     // the decoded frame being sliced
  AVFrame* sliceFrame = nullptr;
  int pendingOffset = 0;            // samples of pendingIn already fed
  int inputSkipSamples = 0;         // pre-in-point samples to cut from the next frame
  bool pendingActive = false;

  int outputChannels = 2;
  int streamIndex = -1;
  AVRational timeBase {1, 1};
  bool drainSent = false;
  bool finished = false;
  int consecutiveErrors = 0;

  // Sample-accurate in-point trim, applied in the 48 kHz output domain.
  bool trimPending = false;
  std::int64_t skipOutValues = 0;   // int16 values (stereo frames × 2) to drop

  std::vector<std::int16_t> staged;  // converted output awaiting read()
  std::size_t stagedOffset = 0;

  static int interruptCb(void* opaque) {
    return reinterpret_cast<Impl*>(opaque)->interrupt.load() ? 1 : 0;
  }

  void closeAll() {
    monoJoin.reset();
    if (filterGraph) { avfilter_graph_free(&filterGraph); filterSrc = filterSink = nullptr; }
    if (swrCtx) { swr_free(&swrCtx); }
    if (filtFrame) { av_frame_free(&filtFrame); }
    if (pendingIn) { av_frame_free(&pendingIn); }
    if (sliceFrame) { av_frame_free(&sliceFrame); }
    pendingActive = false;
    if (frame) { av_frame_free(&frame); }
    if (packet) { av_packet_free(&packet); }
    if (codecCtx) { avcodec_free_context(&codecCtx); }
    if (fmtCtx) { avformat_close_input(&fmtCtx); }
    guard.reset();
    streamIndex = -1;
    drainSent = false;
    finished = false;
    useFilter = false;
    trimPending = false;
    skipOutValues = 0;
    staged.clear();
    stagedOffset = 0;
    consecutiveErrors = 0;
  }

  // Back to the in-point on the same open pipeline, for a loop. The resampler
  // or tempo chain starts clean: the previous pass's tail was flushed into
  // `staged` at its end, and anything still staged past a cut is discarded.
  bool rewind() { return seekTo(originalStartSeconds); }

  bool seekTo(double seconds) {
    if (!std::isfinite(seconds) || seconds < 0 || interrupt.load()) return false;
    if (monoJoin) {
      auto next = params;
      next.startSeconds = seconds;
      if (!monoJoin->open(next)) return false;
      params.startSeconds = seconds;
      return true;
    }
    if (!fmtCtx || !codecCtx || streamIndex < 0) {
      return false;
    }
    if (!seekStreamTo(fmtCtx, streamIndex, timeBase, seconds)) {
      return false;
    }
    params.startSeconds = seconds;
    avcodec_flush_buffers(codecCtx);
    if (filterGraph) { avfilter_graph_free(&filterGraph); filterSrc = filterSink = nullptr; }
    if (swrCtx) { swr_free(&swrCtx); }
    if (pendingIn) av_frame_unref(pendingIn);
    pendingActive = false;
    pendingOffset = 0;
    inputSkipSamples = 0;
    drainSent = false;
    finished = false;
    consecutiveErrors = 0;
    trimPending = params.startSeconds > 0.001;
    skipOutValues = 0;
    staged.clear();
    stagedOffset = 0;
    return true;
  }

  bool open() {
    if (interrupt.load()) return false;
    closeAll();
    if (interrupt.load()) return false;
    if (params.allMonoTracks) {
      monoJoin = std::make_unique<MonoAudioJoin>(interrupt);
      if (!monoJoin->open(params)) return false;
      outputChannels = static_cast<int>(monoJoin->tracks.size());
      return true;
    }
    fmtCtx = avformat_alloc_context();
    if (!fmtCtx) {
      return false;
    }
    fmtCtx->interrupt_callback.callback = &Impl::interruptCb;
    fmtCtx->interrupt_callback.opaque = this;
    if (openMedia(&fmtCtx, params.path, interrupt, guard) < 0) {
      fmtCtx = nullptr;
      return false;
    }
    if (avformat_find_stream_info(fmtCtx, nullptr) < 0) {
      return false;
    }
    const AVCodec* codec = nullptr;
    // THE TRACK ASKED FOR, counted among the sound tracks only (0 = first).
    // Zero is a real selection, just as in the pipe's -map 0:a:0: leaving
    // wanted at -1 made libav choose its preferred default track instead.
    // Not found -- a file with fewer tracks than the cue remembers -- falls
    // back to the best one, so a wrong number never means silence.
    int wanted = -1;
    int seen = 0;
    for (unsigned i = 0; i < fmtCtx->nb_streams; ++i) {
      if (fmtCtx->streams[i]->codecpar->codec_type != AVMEDIA_TYPE_AUDIO) continue;
      if (seen++ == params.audioTrack) {
        wanted = static_cast<int>(i);
        break;
      }
    }
    if (params.preserveChannels && wanted < 0) return false;
    streamIndex = av_find_best_stream(fmtCtx, AVMEDIA_TYPE_AUDIO, wanted, -1, &codec, 0);
    if (streamIndex < 0 || !codec) {
      return false;
    }
    outputChannels = params.preserveChannels
      ? fmtCtx->streams[streamIndex]->codecpar->ch_layout.nb_channels : 2;
    if (outputChannels < 1 || outputChannels > kMaxCueAudioSources) return false;
    timeBase = fmtCtx->streams[streamIndex]->time_base;
    codecCtx = avcodec_alloc_context3(codec);
    if (!codecCtx ||
        avcodec_parameters_to_context(codecCtx, fmtCtx->streams[streamIndex]->codecpar) < 0) {
      return false;
    }
    if (avcodec_open2(codecCtx, codec, nullptr) < 0) {
      return false;
    }
    packet = av_packet_alloc();
    frame = av_frame_alloc();
    filtFrame = av_frame_alloc();
    if (!packet || !frame || !filtFrame) {
      return false;
    }
    if (params.startSeconds > 0.001) {
      int64_t ts = seekTimestamp(fmtCtx, timeBase, params.startSeconds);
      if (av_seek_frame(fmtCtx, streamIndex, ts, AVSEEK_FLAG_BACKWARD) >= 0) {
        trimPending = true;
      }
    }
    useFilter = std::abs(params.speed - 1.0) > 1e-9;
    // swr / filter graph are initialized lazily from the first decoded frame,
    // whose sample format/rate/layout are authoritative.
    return true;
  }

  bool initFilterGraph(const AVFrame* first) {
    filterGraph = avfilter_graph_alloc();
    if (!filterGraph) {
      return false;
    }
    char layout[128] = {0};
    av_channel_layout_describe(&first->ch_layout, layout, sizeof(layout));
    char srcArgs[256];
    std::snprintf(srcArgs, sizeof(srcArgs),
                  "time_base=%d/%d:sample_rate=%d:sample_fmt=%s:channel_layout=%s",
                  timeBase.num, timeBase.den, first->sample_rate,
                  av_get_sample_fmt_name(static_cast<AVSampleFormat>(first->format)),
                  layout);
    if (avfilter_graph_create_filter(&filterSrc, avfilter_get_by_name("abuffer"),
                                     "in", srcArgs, nullptr, filterGraph) < 0 ||
        avfilter_graph_create_filter(&filterSink, avfilter_get_by_name("abuffersink"),
                                     "out", nullptr, nullptr, filterGraph) < 0) {
      return false;
    }
    char outputLayout[128] = "stereo";
    if (params.preserveChannels)
      av_channel_layout_describe(&first->ch_layout, outputLayout, sizeof(outputLayout));
    // aformat pins the sink output to the exact stream format the engine
    // expects, so no sink option plumbing is needed.
    std::string chain = deckboy::core::playerAudioSpeedFilter(params.speed, params.tape, params.sampleRate) +
      ",aformat=sample_fmts=s16:sample_rates=" +
      std::to_string(params.sampleRate) + ":channel_layouts=" + outputLayout;
    AVFilterInOut* outputs = avfilter_inout_alloc();
    AVFilterInOut* inputs = avfilter_inout_alloc();
    if (!outputs || !inputs) {
      avfilter_inout_free(&outputs);
      avfilter_inout_free(&inputs);
      return false;
    }
    outputs->name = av_strdup("in");
    outputs->filter_ctx = filterSrc;
    outputs->pad_idx = 0;
    outputs->next = nullptr;
    inputs->name = av_strdup("out");
    inputs->filter_ctx = filterSink;
    inputs->pad_idx = 0;
    inputs->next = nullptr;
    int err = avfilter_graph_parse_ptr(filterGraph, chain.c_str(), &inputs, &outputs, nullptr);
    avfilter_inout_free(&outputs);
    avfilter_inout_free(&inputs);
    if (err < 0) {
      return false;
    }
    return avfilter_graph_config(filterGraph, nullptr) >= 0;
  }

  bool initSwr(const AVFrame* first) {
    AVChannelLayout outLayout = AV_CHANNEL_LAYOUT_STEREO;
    const AVChannelLayout* requested = params.preserveChannels ? &first->ch_layout : &outLayout;
    if (swr_alloc_set_opts2(&swrCtx, requested, AV_SAMPLE_FMT_S16,
                            params.sampleRate,
                            &first->ch_layout,
                            static_cast<AVSampleFormat>(first->format),
                            first->sample_rate, 0, nullptr) < 0) {
      return false;
    }
    return swr_init(swrCtx) >= 0;
  }

  void stageSamples(const std::int16_t* data, std::size_t count) {
    if (skipOutValues > 0) {
      std::size_t skip = std::min<std::size_t>(count, static_cast<std::size_t>(skipOutValues));
      skipOutValues -= static_cast<std::int64_t>(skip);
      data += skip;
      count -= skip;
    }
    if (count > 0) {
      staged.insert(staged.end(), data, data + count);
    }
  }

  bool convertAndStage(AVFrame* input) {  // input == nullptr flushes swr/filter
    if (input && trimPending) {
      // First frame after the seek: figure out how much pre-in-point audio
      // the keyframe seek gave us and drop it in the output domain, so the
      // stream starts exactly at startSeconds — like the CLI's -ss.
      if (input->best_effort_timestamp != AV_NOPTS_VALUE) {
        const double pts = streamTimeSeconds(input->best_effort_timestamp, timeBase) - mediaTimeOrigin(fmtCtx);
        double frameEnd = pts + static_cast<double>(input->nb_samples) /
                                std::max(1, input->sample_rate);
        if (frameEnd <= params.startSeconds + 1e-9) {
          return true;  // wholly before the in-point — drop
        }
        double lead = std::max(0.0, params.startSeconds - pts);
        if (useFilter) {
          // Cut BEFORE the speed change, in the decoded frame: exact at any
          // speed. It was cut after, as lead / max(0.01, speed) -- at
          // 0.0001x a hundredth of the pre-roll, so a seek played the wrong
          // sound first, and the filter was fed it too.
          inputSkipSamples = static_cast<int>(std::llround(lead * static_cast<double>(input->sample_rate)));
        } else {
          skipOutValues = static_cast<std::int64_t>(
            std::llround(lead * static_cast<double>(params.sampleRate))) * outputChannels;
        }
      }
      trimPending = false;
    }

    if (useFilter) {
      if (input && !filterGraph && !initFilterGraph(input)) {
        return false;
      }
      if (!filterGraph) {
        return true;  // flush before any frame — nothing to do
      }
      if (input && (inputSkipSamples > 0 || sliceSamples() < input->nb_samples)) {
        if (!pendingIn) pendingIn = av_frame_alloc();
        if (!pendingIn) return false;
        av_frame_unref(pendingIn);
        if (av_frame_ref(pendingIn, input) < 0) return false;
        pendingOffset = std::min(inputSkipSamples, input->nb_samples);
        inputSkipSamples = 0;
        pendingActive = true;
        return feedPendingSlice();
      }
      if (av_buffersrc_add_frame(filterSrc, input) < 0) {
        return false;
      }
      return drainFilter();
    }
    return convertWithSwr(input);
  }

  // How many input samples to feed at once: the whole frame at ordinary
  // speeds, ~4096 output samples' worth below a quarter speed.
  int sliceSamples() const {
    if (!useFilter || params.speed >= 0.25) return 1 << 30;
    return std::max(1, static_cast<int>(4096.0 * params.speed));
  }

  bool feedPendingSlice() {
    const int left = pendingIn->nb_samples - pendingOffset;
    const int n = std::min(left, sliceSamples());   // all of it at ordinary speeds
    if (n <= 0) { pendingActive = false; av_frame_unref(pendingIn); return true; }
    if (!sliceFrame) sliceFrame = av_frame_alloc();
    if (!sliceFrame) return false;
    av_frame_unref(sliceFrame);
    sliceFrame->format = pendingIn->format;
    sliceFrame->sample_rate = pendingIn->sample_rate;
    if (av_channel_layout_copy(&sliceFrame->ch_layout, &pendingIn->ch_layout) < 0) return false;
    sliceFrame->nb_samples = n;
    if (av_frame_get_buffer(sliceFrame, 0) < 0) return false;
    av_samples_copy(sliceFrame->extended_data, pendingIn->extended_data, 0, pendingOffset, n,
                    pendingIn->ch_layout.nb_channels, static_cast<AVSampleFormat>(pendingIn->format));
    sliceFrame->pts = pendingIn->pts == AV_NOPTS_VALUE ? AV_NOPTS_VALUE
      : pendingIn->pts + av_rescale_q(pendingOffset, AVRational {1, pendingIn->sample_rate}, timeBase);
    pendingOffset += n;
    if (pendingOffset >= pendingIn->nb_samples) { pendingActive = false; av_frame_unref(pendingIn); }
    if (av_buffersrc_add_frame(filterSrc, sliceFrame) < 0) return false;
    return drainFilter();
  }

  bool drainFilter() {
      while (true) {
        int err = av_buffersink_get_frame(filterSink, filtFrame);
        if (err == AVERROR(EAGAIN) || err == AVERROR_EOF) {
          break;
        }
        if (err < 0) {
          return false;
        }
        stageSamples(reinterpret_cast<const std::int16_t*>(filtFrame->data[0]),
                     static_cast<std::size_t>(filtFrame->nb_samples) * outputChannels);
        av_frame_unref(filtFrame);
      }
      return true;
  }

  bool convertWithSwr(AVFrame* input) {
    if (input && !swrCtx && !initSwr(input)) {
      return false;
    }
    if (!swrCtx) {
      return true;
    }
    int inCount = input ? input->nb_samples : 0;
    const int fallbackRate = params.sampleRate;
    int64_t delay = swr_get_delay(swrCtx, input ? input->sample_rate : fallbackRate);
    int maxOut = static_cast<int>(av_rescale_rnd(delay + inCount, params.sampleRate,
                                                 input ? input->sample_rate : fallbackRate,
                                                 AV_ROUND_UP)) + 64;
    std::vector<std::int16_t> buf(static_cast<std::size_t>(maxOut) * outputChannels);
    std::uint8_t* outPlanes[1] = {reinterpret_cast<std::uint8_t*>(buf.data())};
    int converted = swr_convert(swrCtx, outPlanes, maxOut,
                                input ? const_cast<const std::uint8_t**>(input->extended_data)
                                      : nullptr,
                                inCount);
    if (converted < 0) {
      return false;
    }
    stageSamples(buf.data(), static_cast<std::size_t>(converted) * outputChannels);
    return true;
  }

  // Pump one packet through decode+convert. Returns false when the stream is
  // exhausted (everything flushed into `staged`).
  bool pump() {
    if (finished) {
      return false;
    }
    if (pendingActive) {   // the rest of a frame fed in slices, before the next is decoded
      if (!feedPendingSlice() && ++consecutiveErrors > kMaxConsecutiveErrors) {
        finished = true;
        return false;
      }
      return true;
    }
    while (true) {
      int recv = avcodec_receive_frame(codecCtx, frame);
      if (recv == 0) {
        consecutiveErrors = 0;
        bool ok = convertAndStage(frame);
        av_frame_unref(frame);
        if (!ok && ++consecutiveErrors > kMaxConsecutiveErrors) {
          finished = true;
          return false;
        }
        return true;
      }
      if (recv == AVERROR_EOF) {
        convertAndStage(nullptr);  // flush resampler/filter tail
        finished = true;
        return false;
      }
      if (recv != AVERROR(EAGAIN)) {
        if (++consecutiveErrors > kMaxConsecutiveErrors) {
          finished = true;
          return false;
        }
        return true;
      }
      if (drainSent) {
        return true;
      }
      while (true) {
        if (interrupt.load()) {
          finished = true;
          return false;
        }
        int readErr = av_read_frame(fmtCtx, packet);
        if (readErr == AVERROR_EOF) {
          avcodec_send_packet(codecCtx, nullptr);
          drainSent = true;
          break;
        }
        if (readErr < 0) {
          if (++consecutiveErrors > kMaxConsecutiveErrors) {
            finished = true;
            return false;
          }
          return true;
        }
        if (packet->stream_index != streamIndex) {
          av_packet_unref(packet);
          continue;
        }
        int sendErr = avcodec_send_packet(codecCtx, packet);
        av_packet_unref(packet);
        if (sendErr < 0 && sendErr != AVERROR(EAGAIN) &&
            ++consecutiveErrors > kMaxConsecutiveErrors) {
          finished = true;
          return false;
        }
        break;
      }
    }
  }
};

AudioPipeline::AudioPipeline() : impl_(std::make_unique<Impl>()) {}
AudioPipeline::~AudioPipeline() { close(); }

bool AudioPipeline::open(const AudioOpenParams& params) {
  impl_->originalStartSeconds = params.rewindSeconds >= 0.0 ? params.rewindSeconds : params.startSeconds;
  impl_->params = params;
  // A coarse-timestamp container (e.g. Matroska's millisecond PTS) cannot
  // identify an arbitrary seek packet to the sample. For an explicitly
  // supplied cue in-point and a nearby seek, decode from that stable restart
  // origin and discard the exact output sample count instead. Bound the
  // extra decode to one second, unit speed and a normal output rate; distant
  // seeks and other playback modes retain the existing fast seek path.
  const double delta = params.startSeconds - impl_->originalStartSeconds;
  const bool boundedPreroll = params.rewindSeconds >= 0.0 && std::isfinite(delta) &&
      delta > 0.0 && delta <= 1.0 && std::abs(params.speed - 1.0) <= 1e-9 && !params.tape &&
      !params.allMonoTracks && params.sampleRate > 0 && params.sampleRate <= 192000;
  if (boundedPreroll) impl_->params.startSeconds = impl_->originalStartSeconds;
  if (!impl_->open()) return false;
  if (boundedPreroll) {
    // read() leaves any extra decoded samples staged in their original order.
    // Fixed-size scratch: no allocation proportional to the seek position.
    std::array<std::int16_t,4096> discard {};
    const int channels = impl_->outputChannels;
    if (channels <= 0 || channels > static_cast<int>(discard.size())) return false;
    const int capacity = static_cast<int>(discard.size()) / channels * channels;
    std::int64_t remaining = std::llround(delta * params.sampleRate) * channels;
    while (remaining > 0 && !impl_->interrupt.load()) {
      const int request = static_cast<int>(std::min<std::int64_t>(remaining, capacity));
      const int got = read(discard.data(), request);
      if (got <= 0 || got > request) return false;
      remaining -= got;
    }
    if (remaining != 0 || impl_->interrupt.load()) return false;
    impl_->params.startSeconds = params.startSeconds;
  }
  return true;
}

void VideoPipeline::setHalfRate(bool enabled) { worker_->impl.halfRate.store(enabled, std::memory_order_relaxed); }
bool VideoPipeline::convertsHdr() const { return worker_->impl.convertsHdr.load(std::memory_order_relaxed); }

int AudioPipeline::read(std::int16_t* out, int maxSamples) {
  if (maxSamples <= 0) {
    return 0;
  }
  auto& im = *impl_;
  if (im.monoJoin) return im.monoJoin->read(out, maxSamples);
  while (im.staged.size() - im.stagedOffset == 0) {
    if (im.interrupt.load()) {
      return 0;
    }
    if (!im.pump() && im.staged.size() - im.stagedOffset == 0) {
      return 0;  // EOF, fully drained
    }
  }
  std::size_t available = im.staged.size() - im.stagedOffset;
  std::size_t take = std::min<std::size_t>(available, static_cast<std::size_t>(maxSamples));
  take -= take % static_cast<std::size_t>(im.outputChannels);
  std::memcpy(out, im.staged.data() + im.stagedOffset, take * sizeof(std::int16_t));
  im.stagedOffset += take;
  if (im.stagedOffset >= im.staged.size()) {
    im.staged.clear();
    im.stagedOffset = 0;
  } else if (im.stagedOffset > 1u << 18) {
    im.staged.erase(im.staged.begin(),
                    im.staged.begin() + static_cast<std::ptrdiff_t>(im.stagedOffset));
    im.stagedOffset = 0;
  }
  return static_cast<int>(take);
}

int AudioPipeline::channels() const { return impl_->outputChannels; }

bool AudioPipeline::rewind() { return impl_->rewind(); }
bool AudioPipeline::seekTo(double seconds) { return impl_->seekTo(seconds); }

void AudioPipeline::requestStop() { impl_->interrupt.store(true); }

void AudioPipeline::close() { impl_->closeAll(); }

// ============================================================================
// D3D11 interop helpers
// ============================================================================

void* rendererD3D11Device(SDL_Renderer* renderer) {
#ifdef _WIN32
  if (!renderer) {
    return nullptr;
  }
  return SDL_GetPointerProperty(SDL_GetRendererProperties(renderer),
                                SDL_PROP_RENDERER_D3D11_DEVICE_POINTER, nullptr);
#else
  (void) renderer;
  return nullptr;
#endif
}

SDL_Texture* createWrappedVideoTexture(SDL_Renderer* renderer, int w, int h,
                                       FramePixelFormat format,
                                       void** outTexture2D, SDL_Colorspace colorspace) {
#ifdef _WIN32
  if (outTexture2D) {
    *outTexture2D = nullptr;
  }
  w &= ~1;
  h &= ~1;
  if (!renderer || !outTexture2D || w <= 0 || h <= 0) {
    return nullptr;
  }
  // SDL's D3D11 P010 shader always applies the PQ/HDR10 transfer, even when
  // the texture carries SDR metadata. Ten-bit SDR must use the cached NV12
  // download bridge instead; bit depth is not a transfer characteristic.
  if (format == FramePixelFormat::P010 &&
      SDL_COLORSPACETRANSFER(colorspace) != SDL_TRANSFER_CHARACTERISTICS_PQ) {
    return nullptr;
  }
  // The wrap has to be created in the SAME layout as the decoded surface, or
  // CopySubresourceRegion is copying between mismatched DXGI formats and the
  // picture comes out wrong rather than failing loudly.
  const Uint32 sdlFormat = sdlPixelFormat(format);
  // Let SDL create and own the texture (its normal NV12/P010 path, with the
  // SRVs and shaders it manages), then pull out the backing ID3D11Texture2D so
  // the compositor can GPU-copy decoded slices into it. STATIC access maps to
  // D3D11_USAGE_DEFAULT — a valid CopySubresourceRegion destination.
  SDL_Texture* texture = deckboyCreateTexture(renderer, sdlFormat,
                                              SDL_TEXTUREACCESS_STATIC, w, h, colorspace);
  if (!texture) {
    return nullptr;
  }
  SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND);
  void* texture2D = SDL_GetPointerProperty(SDL_GetTextureProperties(texture),
                                           SDL_PROP_TEXTURE_D3D11_TEXTURE_POINTER, nullptr);
  if (!texture2D) {
    SDL_DestroyTexture(texture);  // software renderer or non-D3D11 backend
    return nullptr;
  }
  // Own reference: callers release it independently of the SDL_Texture.
  reinterpret_cast<ID3D11Texture2D*>(texture2D)->AddRef();
  *outTexture2D = texture2D;
  return texture;
#else
  (void) renderer; (void) w; (void) h; (void) format; (void) outTexture2D; (void) colorspace;
  return nullptr;
#endif
}

} // namespace deckboy::libav
namespace deckboy::cardpicture {
std::atomic<bool>& trustedFlag() {
  static std::atomic<bool> flag {[] {
    const char* v = std::getenv("DECKBOY_CARD_PICTURES");
    return v && *v == '1';
  }()};
  return flag;
}
} // namespace deckboy::cardpicture
namespace deckboy::libav {

std::shared_ptr<void> holdDecodeDevice(void* d3dDevice) {
#ifdef _WIN32
  if (!d3dDevice) return {};
  reinterpret_cast<ID3D11Device*>(d3dDevice)->AddRef();
  return std::shared_ptr<void>(d3dDevice, [](void* held) { reinterpret_cast<ID3D11Device*>(held)->Release(); });
#else
  (void) d3dDevice;
  return {};
#endif
}

void releaseD3D11Texture(void* texture2D) {
#ifdef _WIN32
  if (texture2D) {
    reinterpret_cast<ID3D11Texture2D*>(texture2D)->Release();
  }
#else
  (void) texture2D;
#endif
}

SDL_Texture* wrapPixelBufferTexture(SDL_Renderer* renderer,
                                    const DecodedFrame& frame) {
#if defined(__APPLE__)
  if (!renderer || frame.gpuKind != DecodedFrame::GpuKind::CVPixelBuffer ||
      !frame.gpuTexture) {
    return nullptr;
  }
  // Only the Metal backend understands the property. SDL can be asked for a
  // different renderer on macOS, and on one of those this has to fail cleanly
  // so the caller downloads instead of getting a blank picture.
  const char* backend = SDL_GetRendererName(renderer);
  if (!backend || SDL_strcmp(backend, "metal") != 0) {
    return nullptr;
  }
  SDL_PropertiesID props = SDL_CreateProperties();
  if (!props) {
    return nullptr;
  }
  SDL_SetPointerProperty(props, SDL_PROP_TEXTURE_CREATE_METAL_PIXELBUFFER_POINTER,
                         frame.gpuTexture);
  SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_ACCESS_NUMBER,
                        SDL_TEXTUREACCESS_STATIC);
  SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_COLORSPACE_NUMBER, frameColorspace(frame));
  SDL_Texture* texture = SDL_CreateTextureWithProperties(renderer, props);
  SDL_DestroyProperties(props);
  if (texture) {
    // The same nearest-neighbour rule every other texture in this app is
    // created under -- see deckboyCreateTexture. A wrapped texture bypasses
    // that helper, so it has to be said here.
    SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_NEAREST);
  }
  return texture;
#else
  (void) renderer;
  (void) frame;
  return nullptr;
#endif
}

void* gpuPictureOn(const DecodedFrame& frame, void* d3dDevice) {
#ifdef _WIN32
  if (!d3dDevice || !frame.gpuTexture || frame.gpuKind != DecodedFrame::GpuKind::D3D11Texture) return nullptr;
  if (frame.gpuDevice == d3dDevice) return frame.gpuTexture;
  if (!frame.gpuShared) return nullptr;
  auto* lease = static_cast<SharedPictures::Lease*>(frame.gpuFrameRef.get());
  return lease ? lease->home->on(*lease, reinterpret_cast<ID3D11Device*>(d3dDevice)) : nullptr;
#else
  (void) frame; (void) d3dDevice;
  return nullptr;
#endif
}

bool copyGpuFrameToTexture(const DecodedFrame& frame, void* dstTexture2D, void* d3dDevice) {
#ifdef _WIN32
  auto* picture = reinterpret_cast<ID3D11Texture2D*>(gpuPictureOn(frame, d3dDevice));
  if (!picture || !dstTexture2D) {
    return false;
  }
  auto* device = reinterpret_cast<ID3D11Device*>(d3dDevice);
  ID3D11DeviceContext* context = nullptr;
  device->GetImmediateContext(&context);
  if (!context) {
    return false;
  }
  D3D11_BOX box = {};
  box.right = static_cast<UINT>(frame.width & ~1);
  box.bottom = static_cast<UINT>(frame.height & ~1);
  box.back = 1;
  const SharedPictureRead key(picture);
  if (!key) {
    context->Release();
    return false;
  }
  context->CopySubresourceRegion(
    reinterpret_cast<ID3D11Texture2D*>(dstTexture2D), 0, 0, 0, 0,
    picture,
    static_cast<UINT>(frame.gpuSubresource), &box);
  context->Release();
  return true;
#else
  (void) frame; (void) dstTexture2D; (void) d3dDevice;
  return false;
#endif
}

// Rows of a card's NV12 or P010 picture into a packed 8-bit NV12 frame.
static void packNv12(const DecodedFrame& frame, DecodedFrame& out, bool p010, int w, int h,
                     const std::uint8_t* luma, int lumaStride, const std::uint8_t* chroma, int chromaStride) {
  w &= ~1;
  h &= ~1;
  std::vector<std::uint8_t> pixels = std::move(out.pixels);   // the same memory again, frame after frame
  out = DecodedFrame{};
  out.colorspace = frameColorspace(frame);
  out.presentationSeconds = frame.presentationSeconds;
  out.width = w;
  out.height = h;
  out.index = frame.index;
  out.format = FramePixelFormat::NV12;
  out.pixels = std::move(pixels);
  out.pixels.resize(frameBufferSize(FramePixelFormat::NV12, w, h));
  std::uint8_t* to = out.pixels.data();
  const auto rows = [&](const std::uint8_t* from, int stride, int count) {
    for (int y = 0; y < count; ++y, from += stride, to += w) {
      if (!p010) {
        std::memcpy(to, from, static_cast<std::size_t>(w));
        continue;
      }
      // P010 carries 16-bit samples with the meaningful bits at the TOP, so the
      // high byte of each sample IS the 8-bit value. Taking it costs one pass
      // and no swscale context. These CPU consumers (a secondary output on
      // another device, the preview fallback) are 8-bit paths regardless; the
      // full depth is preserved on the zero-copy path this is the fallback for.
      const auto* samples = reinterpret_cast<const std::uint16_t*>(from);
      for (int x = 0; x < w; ++x) to[x] = static_cast<std::uint8_t>(samples[x] >> 8);
    }
  };
  rows(luma, lumaStride, h);
  rows(chroma, chromaStride, h / 2);
}

// A picture the card made (card_picture.hpp) into 8-bit SDR RGBA: as it is, or
// from HDR10 the way core/hdr_to_sdr.hpp does it.
static void unpackRgb(const DecodedFrame& frame, DecodedFrame& out, const std::uint8_t* from, int stride) {
  std::vector<std::uint8_t> pixels = std::move(out.pixels);
  out = DecodedFrame{};
  out.width = frame.width;
  out.height = frame.height;
  out.index = frame.index;
  out.presentationSeconds = frame.presentationSeconds;
  out.format = FramePixelFormat::RGBA32;
  out.colorspace = SDL_COLORSPACE_SRGB;
  out.pixels = std::move(pixels);
  out.pixels.resize(static_cast<std::size_t>(frame.width) * frame.height * 4);
  if (frame.format == FramePixelFormat::RGBA32) {
    for (int y = 0; y < frame.height; ++y) {
      std::memcpy(out.pixels.data() + static_cast<std::size_t>(y) * frame.width * 4, from + static_cast<std::size_t>(y) * stride,
                  static_cast<std::size_t>(frame.width) * 4);
    }
    return;
  }
  // PQ code to light in units of reference white; the converter's own steps
  // after that. Only a fallback comes here: the desk has its small picture.
  static const std::vector<float> light = [] {
    std::vector<float> t(1024);
    for (int i = 0; i < 1024; ++i) t[static_cast<std::size_t>(i)] =
      static_cast<float>(deckboy::core::hdr::pqToNits(i / 1023.0) / deckboy::core::hdr::kReferenceWhiteNits);
    return t;
  }();
  static const std::vector<std::uint8_t> encode = [] {
    std::vector<std::uint8_t> t(4096);
    for (int i = 0; i < 4096; ++i) {   // by the square root, so the dark end has steps enough
      const double v = i / 4095.0;
      t[static_cast<std::size_t>(i)] = static_cast<std::uint8_t>(std::lround(255.0 * std::pow(v * v, 1.0 / 2.4)));
    }
    return t;
  }();
  const auto code = [](float v) { return encode[static_cast<std::size_t>(std::sqrt(std::clamp(v, 0.0f, 1.0f)) * 4095.0f + 0.5f)]; };
  for (int y = 0; y < frame.height; ++y) {
    const auto* in = reinterpret_cast<const std::uint32_t*>(from + static_cast<std::size_t>(y) * stride);
    std::uint8_t* to = out.pixels.data() + static_cast<std::size_t>(y) * frame.width * 4;
    for (int x = 0; x < frame.width; ++x, to += 4) {
      const float r = light[in[x] & 1023], g = light[(in[x] >> 10) & 1023], b = light[(in[x] >> 20) & 1023];
      float r7 = std::max(0.0f, 1.6605f * r - 0.5876f * g - 0.0728f * b);
      float g7 = std::max(0.0f, -0.1246f * r + 1.1329f * g - 0.0083f * b);
      float b7 = std::max(0.0f, -0.0182f * r - 0.1006f * g + 1.1187f * b);
      const float most = std::max({r7, g7, b7});
      if (most > static_cast<float>(deckboy::core::hdr::kKnee)) {
        const float k = static_cast<float>(deckboy::core::hdr::rolloff(most) / most);
        r7 *= k; g7 *= k; b7 *= k;
      }
      to[0] = code(r7);
      to[1] = code(g7);
      to[2] = code(b7);
      to[3] = 255;
    }
  }
}

bool downloadGpuFrameNV12(const DecodedFrame& frame, DecodedFrame& out) {
  if (!frame.isGpu() || !frame.gpuFrameRef) {
    return false;
  }
#ifdef _WIN32
  if (frame.gpuShared) {
    const auto lease = std::static_pointer_cast<SharedPictures::Lease>(frame.gpuFrameRef);
    return lease->home->read(*lease, [&](const std::uint8_t* luma, const std::uint8_t* chroma, int stride) {
      if (frame.format == FramePixelFormat::RGB10 || frame.format == FramePixelFormat::RGBA32) {
        unpackRgb(frame, out, luma, stride);
        return;
      }
      packNv12(frame, out, frame.format == FramePixelFormat::P010, frame.width, frame.height, luma, stride, chroma, stride);
    });
  }
#endif
  auto* src = reinterpret_cast<AVFrame*>(frame.gpuFrameRef.get());
  AVFrame* cpu = av_frame_alloc();
  if (!cpu) {
    return false;
  }
  const bool transferred = av_hwframe_transfer_data(cpu, src, 0) >= 0;
  const bool isP010 = transferred && cpu->format == AV_PIX_FMT_P010;
  const bool ok = transferred && (cpu->format == AV_PIX_FMT_NV12 || isP010);
  if (ok) {
    packNv12(frame, out, isP010, cpu->width, cpu->height, cpu->data[0], cpu->linesize[0], cpu->data[1], cpu->linesize[1]);
  }
  av_frame_free(&cpu);
  return ok;
}

bool decodeImageRgba(const std::string& path, int& width, int& height,
                     std::vector<std::uint8_t>& rgba, int maxBytes, int fitW, int fitH) {
  AVFormatContext* fmt = nullptr;
  if (avformat_open_input(&fmt, path.c_str(), nullptr, nullptr) < 0) {
    return false;
  }
  bool ok = false;
  AVCodecContext* ctx = nullptr;
  AVPacket* packet = av_packet_alloc();
  AVFrame* frame = av_frame_alloc();
  SwsContext* sws = nullptr;
  do {
    if (avformat_find_stream_info(fmt, nullptr) < 0 || !packet || !frame) break;
    const AVCodec* codec = nullptr;
    const int stream = av_find_best_stream(fmt, AVMEDIA_TYPE_VIDEO, -1, -1, &codec, 0);
    if (stream < 0 || !codec) break;
    ctx = avcodec_alloc_context3(codec);
    if (!ctx || avcodec_parameters_to_context(ctx, fmt->streams[stream]->codecpar) < 0 ||
        avcodec_open2(ctx, codec, nullptr) < 0) {
      break;
    }
    // Pull packets until one frame comes out (a still is one packet, but a
    // decoder may want the drain call before it hands the frame over).
    bool got = false;
    while (!got && av_read_frame(fmt, packet) >= 0) {
      if (packet->stream_index == stream && avcodec_send_packet(ctx, packet) >= 0) {
        got = avcodec_receive_frame(ctx, frame) == 0;
      }
      av_packet_unref(packet);
    }
    if (!got) {
      avcodec_send_packet(ctx, nullptr);
      got = avcodec_receive_frame(ctx, frame) == 0;
    }
    if (!got || frame->width <= 0 || frame->height <= 0) break;
    // The orientation note first (EXIF, handed over as a display matrix): it
    // decides which way the fit box lies, and the turn after the conversion.
    int quarter = 0;   // clockwise quarter turns to stand it upright
    {
      const AVFrameSideData* sd = av_frame_get_side_data(frame, AV_FRAME_DATA_DISPLAYMATRIX);
      const AVPacketSideData* psd = sd ? nullptr : av_packet_side_data_get(
        fmt->streams[stream]->codecpar->coded_side_data, fmt->streams[stream]->codecpar->nb_coded_side_data,
        AV_PKT_DATA_DISPLAYMATRIX);
      const int32_t* matrix = sd && sd->size >= 9 * sizeof(int32_t) ? reinterpret_cast<const int32_t*>(sd->data)
                            : psd && psd->size >= 9 * sizeof(int32_t) ? reinterpret_cast<const int32_t*>(psd->data) : nullptr;
      if (matrix) {
        const double rot = av_display_rotation_get(matrix);
        if (std::isfinite(rot)) {
          double cw = std::fmod(-rot, 360.0);
          if (cw < 0) cw += 360.0;
          quarter = static_cast<int>(std::lround(cw / 90.0)) % 4;
        }
      }
    }
    int outW = frame->width, outH = frame->height;
    if (fitW > 0 && fitH > 0) {
      const int boxW = (quarter % 2) ? fitH : fitW, boxH = (quarter % 2) ? fitW : fitH;   // in the stored picture's own way up
      const double s = std::min(1.0, std::min(static_cast<double>(boxW) / frame->width, static_cast<double>(boxH) / frame->height));
      outW = std::max(1, static_cast<int>(std::lround(frame->width * s)));
      outH = std::max(1, static_cast<int>(std::lround(frame->height * s)));
    }
    const long long bytes = static_cast<long long>(outW) * outH * 4;
    if (bytes > maxBytes) break;
    // area averaging when it shrinks (a photo), the exact pixels when it does not
    sws = sws_getContext(frame->width, frame->height, static_cast<AVPixelFormat>(frame->format),
                         outW, outH, AV_PIX_FMT_RGBA, outW < frame->width ? SWS_AREA : SWS_POINT,
                         nullptr, nullptr, nullptr);
    if (!sws) break;
    // ROOM PAST THE END FOR THE SCALER. sws_scale writes in whole SIMD
    // blocks, and on a width that is not a multiple of 16 it wrote 32 bytes
    // beyond the last row (a 200x120 JPEG, measured 2026-11-25): a heap
    // overrun that crashed the desk and Pocket the first time a Surf decoded
    // a logo of that width. Padded here, trimmed after.
    rgba.assign(static_cast<std::size_t>(bytes) + kScalerSlack, 0);
    std::uint8_t* dst[4] = {rgba.data(), nullptr, nullptr, nullptr};
    const int dstStride[4] = {outW * 4, 0, 0, 0};
    const int rows = sws_scale(sws, frame->data, frame->linesize, 0, frame->height, dst, dstStride);
    rgba.resize(static_cast<std::size_t>(bytes));
    if (rows != outH) break;
    width = outW;
    height = outH;
    // A phone's portrait photo is stored sideways with an orientation note:
    // turn it upright, as every gallery does (and the ffmpeg program does).
    {
      {
        {
          const int q = quarter;
          if (q != 0) {
            std::vector<std::uint8_t> turned(rgba.size());
            const int w = width, h = height;
            const auto* in = reinterpret_cast<const std::uint32_t*>(rgba.data());
            auto* out = reinterpret_cast<std::uint32_t*>(turned.data());
            const int ow = (q % 2) ? h : w;
            for (int y = 0; y < h; ++y) {
              for (int x = 0; x < w; ++x) {
                int ox = x, oy = y;
                if (q == 1) { ox = h - 1 - y; oy = x; }
                else if (q == 2) { ox = w - 1 - x; oy = h - 1 - y; }
                else { ox = y; oy = w - 1 - x; }
                out[static_cast<std::size_t>(oy) * ow + ox] = in[static_cast<std::size_t>(y) * w + x];
              }
            }
            rgba.swap(turned);
            if (q % 2) std::swap(width, height);
          }
        }
      }
    }
    ok = true;
  } while (false);
  if (sws) sws_freeContext(sws);
  av_frame_free(&frame);
  av_packet_free(&packet);
  avcodec_free_context(&ctx);
  avformat_close_input(&fmt);
  return ok;
}

// ---------------------------------------------------------------------------
// decodeAudioS16Stereo - a whole (short) sound file, held in memory, to
// interleaved 16-bit stereo at the given rate. Read from memory so a phone can
// hand over an asset from inside its APK (SDL_LoadFile), where no path exists.
// ---------------------------------------------------------------------------
namespace {
struct MemoryReader {
  const std::uint8_t* data = nullptr;
  std::size_t size = 0, at = 0;
};
int memoryRead(void* opaque, std::uint8_t* buf, int want) {
  auto* r = static_cast<MemoryReader*>(opaque);
  const std::size_t left = r->size - r->at;
  if (left == 0) return AVERROR_EOF;
  const std::size_t n = std::min<std::size_t>(left, static_cast<std::size_t>(std::max(0, want)));
  std::memcpy(buf, r->data + r->at, n);
  r->at += n;
  return static_cast<int>(n);
}
std::int64_t memorySeek(void* opaque, std::int64_t offset, int whence) {
  auto* r = static_cast<MemoryReader*>(opaque);
  if (whence == AVSEEK_SIZE) return static_cast<std::int64_t>(r->size);
  std::int64_t to = offset;
  if ((whence & 3) == SEEK_CUR) to += static_cast<std::int64_t>(r->at);
  else if ((whence & 3) == SEEK_END) to += static_cast<std::int64_t>(r->size);
  if (to < 0 || to > static_cast<std::int64_t>(r->size)) return -1;
  r->at = static_cast<std::size_t>(to);
  return to;
}
}  // namespace

bool decodeAudioS16Stereo(const std::uint8_t* data, std::size_t size, int rate,
                          std::vector<std::int16_t>& out, std::size_t maxFrames) {
  out.clear();
  if (!data || size == 0 || rate <= 0) return false;
  MemoryReader reader {data, size, 0};
  constexpr int kIoBuffer = 32 * 1024;
  auto* ioBuffer = static_cast<std::uint8_t*>(av_malloc(kIoBuffer));
  if (!ioBuffer) return false;
  AVIOContext* io = avio_alloc_context(ioBuffer, kIoBuffer, 0, &reader, &memoryRead, nullptr, &memorySeek);
  if (!io) { av_free(ioBuffer); return false; }
  AVFormatContext* fmt = avformat_alloc_context();
  bool ok = false;
  AVCodecContext* ctx = nullptr;
  AVPacket* packet = av_packet_alloc();
  AVFrame* frame = av_frame_alloc();
  SwrContext* swr = nullptr;
  if (fmt) {
    fmt->pb = io;
    if (avformat_open_input(&fmt, nullptr, nullptr, nullptr) < 0) fmt = nullptr;   // freed by the failed open
  }
  do {
    if (!fmt || !packet || !frame || avformat_find_stream_info(fmt, nullptr) < 0) break;
    const AVCodec* codec = nullptr;
    const int stream = av_find_best_stream(fmt, AVMEDIA_TYPE_AUDIO, -1, -1, &codec, 0);
    if (stream < 0 || !codec) break;
    ctx = avcodec_alloc_context3(codec);
    if (!ctx || avcodec_parameters_to_context(ctx, fmt->streams[stream]->codecpar) < 0 ||
        avcodec_open2(ctx, codec, nullptr) < 0) {
      break;
    }
    AVChannelLayout stereo = AV_CHANNEL_LAYOUT_STEREO;
    if (swr_alloc_set_opts2(&swr, &stereo, AV_SAMPLE_FMT_S16, rate, &ctx->ch_layout, ctx->sample_fmt,
                            ctx->sample_rate, 0, nullptr) < 0 || swr_init(swr) < 0) {
      break;
    }
    bool failed = false;
    auto take = [&](const AVFrame* f) {
      const int room = swr_get_out_samples(swr, f ? f->nb_samples : 0);
      if (room <= 0) return;
      const std::size_t before = out.size();
      out.resize(before + static_cast<std::size_t>(room) * 2);
      std::uint8_t* dst[1] = {reinterpret_cast<std::uint8_t*>(out.data() + before)};
      const int got = swr_convert(swr, dst, room, f ? const_cast<const std::uint8_t**>(f->extended_data) : nullptr,
                                  f ? f->nb_samples : 0);
      if (got < 0) { failed = true; out.resize(before); return; }
      out.resize(before + static_cast<std::size_t>(got) * 2);
      if (out.size() / 2 > maxFrames) failed = true;
    };
    auto drain = [&] {
      while (!failed && avcodec_receive_frame(ctx, frame) == 0) { take(frame); av_frame_unref(frame); }
    };
    while (!failed && av_read_frame(fmt, packet) >= 0) {
      if (packet->stream_index == stream && avcodec_send_packet(ctx, packet) >= 0) drain();
      av_packet_unref(packet);
    }
    if (failed) break;
    avcodec_send_packet(ctx, nullptr);
    drain();
    take(nullptr);   // what the resampler still holds
    ok = !failed && !out.empty();
  } while (false);
  if (!ok) out.clear();
  swr_free(&swr);
  av_frame_free(&frame);
  av_packet_free(&packet);
  avcodec_free_context(&ctx);
  if (fmt) avformat_close_input(&fmt);
  av_freep(&io->buffer);
  avio_context_free(&io);
  return ok;
}

// ---------------------------------------------------------------------------
// probeHapFile - demux HAP packets and decode them to blocks.
//
// Deliberately never calls avcodec_send_packet: letting ffmpeg decode HAP
// would unpack DXT to RGB on the CPU, which is the exact cost this path exists
// to avoid. The codec id is used only to CONFIRM the stream is HAP.
// ---------------------------------------------------------------------------
int fileHdrTransfer(const std::string& path, bool* tenBit420) {
  if (tenBit420) *tenBit420 = false;
  AVFormatContext* ctx = nullptr;
  if (avformat_open_input(&ctx, path.c_str(), nullptr, nullptr) < 0) return 0;
  int transfer = 0;
  if (avformat_find_stream_info(ctx, nullptr) >= 0) {
    const int index = findPicture(ctx, nullptr);
    if (index >= 0) {
      const AVColorTransferCharacteristic trc = ctx->streams[index]->codecpar->color_trc;
      transfer = trc == AVCOL_TRC_SMPTE2084 ? 1 : trc == AVCOL_TRC_ARIB_STD_B67 ? 2 : 0;
      if (tenBit420) *tenBit420 = ctx->streams[index]->codecpar->format == AV_PIX_FMT_YUV420P10LE;
    }
  }
  avformat_close_input(&ctx);
  return transfer;
}

bool probeHapFile(const std::string& path, HapProbeResult& out, std::string& error) {
  AVFormatContext* fmt = nullptr;
  if (avformat_open_input(&fmt, path.c_str(), nullptr, nullptr) < 0) {
    error = "could not open " + path;
    return false;
  }
  if (avformat_find_stream_info(fmt, nullptr) < 0) {
    avformat_close_input(&fmt);
    error = "no stream info";
    return false;
  }
  int stream = -1;
  for (unsigned i = 0; i < fmt->nb_streams; ++i) {
    if (fmt->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_VIDEO) {
      stream = static_cast<int>(i);
      break;
    }
  }
  if (stream < 0) {
    avformat_close_input(&fmt);
    error = "no video stream";
    return false;
  }
  AVCodecParameters* par = fmt->streams[stream]->codecpar;
  out.isHap = par->codec_id == AV_CODEC_ID_HAP;
  out.width = par->width;
  out.height = par->height;
  const AVRational rate = fmt->streams[stream]->avg_frame_rate;
  out.fps = rate.den > 0 ? static_cast<double>(rate.num) / rate.den : 0.0;
  if (!out.isHap) {
    avformat_close_input(&fmt);
    error = "not a HAP stream";
    return false;
  }

  AVPacket* packet = av_packet_alloc();
  deckboy::hap::Frame frame;
  std::string decodeError;
  bool ok = true;
  while (av_read_frame(fmt, packet) >= 0) {
    if (packet->stream_index == stream) {
      if (!deckboy::hap::decodeFrame(packet->data,
                                     static_cast<std::size_t>(packet->size),
                                     frame, decodeError)) {
        error = decodeError;
        ok = false;
        av_packet_unref(packet);
        break;
      }
      if (out.frames == 0) {
        std::string expandError;
        deckboy::hap::decompressToRgba(frame, out.width, out.height,
                                       out.rgbaFirstFrame, expandError);
      }
      ++out.frames;
      out.textureFormat = deckboy::hap::textureFormatName(frame.format);
      out.blockBytes = frame.data.size();
    }
    av_packet_unref(packet);
  }
  av_packet_free(&packet);
  avformat_close_input(&fmt);
  if (ok && out.frames == 0) {
    error = "no HAP frames found";
    return false;
  }
  return ok;
}

// ---------------------------------------------------------------------------
// PipeDemuxer -- see the header. Reads the child's stdout through a custom
// AVIOContext; NUT carries the rawvideo and pcm packets exactly as ffmpeg
// wrote them, so there is nothing to decode here, only to sort.
// ---------------------------------------------------------------------------
struct PipeDemuxer::Impl {
  int fd = -1;
  AVFormatContext* fmt = nullptr;
  AVIOContext* avio = nullptr;
  int videoIndex = -1;
  int audioIndex = -1;
  AVPacket* packet = nullptr;

  static int readPacket(void* opaque, std::uint8_t* buf, int size) {
    auto* self = static_cast<Impl*>(opaque);
    const int n = readSome(self->fd, buf, static_cast<std::size_t>(size));
    return n > 0 ? n : AVERROR_EOF;
  }

  ~Impl() {
    if (packet) av_packet_free(&packet);
    if (fmt) avformat_close_input(&fmt);   // does not free a custom pb
    if (avio) {
      av_freep(&avio->buffer);
      avio_context_free(&avio);
    }
  }
};

PipeDemuxer::PipeDemuxer() : impl_(std::make_unique<Impl>()) {}
PipeDemuxer::~PipeDemuxer() = default;

bool PipeDemuxer::open(int fd) {
  constexpr int kBuffer = 1 << 16;
  impl_->fd = fd;
  auto* buffer = static_cast<std::uint8_t*>(av_malloc(kBuffer));
  if (!buffer) return false;
  impl_->avio = avio_alloc_context(buffer, kBuffer, 0, impl_.get(), &Impl::readPacket,
                                   nullptr, nullptr);
  if (!impl_->avio) {
    av_free(buffer);
    return false;
  }
  impl_->fmt = avformat_alloc_context();
  if (!impl_->fmt) return false;
  impl_->fmt->pb = impl_->avio;
  impl_->fmt->flags |= AVFMT_FLAG_CUSTOM_IO;
  const AVInputFormat* nut = av_find_input_format("nut");
  if (avformat_open_input(&impl_->fmt, nullptr, nut, nullptr) < 0) {
    impl_->fmt = nullptr;   // freed by the failed open
    return false;
  }
  for (unsigned i = 0; i < impl_->fmt->nb_streams; ++i) {
    const AVCodecParameters* par = impl_->fmt->streams[i]->codecpar;
    if (par->codec_type == AVMEDIA_TYPE_VIDEO && impl_->videoIndex < 0) {
      impl_->videoIndex = static_cast<int>(i);
    } else if (par->codec_type == AVMEDIA_TYPE_AUDIO && impl_->audioIndex < 0) {
      impl_->audioIndex = static_cast<int>(i);
    }
  }
  impl_->packet = av_packet_alloc();
  return impl_->videoIndex >= 0 && impl_->packet != nullptr;
}

bool PipeDemuxer::hasAudio() const { return impl_->audioIndex >= 0; }

PipeDemuxer::Kind PipeDemuxer::next(std::vector<std::uint8_t>& data) {
  while (impl_->fmt && av_read_frame(impl_->fmt, impl_->packet) >= 0) {
    const int stream = impl_->packet->stream_index;
    const bool video = stream == impl_->videoIndex;
    const bool audio = stream == impl_->audioIndex;
    if (video || audio) {
      data.assign(impl_->packet->data, impl_->packet->data + impl_->packet->size);
    }
    av_packet_unref(impl_->packet);
    if (video) return Kind::Video;
    if (audio) return Kind::Audio;
  }
  return Kind::End;
}

} // namespace deckboy::libav

#endif // DECKBOY_INPROC_DECODE
