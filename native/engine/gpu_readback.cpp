#include "gpu_readback.hpp"

#include <algorithm>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <iostream>
#include <map>
#include <mutex>
#include <thread>
#include <vector>

#ifdef _WIN32
#include <d3d11.h>
#endif

namespace deckboy::gpu {
namespace {

// A FRAME'S COPY, SHARED OUT. A 4K HDR10 frame is 25 MB and a 4K BGRA one 33,
// copied on the thread that also draws the outputs: five to ten of a 60 Hz
// frame's 16.7 ms on one core, and a recording beside a 4K60 clip cost the
// output frames for it (2026-12-31). Four take a quarter each. Threads of their
// own, not the effects' pool: that one may be in the middle of a decoder's
// frame, and the copy would wait for it.
class CopyCrew {
 public:
  static CopyCrew& get() {
    static CopyCrew& crew = *new CopyCrew();   // never ended: its threads sleep
    return crew;
  }
  // Rows of `rowBytes`; the source's may be further apart. Any thread; one
  // copy at a time, a second one meanwhile does its own.
  void rows(std::uint8_t* out, std::size_t outPitch, const std::uint8_t* from, std::size_t fromPitch,
            std::size_t rowBytes, int count) {
    const Job whole {out, outPitch, from, fromPitch, rowBytes};
    std::unique_lock<std::mutex> one(turn_, std::try_to_lock);
    if (threads_.empty() || !one.owns_lock() || rowBytes * static_cast<std::size_t>(std::max(0, count)) < (4u << 20)) {
      part(whole, 0, count);
      return;
    }
    const int bands = static_cast<int>(threads_.size()) + 1, each = (count + bands - 1) / bands;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      job_ = whole;
      count_ = count;
      each_ = each;
      left_ = bands - 1;
      ++round_;
    }
    wake_.notify_all();
    part(whole, 0, std::min(count, each));
    std::unique_lock<std::mutex> lock(mutex_);
    done_.wait(lock, [this] { return left_ == 0; });
  }

 private:
  struct Job {
    std::uint8_t* out = nullptr;
    std::size_t outPitch = 0;
    const std::uint8_t* from = nullptr;
    std::size_t fromPitch = 0, rowBytes = 0;
  };
  CopyCrew() {
    const unsigned cores = std::thread::hardware_concurrency();
    for (unsigned i = 1; i < 4 && i * 2 < cores; ++i) {
      try {
        threads_.emplace_back([this, i] { work(static_cast<int>(i)); });
      } catch (...) {
        break;   // no more threads to be had: the copy is shared by fewer
      }
    }
  }
  static void part(const Job& j, int first, int last) {
    for (int y = first; y < last; ++y) {
      std::memcpy(j.out + j.outPitch * static_cast<std::size_t>(y), j.from + j.fromPitch * static_cast<std::size_t>(y), j.rowBytes);
    }
  }
  void work(int band) {
    std::uint64_t seen = 0;
    for (;;) {
      Job job;
      int first = 0, last = 0;
      {
        std::unique_lock<std::mutex> lock(mutex_);
        wake_.wait(lock, [&] { return round_ != seen; });
        seen = round_;
        job = job_;
        first = std::min(count_, band * each_);
        last = std::min(count_, first + each_);
      }
      part(job, first, last);
      std::lock_guard<std::mutex> lock(mutex_);
      if (--left_ == 0) done_.notify_one();
    }
  }
  std::vector<std::thread> threads_;
  std::mutex turn_, mutex_;
  std::condition_variable wake_, done_;
  Job job_ {};
  int count_ = 0, each_ = 0, left_ = 0;
  std::uint64_t round_ = 0;
};

#ifdef _WIN32
// The renderer's device, or null when this is not a D3D11 renderer. Duplicated
// rather than shared with the decoder's copy: this file must build with
// in-process decode switched off, and it is four lines.
ID3D11Device* rendererDevice(SDL_Renderer* renderer) {
  if (!renderer) {
    return nullptr;
  }
  return reinterpret_cast<ID3D11Device*>(
    SDL_GetPointerProperty(SDL_GetRendererProperties(renderer),
                           SDL_PROP_RENDERER_D3D11_DEVICE_POINTER, nullptr));
}
#endif
}  // namespace

// SDL_RenderReadPixels is SYNCHRONOUS: it asks the GPU for the surface and
// blocks the calling thread until the copy has drained. MEASURED on the
// recording path, that is 11.8ms for one 1080 frame and 21-24ms for 4K, on the
// render thread, every frame -- roughly 700MB/s, which is nowhere near bus
// bandwidth and is simply the pipeline stall. It put a hard ~45fps ceiling on a
// 4K recording and ~18fps in practice once the encoder write is added, so 50
// and 59.94 were unreachable no matter what the muxer was told.
//
// The fix is the standard one: CopyResource into a ring of STAGING textures and
// Map the OLDEST with DO_NOT_WAIT, so the CPU only ever touches a frame the GPU
// finished with two frames ago and never waits.
//
// THAT LATENCY IS NOT FREE, AND THIS COMMENT USED TO SAY IT WAS. It read
// "costs two frames of latency, which is meaningless for a file recording",
// which is true of the picture considered on its own and false the moment
// anything has to stay in step with it. The picture handed over here was
// composited about kAsyncReadbackDepth frames ago; the SOUND that gets muxed
// beside it is read at hand-over time and is therefore current. MEASURED
// 2026-09-14 on two machines: recorded sound sits 4.51 frames (sd 0.44, n=9)
// ahead of its own picture, constant from 25 to 60fps, and this ring is where
// it comes from.
//
// Not fixed, and the reason is worth knowing before anyone tries: a frame
// carries no measure of its own age. `capturedAtMs` is stamped when the
// readback COMPLETES, not when the frame was composited, so there is nothing
// to ask. The audio-tap fix in v0.99.365 worked precisely because the device
// COULD be asked what it was still holding; until a frame can be asked when it
// was drawn, any correction here is a chosen constant rather than a measured
// one. See private-notes/DEVNOTES.md for the steps.
//
// The recording pacer already allows for this latency. Nothing on the audio
// side does.
// ============================================================================

