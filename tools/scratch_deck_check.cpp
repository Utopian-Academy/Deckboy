// SPDX-License-Identifier: GPL-3.0-or-later
// Checks the scratch copy and the scratch deck on a clip it makes itself:
// ninety numbered frames, stored the ordinary way (one whole picture, then
// changes), with a colour that would show a wrong matrix.
//   deckboy-scratch-deck-check <folder to work in> [a clip to time instead]
#include "engine/direction_inproc.hpp"
#include "engine/libav_decoder.hpp"
#include "engine/scratch_copy.hpp"
#include "engine/scratch_deck.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/channel_layout.h>
}

using namespace deckboy::engine;

namespace {
int failures = 0;
void expect(bool ok, const char* what, double got = 0.0) {
  std::printf("%s %s (%.4g)\n", ok ? "ok  " : "FAIL", what, got);
  std::fflush(stdout);
  if (!ok) ++failures;
}
constexpr int kW = 640, kH = 720, kFps = 30, kFrames = 90;   // over 576 lines: HD colour
constexpr int kY = 63, kU = 102, kV = 240;                   // BT.709 red, in limited range

// Eight blocks across the top spell the frame's number; the rest is red.
bool writeClip(const std::string& path, AVCodecID id, AVPixelFormat pix,
               int height = kH, AVColorSpace space = AVCOL_SPC_BT709) {
  AVFormatContext* out = nullptr;
  avformat_alloc_output_context2(&out, nullptr, "mov", path.c_str());
  const AVCodec* codec = avcodec_find_encoder(id);
  if (!out || !codec) return false;
  AVCodecContext* enc = avcodec_alloc_context3(codec);
  enc->width = kW;
  enc->height = height;
  enc->pix_fmt = pix;
  enc->time_base = AVRational {1, kFps};
  enc->framerate = AVRational {kFps, 1};
  enc->gop_size = 60;
  enc->bit_rate = 8000000;
  enc->colorspace = space;
  enc->color_range = AVCOL_RANGE_MPEG;
  if (avcodec_open2(enc, codec, nullptr) < 0) return false;
  AVStream* st = avformat_new_stream(out, nullptr);
  avcodec_parameters_from_context(st->codecpar, enc);
  st->time_base = enc->time_base;
  st->avg_frame_rate = enc->framerate;
  if (avio_open(&out->pb, path.c_str(), AVIO_FLAG_WRITE) < 0 || avformat_write_header(out, nullptr) < 0) return false;
  AVFrame* f = av_frame_alloc();
  f->format = pix;
  f->width = kW;
  f->height = height;
  f->colorspace = space;
  f->color_range = AVCOL_RANGE_MPEG;
  av_frame_get_buffer(f, 0);
  AVPacket* pkt = av_packet_alloc();
  const bool ten = pix == AV_PIX_FMT_YUV422P10;
  const int redY = space == AVCOL_SPC_SMPTE170M ? 81 : kY;
  const int redU = space == AVCOL_SPC_SMPTE170M ? 90 : kU;
  auto put = [&](int plane, int x, int y, int v) {
    if (ten) reinterpret_cast<std::uint16_t*>(f->data[plane] + y * f->linesize[plane])[x] = static_cast<std::uint16_t>(v << 2);
    else f->data[plane][y * f->linesize[plane] + x] = static_cast<std::uint8_t>(v);
  };
  auto drain = [&] {
    while (avcodec_receive_packet(enc, pkt) == 0) {
      av_packet_rescale_ts(pkt, enc->time_base, st->time_base);
      pkt->stream_index = 0;
      av_interleaved_write_frame(out, pkt);
    }
  };
  for (int n = 0; n < kFrames; ++n) {
    av_frame_make_writable(f);
    for (int y = 0; y < height; ++y)
      for (int x = 0; x < kW; ++x) {
        const bool code = y < 160;
        const bool dark = y >= height * 5 / 6;
        put(0, x, y, code ? ((n >> (x / 80)) & 1 ? 235 : 16) : dark ? 30 : redY);
        const int cy = ten ? y : y / 2;
        if (x % 2 == 0 && (ten || y % 2 == 0)) {
          put(1, x / 2, cy, code || dark ? 128 : redU);
          put(2, x / 2, cy, code || dark ? 128 : kV);
        }
      }
    f->pts = n;
    avcodec_send_frame(enc, f);
    drain();
  }
  avcodec_send_frame(enc, nullptr);
  drain();
  av_write_trailer(out);
  avio_closep(&out->pb);
  avformat_free_context(out);
  avcodec_free_context(&enc);
  av_frame_free(&f);
  av_packet_free(&pkt);
  return true;
}

int numberOf(const DecodedFrame& f) {   // RGBA
  int n = 0;
  for (int b = 0; b < 8; ++b) {
    const std::size_t at = (static_cast<std::size_t>(80) * f.width + b * f.width / 8 + f.width / 16) * 4;
    if (at < f.pixels.size() && f.pixels[at] > 128) n |= 1 << b;
  }
  return n;
}
// Compare actual decoded source and copy pixels away from block boundaries.
void compareColourAndOrder(const std::string& source, const std::string& dest,
                           const std::vector<int>& order, int height) {
  deckboy::libav::VideoPipeline original, baked;
  deckboy::libav::VideoOpenParams open;
  open.path = source;
  open.format = FramePixelFormat::RGBA32;
  open.randomAccess = true;
  const bool originalOk = original.open(open);
  open.path = dest;
  const bool bakedOk = baked.open(open);
  expect(originalOk && bakedOk, "original and JPEG copy decode");
  if (!originalOk || !bakedOk) {
    return;
  }
  int wrong = 0, worst = 0, darkWorst = 0;
  for (std::size_t i = 0; i < order.size(); ++i) {
    DecodedFrame before, after;
    const bool read = original.frameAt((order[i] + 0.5) / kFps, before) &&
                      baked.frameAt((i + 0.5) / kFps, after);
    if (!read || numberOf(before) != order[i] || numberOf(after) != order[i] ||
        before.width != kW || before.height != height || after.width != kW || after.height != height ||
        before.pixels.size() < static_cast<std::size_t>(kW) * height * 4 ||
        after.pixels.size() < static_cast<std::size_t>(kW) * height * 4) {
      ++wrong;
      continue;
    }
    for (int y : {height * 500 / 720, height * 650 / 720}) {
      const std::size_t at = (static_cast<std::size_t>(y) * kW + 300) * 4;
      int& sampleWorst = y == height * 500 / 720 ? worst : darkWorst;
      for (int c = 0; c < 3; ++c) {
        sampleWorst = std::max(sampleWorst, std::abs(int(before.pixels[at + c]) - int(after.pixels[at + c])));
      }
    }
  }
  expect(wrong == 0, "every JPEG frame is in the right order", wrong);
  expect(worst <= 8, "JPEG copy keeps red in the source matrix", worst);
  expect(darkWorst <= 6, "JPEG copy keeps dark levels in the source range", darkWorst);
}
void checkDirectionColour(const std::string& source, const std::string& dest, bool bounce,
                          int height = kH) {
  constexpr int first = 4, last = 12;
  std::string why;
  DirectionCopy made;
  const auto status = bakeDirectionInProcess(source, dest, double(first) / kFps, double(last) / kFps,
                                             bounce, 0, nullptr, nullptr, &why, &made);
  expect(status == RemuxResult::Done, why.empty() ? "in-process direction copy made" : why.c_str());
  if (status != RemuxResult::Done) {
    return;
  }
  std::vector<int> order;
  if (bounce) {
    for (int n = first; n < last; ++n) { order.push_back(n); }
    for (int n = last - 2; n > first; --n) { order.push_back(n); }
  } else {
    for (int n = last - 1; n >= first; --n) { order.push_back(n); }
  }
  expect(std::fabs(made.seconds - double(order.size()) / kFps) < 0.001,
         "in-process direction copy has the correct duration", made.seconds);
  compareColourAndOrder(source, dest, order, height);
}

bool waitReady(ScratchDeck& deck) {
  for (int i = 0; i < 2000 && deck.state() == ScratchDeck::State::Loading; ++i) SDL_Delay(5);
  return deck.state() == ScratchDeck::State::Ready;
}

// A real clip: how long one picture takes while a hand goes back and forth.
int timeClip(const std::string& clip, const std::string& dir) {
  std::string why;
  const ScratchNeed need = scratchNeed(clip, &why);
  std::string file = clip;
  if (need == ScratchNeed::Copy) {
    file = dir + "/timed-scratch.mov";
    const auto from = std::chrono::steady_clock::now();
    if (makeScratchCopy(clip, file, 1920, nullptr, nullptr, &why) != ScratchCopyResult::Done) {
      std::printf("no copy: %s\n", why.c_str());
      return 1;
    }
    std::printf("copy made in %.1f s\n", std::chrono::duration<double>(std::chrono::steady_clock::now() - from).count());
  } else if (need != ScratchNeed::None) {
    std::printf("%s\n", why.c_str());
    return 1;
  }
  deckboy::libav::VideoPipeline p;
  deckboy::libav::VideoOpenParams open;
  open.path = file;
  open.format = FramePixelFormat::NV12;
  open.randomAccess = true;
  if (!p.open(open)) return 1;
  std::vector<double> ms;
  DecodedFrame f;
  for (int i = 0; i < 300; ++i) {
    const double at = 4.0 + 2.5 * std::sin(i * 0.21) + 0.5 * std::sin(i * 1.7);
    const auto from = std::chrono::steady_clock::now();
    if (!p.frameAt(at, f)) return 1;
    ms.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count());
  }
  std::sort(ms.begin(), ms.end());
  std::printf("%dx%d: median %.1f ms, 95%% %.1f, worst %.1f\n", f.width, f.height, ms[150], ms[285], ms.back());
  return 0;
}
}  // namespace