namespace {
// Three deep in both implementations: one slot being written by the GPU, one in
// flight, one safe to read. Published in the header because the recording
// pacer has to allow for this latency (see kAsyncReadbackDepth).
constexpr int kStagingRingSize = kAsyncReadbackDepth;
// A ring that hands over EVERY picture (a recording) is deeper than the lag it
// reads at, so a card that is late for a frame or two has somewhere to put the
// next ones while the late one waits its turn.
constexpr int kEveryFrameRingSize = kAsyncReadbackDepth + 3;
// Which slot holds which picture: written at `head`, read at the oldest.
//
// The plain ring writes over the oldest slot whether it was read or not, so a
// card that is late once loses that picture for good: right for a monitor or a
// stream, which want the newest. A RECORDING wants them all, in order, and
// each one lost that way was a picture skipped and another written twice.
struct RingOrder {
  int slots = kStagingRingSize;
  int head = 0;
  int waiting = 0;   // pictures asked for and not handed over yet
  explicit RingOrder(bool everyFrame = false) : slots(everyFrame ? kEveryFrameRingSize : kStagingRingSize) {}
  bool every() const { return slots > kStagingRingSize; }
  bool full() const { return waiting >= slots; }
  int oldest() const { return (head + slots - waiting) % slots; }
  void issued() { head = (head + 1) % slots; ++waiting; }
  void taken() { --waiting; }
  // Old enough to read without the card still drawing it, as a rule.
  bool due() const { return waiting >= kAsyncReadbackDepth; }
};
#ifdef _WIN32
struct StagingReadback {
  explicit StagingReadback(bool everyFrame) : order(everyFrame) {}
  RingOrder order;
  std::uint64_t timestamp[kEveryFrameRingSize] {};
  ID3D11Device* device = nullptr;
  ID3D11DeviceContext* context = nullptr;
  ID3D11Texture2D* ring[kEveryFrameRingSize] = {};
  int width = 0;
  int height = 0;
  int bytesPerPixel = 4;  // 8 for half-float RGBA
};
#endif
// ----------------------------------------------------------------------------
// SDL_GPU path: one asynchronous readback for Metal, Vulkan and D3D12.
//
// The D3D11 ring below only ever helped Windows, and 4K at 50 and 60 was
// unreachable everywhere else -- the synchronous read costs 16.8-18.8ms a frame
// and 60fps has 16.7ms to spend in total. SDL3 has no way to reach the
// MTLTexture behind an SDL texture, so a Metal-specific path is not even
// expressible through the public API; but the SDL_GPU renderer exposes both its
// device and its textures, and SDL_DownloadFromGPUTexture is genuinely
// asynchronous -- it runs on the GPU timeline and hands back a fence.
//
// Same shape as the D3D11 ring: issue this frame's download, then read the
// OLDEST slot only if its fence has already signalled. QueryGPUFence never
// blocks, so a slow frame degrades into a repeat rather than a stall.
// SDL 3.4 is the floor: SDL_PROP_TEXTURE_GPU_TEXTURE_POINTER does not exist in
// 3.2, and building against it there is a compile error rather than a graceful
// absence. CI found exactly that -- it built SDL from release-3.2.x while this
// desk had 3.4 from vcpkg. CI now requires 3.4; this guard is for anyone
// building against an older SDL, who falls back to the synchronous read.
#if SDL_VERSION_ATLEAST(3, 4, 0)
struct GpuDownloadReadback {
  explicit GpuDownloadReadback(bool everyFrame) : order(everyFrame) {}
  RingOrder order;
  std::uint64_t timestamp[kEveryFrameRingSize] {};
  SDL_Renderer* renderer = nullptr;
  SDL_GPUDevice* device = nullptr;
  SDL_GPUTransferBuffer* ring[kEveryFrameRingSize] = {};
  SDL_GPUFence* fence[kEveryFrameRingSize] = {};
  int width = 0;
  int height = 0;
  int bytesPerPixel = 4;  // 8 for half-float RGBA
  // The frame asked for, read once the renderer has submitted it
  // (readbacksAfterPresent).
  SDL_Texture* pendingSource = nullptr;
  std::uint64_t pendingAtNs = 0;
};

// Every live readback, for readbacksAfterPresent. All on the render thread.
std::vector<GpuDownloadReadback*>& liveGpuReadbacks() {
  static std::vector<GpuDownloadReadback*> live;
  return live;
}

SDL_GPUDevice* rendererGpuDevice(SDL_Renderer* renderer) {
  if (!renderer) {
    return nullptr;
  }
  return static_cast<SDL_GPUDevice*>(
    SDL_GetPointerProperty(SDL_GetRendererProperties(renderer),
                           SDL_PROP_RENDERER_GPU_DEVICE_POINTER, nullptr));
}

SDL_GPUTexture* textureGpuHandle(SDL_Texture* texture) {
  if (!texture) {
    return nullptr;
  }
  return static_cast<SDL_GPUTexture*>(
    SDL_GetPointerProperty(SDL_GetTextureProperties(texture),
                           SDL_PROP_TEXTURE_GPU_TEXTURE_POINTER, nullptr));
}

void* createGpuDownloadReadback(SDL_Renderer* renderer, int width, int height, int bytesPerPixel,
                                bool everyFrame) {
  SDL_GPUDevice* device = rendererGpuDevice(renderer);
  if (!device || width <= 0 || height <= 0) {
    return nullptr;
  }
  auto* rb = new GpuDownloadReadback(everyFrame);
  rb->renderer = renderer;
  rb->device = device;
  rb->width = width;
  rb->height = height;
  rb->bytesPerPixel = bytesPerPixel;
  liveGpuReadbacks().push_back(rb);
  const Uint32 bytes = static_cast<Uint32>(width) * static_cast<Uint32>(height) *
                       static_cast<Uint32>(bytesPerPixel);
  for (int i = 0; i < rb->order.slots; ++i) {
    SDL_GPUTransferBufferCreateInfo info {};
    info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
    info.size = bytes;
    rb->ring[i] = SDL_CreateGPUTransferBuffer(device, &info);
    if (!rb->ring[i]) {
      for (int j = 0; j < i; ++j) {
        SDL_ReleaseGPUTransferBuffer(device, rb->ring[j]);
      }
      auto& live = liveGpuReadbacks();
      live.erase(std::remove(live.begin(), live.end(), rb), live.end());
      delete rb;
      return nullptr;
    }
  }
  return rb;
}

void destroyGpuDownloadReadback(void* handle) {
  auto* rb = static_cast<GpuDownloadReadback*>(handle);
  if (!rb) return;
  auto& live = liveGpuReadbacks();
  live.erase(std::remove(live.begin(), live.end(), rb), live.end());
  for (int i = 0; i < rb->order.slots; ++i) {
    // A fence still in flight must be waited on before its buffer goes away,
    // or the GPU writes into freed memory. This is the one place we DO block.
    if (rb->fence[i]) {
      SDL_WaitForGPUFences(rb->device, true, &rb->fence[i], 1);
      SDL_ReleaseGPUFence(rb->device, rb->fence[i]);
      rb->fence[i] = nullptr;
    }
    if (rb->ring[i]) {
      SDL_ReleaseGPUTransferBuffer(rb->device, rb->ring[i]);
      rb->ring[i] = nullptr;
    }
  }
  delete rb;
}

// The oldest picture out of the ring, once its fence has signalled. Never waits.
bool gpuDownloadTakeOldest(GpuDownloadReadback* rb, std::uint8_t* out, std::size_t outBytes,
                           std::uint64_t* sourceAtNs) {
  // DECKBOY_EGRESS_BENCH=1 prints the costs every 100 frames. Read once:
  // this runs on the render thread at frame rate.
  static const bool bench = [] {
    const char* e = std::getenv("DECKBOY_EGRESS_BENCH");
    return e && *e;
  }();
  const Uint64 t0 = SDL_GetPerformanceCounter();
  const int oldest = rb->order.oldest();
  if (!rb->fence[oldest] || !SDL_QueryGPUFence(rb->device, rb->fence[oldest])) {
    if (bench) {
      static int miss = 0;
      if (++miss % 100 == 0) {
        std::cerr << "gpu-readback fence-miss x" << miss << std::endl;
      }
    }
    return false;   // still in flight; never wait on the render thread
  }
  const std::size_t frameBytes = static_cast<std::size_t>(rb->width) *
                                 static_cast<std::size_t>(rb->height) * static_cast<std::size_t>(rb->bytesPerPixel);
  bool ok = outBytes >= frameBytes;
  if (ok) {
    if (void* mapped = SDL_MapGPUTransferBuffer(rb->device, rb->ring[oldest], false)) {
      const std::size_t row = static_cast<std::size_t>(rb->width) * static_cast<std::size_t>(rb->bytesPerPixel);
      CopyCrew::get().rows(out, row, static_cast<const std::uint8_t*>(mapped), row, row, rb->height);
      SDL_UnmapGPUTransferBuffer(rb->device, rb->ring[oldest]);
    } else {
      ok = false;
    }
  }
  // Signalled, so this waits for nothing: it lets SDL take the finished command
  // back before its fence goes to another one.
  SDL_WaitForGPUFences(rb->device, true, &rb->fence[oldest], 1);
  SDL_ReleaseGPUFence(rb->device, rb->fence[oldest]);
  rb->fence[oldest] = nullptr;
  rb->order.taken();
  if (ok && sourceAtNs) *sourceAtNs = rb->timestamp[oldest];
  if (bench) {
    static int n = 0; static double map = 0;
    map += (SDL_GetPerformanceCounter() - t0) * 1000.0 / static_cast<double>(SDL_GetPerformanceFrequency());
    if (++n == 100) {
      std::cerr << "gpu-readback map=" << (map / n) << "ms" << std::endl;
      n = 0; map = 0;
    }
  }
  return ok;
}

bool gpuDownloadReadbackFrame(void* handle, SDL_Texture* source,
                              std::uint8_t* out, std::size_t outBytes,
                              int width, int height, std::uint64_t submittedAtNs,
                              std::uint64_t* sourceAtNs) {
  auto* rb = static_cast<GpuDownloadReadback*>(handle);
  if (!rb || !source) {
    return false;
  }
  if (rb->width != width || rb->height != height) {
    return false;   // caller recreates on a raster change
  }

  if (!textureGpuHandle(source)) {
    return false;
  }
  // READ AFTER THE PRESENT, NOT NOW. SDL's GPU renderer submits its frame
  // only at SDL_RenderPresent -- SDL_FlushRenderer records the draws but does
  // not submit them -- so a download submitted here ran on the GPU ahead of
  // the very draws that fill the texture. Every recording made through this
  // path, on every machine using the GPU renderer (macOS and Linux by
  // default), came out as one frozen picture. The download is issued by
  // readbacksAfterPresent, right after this frame has gone to the GPU and
  // before the next one is drawn.
  rb->pendingSource = source;
  rb->pendingAtNs = submittedAtNs;
  // Ring still filling; or FEED ONLY: no buffer means "keep the ring moving,
  // read nothing". A reader that wants a frame only now and then (the scopes,
  // while their analyser is busy) still gets a recent one when it does ask.
  if (!rb->order.due() || !out) return false;
  return gpuDownloadTakeOldest(rb, out, outBytes, sourceAtNs);
}

bool gpuDownloadReadbackAgain(void* handle, std::uint8_t* out, std::size_t outBytes) {
  auto* rb = static_cast<GpuDownloadReadback*>(handle);
  return rb && out && rb->order.every() && rb->order.due() && gpuDownloadTakeOldest(rb, out, outBytes, nullptr);
}

// The download a frame asked for, now that the renderer has submitted that
// frame. With no slot free it skips this frame: for the newest-only reader the
// oldest slot is free once its download is done, read or not.
void issuePendingDownload(GpuDownloadReadback* rb) {
  SDL_Texture* source = rb->pendingSource;
  rb->pendingSource = nullptr;
  SDL_GPUTexture* tex = textureGpuHandle(source);
  if (!tex) {
    return;
  }
  if (rb->order.full()) {
    const int oldest = rb->order.oldest();
    if (rb->order.every() || (rb->fence[oldest] && !SDL_QueryGPUFence(rb->device, rb->fence[oldest]))) return;
    rb->order.taken();
  }
  const int slot = rb->order.head;
  SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(rb->device);
  if (!cmd) {
    return;
  }
  SDL_GPUCopyPass* pass = SDL_BeginGPUCopyPass(cmd);
  if (!pass) {
    SDL_SubmitGPUCommandBuffer(cmd);
    return;
  }
  SDL_GPUTextureRegion region {};
  region.texture = tex;
  region.w = static_cast<Uint32>(rb->width);
  region.h = static_cast<Uint32>(rb->height);
  region.d = 1;
  SDL_GPUTextureTransferInfo dst {};
  dst.transfer_buffer = rb->ring[slot];
  dst.pixels_per_row = static_cast<Uint32>(rb->width);
  dst.rows_per_layer = static_cast<Uint32>(rb->height);
  SDL_DownloadFromGPUTexture(pass, &region, &dst);
  SDL_EndGPUCopyPass(pass);
  if (rb->fence[slot]) {
    // Signalled (checked above), so this waits for nothing: SDL takes the
    // finished command back, and only then may its fence be used again.
    SDL_WaitForGPUFences(rb->device, true, &rb->fence[slot], 1);
    SDL_ReleaseGPUFence(rb->device, rb->fence[slot]);
    rb->fence[slot] = nullptr;
  }
  rb->fence[slot] = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
  rb->timestamp[slot] = rb->pendingAtNs;
  rb->order.issued();
}
#else   // SDL < 3.4: there is no SDL_GPU texture property to read from.
void* createGpuDownloadReadback(SDL_Renderer*, int, int, int, bool) { return nullptr; }
void destroyGpuDownloadReadback(void*) {}
bool gpuDownloadReadbackFrame(void*, SDL_Texture*, std::uint8_t*, std::size_t,
                              int, int, std::uint64_t, std::uint64_t*) { return false; }
bool gpuDownloadReadbackAgain(void*, std::uint8_t*, std::size_t) { return false; }
#endif

// Which implementation a handle belongs to. Both rings hand back the same
// "false means reuse the previous picture" contract, so the only thing the
// caller ever sees is that one of them exists.
struct ReadbackHandle {
  void* d3d11 = nullptr;
  void* gpu = nullptr;
};

void* createD3D11Readback(SDL_Renderer* renderer, int width, int height, bool halfFloat, bool everyFrame) {
#ifdef _WIN32
  ID3D11Device* device = rendererDevice(renderer);
  if (!device || width <= 0 || height <= 0) {
    return nullptr;
  }
  auto* rb = new StagingReadback(everyFrame);
  rb->device = device;
  device->GetImmediateContext(&rb->context);
  rb->width = width;
  rb->height = height;
  rb->bytesPerPixel = halfFloat ? 8 : 4;
  if (!rb->context) {
    delete rb;
    return nullptr;
  }
  D3D11_TEXTURE2D_DESC desc {};
  desc.Width = static_cast<UINT>(width);
  desc.Height = static_cast<UINT>(height);
  desc.MipLevels = 1;
  desc.ArraySize = 1;
  // BGRA, matching both the scale target and the byte order ffmpeg is fed, so
  // the mapped rows copy STRAIGHT into the egress buffer: no temporary, no
  // format conversion, no second pass over 8MB per frame.
  // A half-float compositor stays half float: CopyResource needs the formats
  // to match, and the writer thread does the encoding.
  desc.Format = halfFloat ? DXGI_FORMAT_R16G16B16A16_FLOAT : DXGI_FORMAT_B8G8R8A8_UNORM;
  desc.SampleDesc.Count = 1;
  desc.Usage = D3D11_USAGE_STAGING;
  desc.BindFlags = 0;
  desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
  for (int i = 0; i < rb->order.slots; ++i) {
    if (FAILED(device->CreateTexture2D(&desc, nullptr, &rb->ring[i]))) {
      for (int j = 0; j < i; ++j) rb->ring[j]->Release();
      rb->context->Release();
      delete rb;
      return nullptr;
    }
  }
  return rb;
#else
  (void) renderer; (void) width; (void) height; (void) halfFloat; (void) everyFrame;
  return nullptr;
#endif
}

void destroyD3D11Readback(void* handle) {
#ifdef _WIN32
  auto* rb = reinterpret_cast<StagingReadback*>(handle);
  if (!rb) return;
  for (auto*& t : rb->ring) {
    if (t) { t->Release(); t = nullptr; }
  }
  if (rb->context) rb->context->Release();
  delete rb;
#else
  (void) handle;
#endif
}

#ifdef _WIN32
// The OLDEST picture, which the GPU finished with two frames ago. DO_NOT_WAIT
// so a stall degrades into a late frame rather than blocking the render
// thread -- the whole point of the exercise.
bool d3d11TakeOldest(StagingReadback* rb, std::uint8_t* out, std::size_t outBytes,
                     std::uint64_t* sourceAtNs, double issueMs) {
  static const bool bench = [] {
    const char* e = std::getenv("DECKBOY_EGRESS_BENCH");
    return e && *e;
  }();
  const Uint64 t0 = SDL_GetPerformanceCounter();
  const int oldest = rb->order.oldest();
  D3D11_MAPPED_SUBRESOURCE mapped {};
  const HRESULT hr = rb->context->Map(rb->ring[oldest], 0, D3D11_MAP_READ,
                                      D3D11_MAP_FLAG_DO_NOT_WAIT, &mapped);
  if (FAILED(hr) || !mapped.pData) {
    return false;
  }
  const std::size_t rowBytes = static_cast<std::size_t>(rb->width) * static_cast<std::size_t>(rb->bytesPerPixel);
  const bool ok = outBytes >= rowBytes * static_cast<std::size_t>(rb->height);
  if (ok) {
    CopyCrew::get().rows(out, rowBytes, static_cast<const std::uint8_t*>(mapped.pData), mapped.RowPitch, rowBytes,
                         rb->height);
  }
  rb->context->Unmap(rb->ring[oldest], 0);
  rb->order.taken();
  if (ok && sourceAtNs) *sourceAtNs = rb->timestamp[oldest];
  if (bench) {
    static int n = 0; static double sIssue = 0, sMap = 0;
    sIssue += issueMs;
    sMap += static_cast<double>(SDL_GetPerformanceCounter() - t0) * 1000.0 /
            static_cast<double>(SDL_GetPerformanceFrequency());
    if (++n == 60) {
      std::cerr << "d3d11-readback copy+flush=" << (sIssue / n) << " map+copy=" << (sMap / n) << "ms "
                << rb->width << "x" << rb->height << std::endl;
      n = 0; sIssue = sMap = 0;
    }
  }
  return ok;
}
#endif

bool d3d11ReadbackFrame(void* handle, SDL_Texture* source,
                        std::uint8_t* out, std::size_t outBytes,
                        int width, int height, std::uint64_t submittedAtNs,
                        std::uint64_t* sourceAtNs) {
#ifdef _WIN32
  auto* rb = reinterpret_cast<StagingReadback*>(handle);
  if (!rb || !source) {
    return false;
  }
  if (rb->width != width || rb->height != height) {
    return false;   // caller recreates on a raster change
  }
  auto* src = reinterpret_cast<ID3D11Texture2D*>(
    SDL_GetPointerProperty(SDL_GetTextureProperties(source),
                           SDL_PROP_TEXTURE_D3D11_TEXTURE_POINTER, nullptr));
  if (!src) {
    return false;
  }
  // Issue this frame's copy, then FLUSH.
  //
  // Without the flush this never worked at all. D3D11 defers submission: the
  // CopyResource sits in the immediate context's command buffer until
  // something else forces it out, so the staging texture is still "in use" when
  // the map comes round and D3D11_MAP_FLAG_DO_NOT_WAIT dutifully refuses.
  // MEASURED before this line existed: 240 calls, 0 successes, 237 map
  // failures -- the readback returned "nothing ready" every single frame, the
  // caller served the held picture every single frame, and the recording was
  // one still image with a perfect frame count. Every frame-count check passed
  // while the picture never moved, which is exactly how it went unnoticed.
  const Uint64 tCopy0 = SDL_GetPerformanceCounter();
  if (rb->order.full() && !rb->order.every()) rb->order.taken();   // written over, read or not
  if (!rb->order.full()) {
    rb->context->CopyResource(rb->ring[rb->order.head], src);
    rb->timestamp[rb->order.head] = submittedAtNs;
    rb->context->Flush();
    rb->order.issued();
  }
  const double issueMs = static_cast<double>(SDL_GetPerformanceCounter() - tCopy0) * 1000.0 /
                         static_cast<double>(SDL_GetPerformanceFrequency());
  if (!rb->order.due()) return false;   // ring still filling: nothing old enough to read yet
  // FEED ONLY: no buffer means "keep the ring moving, read nothing". A
  // reader that wants a frame only now and then (the scopes, while their
  // analyser is busy) still gets a recent one when it does ask.
  if (!out) return false;
  return d3d11TakeOldest(rb, out, outBytes, sourceAtNs, issueMs);
#else
  (void) handle; (void) source; (void) out; (void) outBytes;
  (void) width; (void) height;
  (void) submittedAtNs; (void) sourceAtNs;
  return false;
#endif
}

bool d3d11ReadbackAgain(void* handle, std::uint8_t* out, std::size_t outBytes) {
#ifdef _WIN32
  auto* rb = reinterpret_cast<StagingReadback*>(handle);
  return rb && out && rb->order.every() && rb->order.due() && d3d11TakeOldest(rb, out, outBytes, nullptr, 0.0);
#else
  (void) handle; (void) out; (void) outBytes;
  return false;
#endif
}

}  // namespace

// ----------------------------------------------------------------------------
// Public entry points. D3D11 first where it exists, because it is the path with
// years of frames behind it; the SDL_GPU download is what gives macOS, Linux --
// and a Windows machine running the "gpu" renderer -- the same 4K60 headroom.
void* createStagingReadback(SDL_Renderer* renderer, int width, int height, bool halfFloat, bool everyFrame) {
  void* d3d11 = nullptr;
#ifdef _WIN32
  d3d11 = createD3D11Readback(renderer, width, height, halfFloat, everyFrame);
#endif
  void* gpu = d3d11 ? nullptr : createGpuDownloadReadback(renderer, width, height, halfFloat ? 8 : 4, everyFrame);
  if (!d3d11 && !gpu) {
    return nullptr;   // caller falls back to SDL_RenderReadPixels
  }
  auto* handle = new ReadbackHandle();
  handle->d3d11 = d3d11;
  handle->gpu = gpu;
  return handle;
}

void destroyStagingReadback(void* handle) {
  auto* h = static_cast<ReadbackHandle*>(handle);
  if (!h) return;
#ifdef _WIN32
  destroyD3D11Readback(h->d3d11);
#endif
  destroyGpuDownloadReadback(h->gpu);
  delete h;
}

bool stagingReadbackFrame(void* handle, SDL_Texture* source,
                          std::uint8_t* out, std::size_t outBytes,
                          int width, int height, std::uint64_t submittedAtNs,
                          std::uint64_t* sourceAtNs) {
  auto* h = static_cast<ReadbackHandle*>(handle);
  if (!h) return false;
#ifdef _WIN32
  if (h->d3d11) {
    return d3d11ReadbackFrame(h->d3d11, source, out, outBytes, width, height, submittedAtNs, sourceAtNs);
  }
#endif
  return gpuDownloadReadbackFrame(h->gpu, source, out, outBytes, width, height, submittedAtNs, sourceAtNs);
}