int main(int argc, char** argv) {
  av_log_set_level(AV_LOG_ERROR);
  const std::string dir = argc > 1 ? argv[1] : ".";
  SDL_CreateDirectory(dir.c_str());
  if (argc > 2) return timeClip(argv[2], dir);
  const std::string clip = dir + "/numbered.mov", intra = dir + "/numbered-prores.mov", copy = dir + "/numbered-scratch.mov";
  std::string why;
  expect(writeClip(clip, AV_CODEC_ID_MPEG4, AV_PIX_FMT_YUV420P), "made the numbered clip");
  expect(writeClip(intra, AV_CODEC_ID_PRORES, AV_PIX_FMT_YUV422P10), "and one in ProRes");
  expect(scratchNeed(clip, &why) == ScratchNeed::Copy, "an ordinary clip needs a copy");
  expect(scratchNeed(intra, &why) == ScratchNeed::None, "a ProRes clip does not");
  std::atomic<double> progress {0.0};
  expect(makeScratchCopy(clip, copy, 0, &progress, nullptr, &why) == ScratchCopyResult::Done, why.c_str());
  expect(progress.load() == 1.0, "the copy says it is done", progress.load());
  std::atomic<bool> cancel {true};
  expect(makeScratchCopy(clip, dir + "/never.mov", 0, nullptr, &cancel, &why) == ScratchCopyResult::Cancelled,
         "a cancelled copy stops");
  expect(!SDL_GetPathInfo((dir + "/never.mov").c_str(), nullptr) &&
         !SDL_GetPathInfo((dir + "/never.mov.part").c_str(), nullptr), "and leaves nothing behind");

  for (const std::string& file : {copy, intra}) {
    deckboy::libav::VideoPipeline p;
    deckboy::libav::VideoOpenParams open;
    open.path = file;
    open.format = FramePixelFormat::RGBA32;
    open.randomAccess = true;
    expect(p.open(open), "opens for any frame");
    int wrong = 0;
    DecodedFrame f;
    for (int i = 0; i < 200; ++i) {
      const int want = (i * 37 + (i % 7) * 11) % kFrames;
      if (!p.frameAt((want + 0.5) / kFps, f) || numberOf(f) != want) ++wrong;
    }
    expect(wrong == 0, "any frame, in any order, is the right one", wrong);
    const std::size_t at = (static_cast<std::size_t>(500) * f.width + 300) * 4;
    // BT.709 limited 63/102/240 is (255, 0, 0)-ish: what the clip itself shows.
    const int r = f.pixels[at], g = f.pixels[at + 1], b = f.pixels[at + 2];
    std::printf("     red comes out %d %d %d\n", r, g, b);
    expect(std::abs(r - 255) <= 4 && g <= 28 && b <= 12, "in the clip's own colour", r);
  }

  // The source is HD BT.709 limited range; the JPEG copy is BT.601 full
  // range. Also test an SD BT.601 limited-range source at identical size:
  // swscale's same-format fast copy used to skip range expansion.
  const std::string sd = dir + "/numbered-601.mov", sdCopy = dir + "/numbered-601-scratch.mov";
  expect(writeClip(sd, AV_CODEC_ID_MPEG4, AV_PIX_FMT_YUV420P, 480, AVCOL_SPC_SMPTE170M),
         "made BT.601 limited-range clip");
  expect(makeScratchCopy(sd, sdCopy, 0, nullptr, nullptr, &why) == ScratchCopyResult::Done,
         "BT.601 scratch copy made");
  std::vector<int> forward;
  for (int n = 0; n < 12; ++n) { forward.push_back(n); }
  compareColourAndOrder(sd, sdCopy, forward, 480);
  compareColourAndOrder(clip, copy, forward, kH);
  checkDirectionColour(clip, dir + "/numbered-reverse.mov", false);
  checkDirectionColour(clip, dir + "/numbered-bounce.mov", true);
  checkDirectionColour(copy, dir + "/numbered-full-range-reverse.mov", false);
  checkDirectionColour(sd, dir + "/numbered-601-reverse.mov", false, 480);
  checkDirectionColour(sdCopy, dir + "/numbered-601-full-reverse.mov", false, 480);

  ScratchDeck deck;
  ScratchDeck::Clip c;
  c.pictureFile = copy;
  c.in = 0.5;
  c.out = 2.5;
  c.fps = kFps;
  c.format = FramePixelFormat::RGBA32;
  deck.load(c);
  expect(waitReady(deck), "the deck loads it");
  deck.platter().load(0.0, 2.0, false);
  deck.platter().grab();
  deck.startPictures();
  std::vector<std::int16_t> sound(256 * 2);
  int wrong = 0;
  for (double to : {1.0, 0.2, 1.7, 0.9, 0.0, 1.95}) {
    deck.platter().moveBy(to - deck.platter().position(), 0.016);
    DecodedFrame f;
    deckboy::engine::DecodedFramePtr got;
    for (int i = 0; i < 90; ++i) {
      deck.renderSound(sound.data(), 256);
      SDL_Delay(1);
      if (deck.takePicture(got)) f = std::move(*got);
    }
    // The hand is still now. Its picture comes from another thread, which a busy
    // machine may leave waiting (GitHub's did, once): half a second at most, how
    // long it took is printed, and the picture has to be the exact one and stay.
    const int want = static_cast<int>(std::floor((0.5 + deck.platter().position()) * kFps + 1e-6));
    int late = 0;
    while (late < 500 && (f.pixels.empty() || numberOf(f) != want)) {
      SDL_Delay(1);
      ++late;
      if (deck.takePicture(got)) f = std::move(*got);
    }
    if (late > 0) std::printf("     at %.3f the picture took %d ms more\n", to, late);
    SDL_Delay(30);
    if (deck.takePicture(got)) f = std::move(*got);
    if (f.pixels.empty() || numberOf(f) != want) {
      std::printf("     at %.3f wanted %d, got %d\n", to, want, f.pixels.empty() ? -1 : numberOf(f));
      ++wrong;
    }
  }
  expect(wrong == 0, "the picture is where the hand put it", wrong);
  deck.unload();
  expect(deck.state() == ScratchDeck::State::Empty, "and it unloads");
  std::printf(failures ? "%d FAILED\n" : "all scratch deck checks pass\n", failures);
  return failures ? 1 : 0;
}