bool stagingReadbackAgain(void* handle, std::uint8_t* out, std::size_t outBytes) {
  auto* h = static_cast<ReadbackHandle*>(handle);
  if (!h) return false;
  return h->d3d11 ? d3d11ReadbackAgain(h->d3d11, out, outBytes) : gpuDownloadReadbackAgain(h->gpu, out, outBytes);
}

#if SDL_VERSION_ATLEAST(3, 4, 0)
namespace {
// HOW FAR A SCREENLESS RENDERER MAY RUN AHEAD OF ITS GPU. SDL holds a window's
// presents to two frames in flight, but a hidden window, or a renderer with no
// window at all, never gets a swapchain image, so nothing there waits: with an
// effect heavier than the GPU can draw at the frame rate, the frames pile up
// (90 commands deep in 20 s, measured on a software Vulkan) until memory runs
// out, and the picture falls further behind the whole time. So each of its
// frames is marked with a fence, and the fourth waits for the first.
constexpr std::size_t kScreenlessFramesInFlight = 3;
struct ScreenlessFrames {
  SDL_GPUDevice* device = nullptr;
  std::deque<SDL_GPUFence*> fences;
};
// By renderer; all on the render thread.
std::map<SDL_Renderer*, ScreenlessFrames>& screenlessFrames() {
  static std::map<SDL_Renderer*, ScreenlessFrames> frames;
  return frames;
}

void releaseScreenlessFrames(SDL_Renderer* renderer) {
  auto& all = screenlessFrames();
  const auto it = all.find(renderer);
  if (it == all.end()) return;
  for (SDL_GPUFence* fence : it->second.fences) {
    SDL_WaitForGPUFences(it->second.device, true, &fence, 1);
    SDL_ReleaseGPUFence(it->second.device, fence);
  }
  all.erase(it);
}

void holdScreenlessFrame(SDL_Renderer* renderer) {
  SDL_Window* window = SDL_GetRenderWindow(renderer);
  if (window && !(SDL_GetWindowFlags(window) & (SDL_WINDOW_HIDDEN | SDL_WINDOW_MINIMIZED))) {
    releaseScreenlessFrames(renderer);   // on a screen: SDL holds it to its own two
    return;
  }
  auto* device = static_cast<SDL_GPUDevice*>(
    SDL_GetPointerProperty(SDL_GetRendererProperties(renderer), SDL_PROP_RENDERER_GPU_DEVICE_POINTER, nullptr));
  if (!device) return;
  ScreenlessFrames& frames = screenlessFrames()[renderer];
  frames.device = device;
  // An empty command: one queue, so its fence comes after everything the frame sent.
  if (SDL_GPUCommandBuffer* mark = SDL_AcquireGPUCommandBuffer(device)) {
    if (SDL_GPUFence* fence = SDL_SubmitGPUCommandBufferAndAcquireFence(mark)) frames.fences.push_back(fence);
  }
  while (!frames.fences.empty() &&
         (frames.fences.size() > kScreenlessFramesInFlight || SDL_QueryGPUFence(device, frames.fences.front()))) {
    SDL_WaitForGPUFences(device, true, &frames.fences.front(), 1);   // also lets SDL take the command back
    SDL_ReleaseGPUFence(device, frames.fences.front());
    frames.fences.pop_front();
  }
}
}  // namespace
#endif

void readbacksAfterPresent(SDL_Renderer* renderer) {
#if SDL_VERSION_ATLEAST(3, 4, 0)
  for (GpuDownloadReadback* rb : liveGpuReadbacks()) {
    if (rb->renderer == renderer && rb->pendingSource) {
      issuePendingDownload(rb);
    }
  }
  if (renderer) holdScreenlessFrame(renderer);
#else
  (void) renderer;
#endif
}

// ----------------------------------------------------------------------------
// Uploads on SDL's GPU renderer (see gpu_readback.hpp).
#if SDL_VERSION_ATLEAST(3, 4, 0)
namespace {

// One transfer buffer per texture plane, kept, and mapped with cycle so SDL_GPU
// hands back a free one while the last is still in flight. Render thread only.
struct UploadSlot {
  SDL_GPUDevice* device = nullptr;
  SDL_GPUTransferBuffer* buffer = nullptr;
  Uint32 size = 0;
  std::uint64_t lastUsed = 0;
};

std::vector<std::pair<SDL_GPUTexture*, UploadSlot>>& uploadSlots() {
  static std::vector<std::pair<SDL_GPUTexture*, UploadSlot>> slots;
  return slots;
}

std::uint64_t& uploadClock() {
  static std::uint64_t clock = 0;
  return clock;
}

UploadSlot* uploadSlotFor(SDL_GPUDevice* device, SDL_GPUTexture* plane, Uint32 size) {
  auto& slots = uploadSlots();
  const std::uint64_t now = ++uploadClock();
  UploadSlot* slot = nullptr;
  for (auto& entry : slots) {
    if (entry.first == plane && entry.second.device == device) slot = &entry.second;
  }
  if (!slot) {
    // A plane not seen for a while belongs to a texture since destroyed (a
    // clip of another size or format): its buffer goes back before a new one.
    slots.erase(std::remove_if(slots.begin(), slots.end(), [&](auto& entry) {
      if (now - entry.second.lastUsed < 600) return false;
      if (entry.second.buffer) SDL_ReleaseGPUTransferBuffer(entry.second.device, entry.second.buffer);
      return true;
    }), slots.end());
    slots.push_back({plane, UploadSlot {device}});
    slot = &slots.back().second;
  }
  if (slot->buffer && slot->size != size) {
    SDL_ReleaseGPUTransferBuffer(device, slot->buffer);
    slot->buffer = nullptr;
  }
  if (!slot->buffer) {
    SDL_GPUTransferBufferCreateInfo info {};
    info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    info.size = size;
    slot->buffer = SDL_CreateGPUTransferBuffer(device, &info);
    slot->size = slot->buffer ? size : 0;
  }
  slot->lastUsed = now;
  return slot->buffer ? slot : nullptr;
}

bool uploadPlane(SDL_GPUDevice* device, SDL_GPUCopyPass* pass, SDL_GPUTexture* plane,
                 const std::uint8_t* source, int pitch, int rowBytes, int width, int height) {
  const Uint32 size = static_cast<Uint32>(rowBytes) * static_cast<Uint32>(height);
  UploadSlot* slot = uploadSlotFor(device, plane, size);
  if (!slot) return false;
  auto* mapped = static_cast<std::uint8_t*>(SDL_MapGPUTransferBuffer(device, slot->buffer, true));
  if (!mapped) return false;
  if (pitch == rowBytes) {
    std::memcpy(mapped, source, size);
  } else {
    for (int y = 0; y < height; ++y) {
      std::memcpy(mapped + static_cast<std::size_t>(y) * rowBytes,
                  source + static_cast<std::size_t>(y) * pitch, static_cast<std::size_t>(rowBytes));
    }
  }
  SDL_UnmapGPUTransferBuffer(device, slot->buffer);
  SDL_GPUTextureTransferInfo from {};
  from.transfer_buffer = slot->buffer;
  from.pixels_per_row = static_cast<Uint32>(width);
  from.rows_per_layer = static_cast<Uint32>(height);
  SDL_GPUTextureRegion to {};
  to.texture = plane;
  to.w = static_cast<Uint32>(width);
  to.h = static_cast<Uint32>(height);
  to.d = 1;
  SDL_UploadToGPUTexture(pass, &from, &to, false);
  return true;
}

// The planes go up on a command buffer of their own, submitted at once.
template <typename Record>
bool submitUpload(SDL_Renderer* renderer, Record&& record) {
  SDL_GPUDevice* device = rendererGpuDevice(renderer);
  if (!device) return false;
  SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(device);
  if (!cmd) return false;
  SDL_GPUCopyPass* pass = SDL_BeginGPUCopyPass(cmd);
  if (!pass) {
    SDL_CancelGPUCommandBuffer(cmd);
    return false;
  }
  const bool ok = record(device, pass);
  SDL_EndGPUCopyPass(pass);
  if (!ok) {
    SDL_CancelGPUCommandBuffer(cmd);
    return false;
  }
  return SDL_SubmitGPUCommandBuffer(cmd);
}

}  // namespace
#endif

void forgetRenderer(SDL_Renderer* renderer) {
#if SDL_VERSION_ATLEAST(3, 4, 0)
  SDL_GPUDevice* device = renderer ? rendererGpuDevice(renderer) : nullptr;
  if (!device) return;
  releaseScreenlessFrames(renderer);
  // The upload buffers are the device's: kept past it, the next clip's clean-up
  // of old ones would hand them to a device that is gone.
  auto& slots = uploadSlots();
  slots.erase(std::remove_if(slots.begin(), slots.end(), [&](auto& entry) {
    if (entry.second.device != device) return false;
    if (entry.second.buffer) SDL_ReleaseGPUTransferBuffer(device, entry.second.buffer);
    return true;
  }), slots.end());
#else
  (void) renderer;
#endif
}

bool gpuUploadNV(SDL_Renderer* renderer, SDL_Texture* texture,
                 const std::uint8_t* y, int yPitch, const std::uint8_t* uv, int uvPitch,
                 int width, int height, int bytesPerSample) {
#if SDL_VERSION_ATLEAST(3, 4, 0)
  if (!texture || width <= 1 || height <= 1 || (width & 1) || (height & 1)) return false;
  const SDL_PropertiesID props = SDL_GetTextureProperties(texture);
  auto* luma = static_cast<SDL_GPUTexture*>(
    SDL_GetPointerProperty(props, SDL_PROP_TEXTURE_GPU_TEXTURE_POINTER, nullptr));
  auto* chroma = static_cast<SDL_GPUTexture*>(
    SDL_GetPointerProperty(props, SDL_PROP_TEXTURE_GPU_TEXTURE_UV_POINTER, nullptr));
  if (!luma || !chroma) return false;
  return submitUpload(renderer, [&](SDL_GPUDevice* device, SDL_GPUCopyPass* pass) {
    // The chroma plane is half size each way, two samples a texel.
    return uploadPlane(device, pass, luma, y, yPitch, width * bytesPerSample, width, height) &&
           uploadPlane(device, pass, chroma, uv, uvPitch, width * bytesPerSample,
                       width / 2, height / 2);
  });
#else
  (void) renderer; (void) texture; (void) y; (void) yPitch; (void) uv; (void) uvPitch;
  (void) width; (void) height; (void) bytesPerSample;
  return false;
#endif
}

bool gpuUploadRGBA(SDL_Renderer* renderer, SDL_Texture* texture,
                   const std::uint8_t* pixels, int pitch, int width, int height) {
#if SDL_VERSION_ATLEAST(3, 4, 0)
  if (!texture || width <= 0 || height <= 0) return false;
  auto* plane = textureGpuHandle(texture);
  if (!plane) return false;
  return submitUpload(renderer, [&](SDL_GPUDevice* device, SDL_GPUCopyPass* pass) {
    return uploadPlane(device, pass, plane, pixels, pitch, width * 4, width, height);
  });
#else
  (void) renderer; (void) texture; (void) pixels; (void) pitch; (void) width; (void) height;
  return false;
#endif
}

// ----------------------------------------------------------------------------
// HDR P010 on the GPU (see gpu_readback.hpp).
#ifdef _WIN32
namespace {
// The same numbers as HdrEncoder::convertHalfToP010, per 2x2 block: the
// compositor's linear BT.709 light (1.0 = SDR white) to nits, to BT.2020
// primaries, through the PQ curve or HLG's inverse OOTF and OETF, to limited
// 10-bit Y'CbCr in the high bits of 16.
const char kHdrP010Shader[] = R"(
Texture2D<float4> src : register(t0);
RWTexture2D<uint> yOut : register(u0);
RWTexture2D<uint2> uvOut : register(u1);
cbuffer Params : register(b0) { float white; uint hlg; uint width; uint height; uint chroma422; uint3 pad; };
float pqOf(float nits) {
  const float m1 = 2610.0 / 16384.0, m2 = 2523.0 / 4096.0 * 128.0;
  const float c1 = 3424.0 / 4096.0, c2 = 2413.0 / 4096.0 * 32.0, c3 = 2392.0 / 4096.0 * 32.0;
  float y = pow(saturate(nits / 10000.0), m1);
  return pow((c1 + c2 * y) / (1.0 + c3 * y), m2);
}
float hlgOf(float e) {
  e = saturate(e);
  return e <= 1.0 / 12.0 ? sqrt(3.0 * e) : 0.17883277 * log(12.0 * e - 0.28466892) + 0.55991073;
}
float3 signalOf(float3 light) {
  float3 n = light * white;
  float3 c = max(float3(dot(n, float3(0.6274, 0.3293, 0.0433)),
                        dot(n, float3(0.0691, 0.9195, 0.0114)),
                        dot(n, float3(0.0164, 0.0880, 0.8956))), 0.0);
  if (hlg == 0) return float3(pqOf(c.r), pqOf(c.g), pqOf(c.b));
  float yd = clamp(dot(c, float3(0.2627, 0.6780, 0.0593)), 1e-7, 1000.0) / 1000.0;
  float gain = pow(yd, -1.0 / 6.0) / 1000.0;
  return float3(hlgOf(c.r * gain), hlgOf(c.g * gain), hlgOf(c.b * gain));
}
uint p010Of(float code) { return ((uint)clamp(floor(code + 0.5), 0.0, 1023.0)) << 6; }
[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
  if (chroma422 != 0) {
    // 4:2:2: one horizontal pair a thread, chroma the mean of the two.
    uint2 at0 = uint2(id.x * 2, id.y);
    if (at0.x + 1 >= width || at0.y >= height) return;
    float cb2 = 0.0, cr2 = 0.0;
    [unroll] for (uint dx2 = 0; dx2 < 2; ++dx2) {
      uint2 at = at0 + uint2(dx2, 0);
      float3 e = signalOf(src.Load(int3(at, 0)).rgb);
      float luma = dot(e, float3(0.2627, 0.6780, 0.0593));
      yOut[at] = p010Of(64.0 + 876.0 * luma);
      cb2 += e.b - luma;
      cr2 += e.r - luma;
    }
    uvOut[id.xy] = uint2(p010Of(512.0 + 448.0 / 1.8814 * cb2), p010Of(512.0 + 448.0 / 1.4746 * cr2));
    return;
  }
  uint2 base = id.xy * 2;
  if (base.x + 1 >= width || base.y + 1 >= height) return;
  float cb = 0.0, cr = 0.0;
  [unroll] for (uint dy = 0; dy < 2; ++dy) {
    [unroll] for (uint dx = 0; dx < 2; ++dx) {
      uint2 at = base + uint2(dx, dy);
      float3 e = signalOf(src.Load(int3(at, 0)).rgb);
      float luma = dot(e, float3(0.2627, 0.6780, 0.0593));
      yOut[at] = p010Of(64.0 + 876.0 * luma);
      cb += e.b - luma;
      cr += e.r - luma;
    }
  }
  uvOut[id.xy] = uint2(p010Of(512.0 + 224.0 / 1.8814 * cb), p010Of(512.0 + 224.0 / 1.4746 * cr));
}
)";

// D3DCompile's signature, so no d3dcompiler header or import library is
// needed: the DLL ships with Windows and is loaded when first wanted.
using D3DCompileFn = HRESULT(WINAPI*)(LPCVOID, SIZE_T, LPCSTR, const void*, void*, LPCSTR, LPCSTR,
                                     UINT, UINT, ID3DBlob**, ID3DBlob**);

struct HdrP010Readback {
  ID3D11Device* device = nullptr;
  ID3D11DeviceContext* context = nullptr;
  ID3D11ComputeShader* shader = nullptr;
  ID3D11Buffer* params = nullptr;
  ID3D11Texture2D* yTex = nullptr;
  ID3D11Texture2D* uvTex = nullptr;
  ID3D11UnorderedAccessView* yUav = nullptr;
  ID3D11UnorderedAccessView* uvUav = nullptr;
  ID3D11Texture2D* yRing[kEveryFrameRingSize] = {};
  ID3D11Texture2D* uvRing[kEveryFrameRingSize] = {};
  RingOrder order;
  ID3D11ShaderResourceView* srv = nullptr;   // of the last source seen
  ID3D11Texture2D* srvSource = nullptr;
  int width = 0;
  int height = 0;
  bool chroma422 = false;
};

template <typename T> void releaseCom(T*& p) {
  if (p) {
    p->Release();
    p = nullptr;
  }
}

void destroyP010(HdrP010Readback* rb) {
  if (!rb) return;
  for (int i = 0; i < kEveryFrameRingSize; ++i) {
    releaseCom(rb->yRing[i]);
    releaseCom(rb->uvRing[i]);
  }
  releaseCom(rb->srv);
  releaseCom(rb->yUav);
  releaseCom(rb->uvUav);
  releaseCom(rb->yTex);
  releaseCom(rb->uvTex);
  releaseCom(rb->params);
  releaseCom(rb->shader);
  releaseCom(rb->context);
  delete rb;
}

// Compiled once per run, like the scopes' (gpu_scopes.cpp): the bytecode
// does not depend on the device, and compiling at full optimisation every
// time an HDR output started held the frame it started in.
std::vector<char> compileHdrP010Bytecode() {
  std::vector<char> out;
  static HMODULE compiler = LoadLibraryW(L"d3dcompiler_47.dll");
  if (!compiler) return out;
  auto compile = reinterpret_cast<D3DCompileFn>(GetProcAddress(compiler, "D3DCompile"));
  if (!compile) return out;
  ID3DBlob* code = nullptr;
  ID3DBlob* errors = nullptr;
  constexpr UINT kOptimise = 1u << 15;   // D3DCOMPILE_OPTIMIZATION_LEVEL3
  const HRESULT hr = compile(kHdrP010Shader, sizeof(kHdrP010Shader) - 1, "hdr_p010", nullptr, nullptr, "main",
                             "cs_5_0", kOptimise, 0, &code, &errors);
  if (FAILED(hr) || !code) {
    if (errors) {
      std::cerr << "hdr-p010: shader did not compile: "
                << static_cast<const char*>(errors->GetBufferPointer()) << std::endl;
    }
    releaseCom(errors);
    releaseCom(code);
    return out;
  }
  releaseCom(errors);
  const char* bytes = static_cast<const char*>(code->GetBufferPointer());
  out.assign(bytes, bytes + code->GetBufferSize());
  code->Release();
  return out;
}

const std::vector<char>& hdrP010Bytecode() {
  static const std::vector<char>& code = *new std::vector<char>(compileHdrP010Bytecode());   // thread-safe static init
  return code;
}

ID3D11ComputeShader* compileHdrP010Shader(ID3D11Device* device) {
  const std::vector<char>& code = hdrP010Bytecode();
  if (code.empty()) return nullptr;
  ID3D11ComputeShader* shader = nullptr;
  device->CreateComputeShader(code.data(), code.size(), nullptr, &shader);
  return shader;
}

ID3D11Texture2D* makeTexture(ID3D11Device* device, int w, int h, DXGI_FORMAT format, bool staging) {
  D3D11_TEXTURE2D_DESC desc {};
  desc.Width = static_cast<UINT>(w);
  desc.Height = static_cast<UINT>(h);
  desc.MipLevels = 1;
  desc.ArraySize = 1;
  desc.Format = format;
  desc.SampleDesc.Count = 1;
  desc.Usage = staging ? D3D11_USAGE_STAGING : D3D11_USAGE_DEFAULT;
  desc.BindFlags = staging ? 0 : D3D11_BIND_UNORDERED_ACCESS;
  desc.CPUAccessFlags = staging ? D3D11_CPU_ACCESS_READ : 0;
  ID3D11Texture2D* tex = nullptr;
  return SUCCEEDED(device->CreateTexture2D(&desc, nullptr, &tex)) ? tex : nullptr;
}
}  // namespace
#endif

void warmGpuReadbackShaders() {
#ifdef _WIN32
  hdrP010Bytecode();
#endif
}

void* createHdrP010Readback(SDL_Renderer* renderer, int width, int height, bool chroma422, bool everyFrame) {
#ifdef _WIN32
  ID3D11Device* device = rendererDevice(renderer);
  if (!device || width <= 0 || height <= 0 || (width % 2) || (height % 2)) return nullptr;
  auto* rb = new HdrP010Readback();
  rb->device = device;
  device->GetImmediateContext(&rb->context);
  rb->width = width;
  rb->height = height;
  rb->chroma422 = chroma422;
  rb->order = RingOrder(everyFrame);
  const int chromaRows = chroma422 ? height : height / 2;
  rb->shader = compileHdrP010Shader(device);
  D3D11_BUFFER_DESC cb {};
  cb.ByteWidth = 32;
  cb.Usage = D3D11_USAGE_DEFAULT;
  cb.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
  device->CreateBuffer(&cb, nullptr, &rb->params);
  rb->yTex = makeTexture(device, width, height, DXGI_FORMAT_R16_UINT, false);
  rb->uvTex = makeTexture(device, width / 2, chromaRows, DXGI_FORMAT_R16G16_UINT, false);
  bool ok = rb->context && rb->shader && rb->params && rb->yTex && rb->uvTex &&
            SUCCEEDED(device->CreateUnorderedAccessView(rb->yTex, nullptr, &rb->yUav)) &&
            SUCCEEDED(device->CreateUnorderedAccessView(rb->uvTex, nullptr, &rb->uvUav));
  for (int i = 0; ok && i < rb->order.slots; ++i) {
    rb->yRing[i] = makeTexture(device, width, height, DXGI_FORMAT_R16_UINT, true);
    rb->uvRing[i] = makeTexture(device, width / 2, chromaRows, DXGI_FORMAT_R16G16_UINT, true);
    ok = rb->yRing[i] && rb->uvRing[i];
  }
  if (!ok) {
    destroyP010(rb);
    return nullptr;
  }
  return rb;
#else
  (void) renderer;
  (void) width;
  (void) height;
  (void) chroma422;
  (void) everyFrame;
  return nullptr;
#endif
}

void destroyHdrP010Readback(void* handle) {
#ifdef _WIN32
  destroyP010(static_cast<HdrP010Readback*>(handle));
#else
  (void) handle;
#endif
}

#ifdef _WIN32
// The OLDEST, finished frames ago; DO_NOT_WAIT, as in d3d11TakeOldest.
static bool p010TakeOldest(HdrP010Readback* rb, std::uint8_t* out, std::size_t outBytes) {
  const std::size_t lumaBytes = static_cast<std::size_t>(rb->width) * rb->height * 2;
  const int chromaRows = rb->chroma422 ? rb->height : rb->height / 2;
  if (outBytes < lumaBytes + static_cast<std::size_t>(rb->width) * 2 * chromaRows) return false;
  const int oldest = rb->order.oldest();
  D3D11_MAPPED_SUBRESOURCE yMap {};
  D3D11_MAPPED_SUBRESOURCE uvMap {};
  if (FAILED(rb->context->Map(rb->yRing[oldest], 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &yMap)) ||
      !yMap.pData) {
    return false;
  }
  if (FAILED(rb->context->Map(rb->uvRing[oldest], 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &uvMap)) ||
      !uvMap.pData) {
    rb->context->Unmap(rb->yRing[oldest], 0);
    return false;
  }
  // Both planes are `width` 2-byte samples a row (chroma: width/2 pairs).
  const std::size_t rowBytes = static_cast<std::size_t>(rb->width) * 2;
  CopyCrew::get().rows(out, rowBytes, static_cast<const std::uint8_t*>(yMap.pData), yMap.RowPitch, rowBytes, rb->height);
  CopyCrew::get().rows(out + lumaBytes, rowBytes, static_cast<const std::uint8_t*>(uvMap.pData), uvMap.RowPitch, rowBytes,
                       chromaRows);
  rb->context->Unmap(rb->yRing[oldest], 0);
  rb->context->Unmap(rb->uvRing[oldest], 0);
  rb->order.taken();
  return true;
}
#endif

bool hdrP010ReadbackAgain(void* handle, std::uint8_t* out, std::size_t outBytes) {
#ifdef _WIN32
  auto* rb = static_cast<HdrP010Readback*>(handle);
  return rb && out && rb->order.every() && rb->order.due() && p010TakeOldest(rb, out, outBytes);
#else
  (void) handle;
  (void) out;
  (void) outBytes;
  return false;
#endif
}

bool hdrP010ReadbackFrame(void* handle, SDL_Texture* source, float whiteNits, bool hlg,
                          std::uint8_t* out, std::size_t outBytes) {
#ifdef _WIN32
  auto* rb = static_cast<HdrP010Readback*>(handle);
  if (!rb || !source) return false;
  if (rb->order.full()) {
    // The card is late. A recording's ring leaves this frame out and hands over
    // the ones it has; the others write over the oldest.
    if (rb->order.every()) return out && p010TakeOldest(rb, out, outBytes);
    rb->order.taken();
  }
  const int chromaRows = rb->chroma422 ? rb->height : rb->height / 2;
  auto* src = reinterpret_cast<ID3D11Texture2D*>(
    SDL_GetPointerProperty(SDL_GetTextureProperties(source), SDL_PROP_TEXTURE_D3D11_TEXTURE_POINTER, nullptr));
  if (!src) return false;
  if (rb->srvSource != src) {
    releaseCom(rb->srv);
    rb->srvSource = nullptr;
    if (FAILED(rb->device->CreateShaderResourceView(src, nullptr, &rb->srv))) return false;
    rb->srvSource = src;
  }
  // The renderer batches: everything drawn into the compositor must reach the
  // GPU before the shader reads it. And the compositor must not still be the
  // bound render target, or D3D11 nulls the shader's view of it.
  SDL_FlushRenderer(SDL_GetRendererFromTexture(source));
  ID3D11RenderTargetView* savedRtv = nullptr;
  ID3D11DepthStencilView* savedDsv = nullptr;
  rb->context->OMGetRenderTargets(1, &savedRtv, &savedDsv);
  rb->context->OMSetRenderTargets(0, nullptr, nullptr);

  struct {
    float white;
    UINT hlg;
    UINT width;
    UINT height;
    UINT chroma422;
    UINT pad[3];
  } params {whiteNits, hlg ? 1u : 0u, static_cast<UINT>(rb->width), static_cast<UINT>(rb->height),
            rb->chroma422 ? 1u : 0u, {0, 0, 0}};
  rb->context->UpdateSubresource(rb->params, 0, nullptr, &params, 0, 0);
  rb->context->CSSetShader(rb->shader, nullptr, 0);
  rb->context->CSSetConstantBuffers(0, 1, &rb->params);
  rb->context->CSSetShaderResources(0, 1, &rb->srv);
  ID3D11UnorderedAccessView* uavs[2] = {rb->yUav, rb->uvUav};
  rb->context->CSSetUnorderedAccessViews(0, 2, uavs, nullptr);
  rb->context->Dispatch(static_cast<UINT>((rb->width / 2 + 7) / 8), static_cast<UINT>((chromaRows + 7) / 8), 1);
  // Leave the pipeline as the renderer expects it.
  ID3D11ShaderResourceView* noSrv = nullptr;
  ID3D11UnorderedAccessView* noUav[2] = {nullptr, nullptr};
  ID3D11Buffer* noCb = nullptr;
  rb->context->CSSetShaderResources(0, 1, &noSrv);
  rb->context->CSSetUnorderedAccessViews(0, 2, noUav, nullptr);
  rb->context->CSSetConstantBuffers(0, 1, &noCb);
  rb->context->CSSetShader(nullptr, nullptr, 0);
  rb->context->OMSetRenderTargets(savedRtv ? 1 : 0, savedRtv ? &savedRtv : nullptr, savedDsv);
  releaseCom(savedRtv);
  releaseCom(savedDsv);

  rb->context->CopyResource(rb->yRing[rb->order.head], rb->yTex);
  rb->context->CopyResource(rb->uvRing[rb->order.head], rb->uvTex);
  rb->context->Flush();
  rb->order.issued();
  // Ring still filling, or FEED ONLY (no buffer to read into).
  if (!rb->order.due() || !out) return false;
  return p010TakeOldest(rb, out, outBytes);
#else
  (void) handle;
  (void) source;
  (void) whiteNits;
  (void) hlg;
  (void) out;
  (void) outBytes;
  return false;
#endif
}

}  // namespace deckboy::gpu
