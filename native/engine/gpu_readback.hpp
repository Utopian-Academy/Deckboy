// gpu_readback.hpp -- asynchronous GPU -> CPU frame readback for egress.
//
// This lives OUTSIDE the decoder on purpose. It used to sit in
// libav_decoder.cpp, whose whole namespace is behind DECKBOY_INPROC_DECODE --
// so a build with in-process decode off did not compile the recording path's
// readback at all and failed with "createStagingReadback: identifier not
// found". Reading a rendered frame back is a RENDERER concern; it has nothing
// to do with how media was decoded.
#ifndef DECKBOY_ENGINE_GPU_READBACK_HPP
#define DECKBOY_ENGINE_GPU_READBACK_HPP

#include <cstddef>
#include <cstdint>

#include "../core/sdl_compat.hpp"

namespace deckboy::gpu {

// How many frames deep the asynchronous readback is. Both implementations use
// the same depth, and callers need it: the frame the writer receives is this
// many behind the one just rendered, so anything measuring "am I keeping up"
// has to allow for it or it will report a healthy pipeline as a fault.
inline constexpr int kAsyncReadbackDepth = 3;

// Asynchronous GPU -> CPU readback, for the recording/egress path.
// SDL_RenderReadPixels blocks the render thread until the GPU drains the copy
// (MEASURED: 11.8ms per 1080 frame, 21-24ms at 4K), which is what capped the
// achievable recording rate. These copy into a staging ring and map the oldest
// entry without waiting, so the CPU never stalls. Two frames of latency.
//
// D3D11 and SDL_GPU (SDL 3.4+, including Metal/Vulkan/D3D12) have asynchronous
// paths. Other renderers return null; callers fall back to SDL_RenderReadPixels.
// halfFloat: the source is RGBA half floats (an HDR output's compositor,
// SDL_PIXELFORMAT_RGBA64_FLOAT), read back 8 bytes a pixel as they are.
// Otherwise BGRA, 4 bytes a pixel.
// everyFrame: for a recording, which wants every picture and in order. The
// ordinary ring gives up a picture the GPU was late with; this one is deeper,
// keeps it, and hands the ones that piled up over through stagingReadbackAgain.
void* createStagingReadback(SDL_Renderer* renderer, int width, int height, bool halfFloat = false,
                            bool everyFrame = false);
void destroyStagingReadback(void* handle);

// False when no frame was ready this tick (ring priming, or the GPU is still
// busy) -- not an error; the caller simply reuses the previous picture.
// Optional acquisition metadata travels with the ring entry. On success,
// sourceAtNs receives the submittedAtNs of the frame actually returned.
// Call right after SDL_RenderPresent on a renderer that has readbacks. On
// SDL's GPU renderer a frame reaches the GPU only at the present, so the
// download stagingReadbackFrame asked for is issued here; elsewhere it does
// nothing. A renderer with no window on a screen is also held here to three
// frames in flight, since SDL holds only the ones that reach a swapchain.
void readbacksAfterPresent(SDL_Renderer* renderer);

bool stagingReadbackFrame(void* handle, SDL_Texture* source,
                          std::uint8_t* out, std::size_t outBytes,
                          int width, int height,
                          std::uint64_t submittedAtNs = 0,
                          std::uint64_t* sourceAtNs = nullptr);

// Call after stagingReadbackFrame, until it says false: the next picture of an
// everyFrame ring that has fallen behind, so its lag goes back to what it was.
// False on any other ring, and as soon as the ring is no longer behind.
bool stagingReadbackAgain(void* handle, std::uint8_t* out, std::size_t outBytes);

// A VIDEO FRAME UP TO SDL'S GPU RENDERER, WITHOUT A NEW BUFFER EACH TIME.
// SDL_UpdateTexture there creates a transfer buffer, maps it, records the
// upload and releases the buffer on every call -- a fresh upload-heap
// allocation per frame on Direct3D 12. MEASURED, 1080p60 on Windows: 1 ms a
// frame on average and 6-14 ms at its worst, 17 times in 30 s, each one a
// missed refresh. These keep one transfer buffer per texture plane, mapped
// with cycle, and submit the upload on a command buffer of their own -- which
// reaches the GPU before the renderer's frame, so they are only for a texture
// uploaded BEFORE it is drawn that frame, as every video upload here is.
// False when the renderer is not SDL's GPU renderer or anything fails; the
// caller then uses SDL_UpdateNVTexture / SDL_UpdateTexture.
// NV12 (bytesPerSample 1) or P010 (2), even width and height.
bool gpuUploadNV(SDL_Renderer* renderer, SDL_Texture* texture,
                 const std::uint8_t* y, int yPitch, const std::uint8_t* uv, int uvPitch,
                 int width, int height, int bytesPerSample);
bool gpuUploadRGBA(SDL_Renderer* renderer, SDL_Texture* texture,
                   const std::uint8_t* pixels, int pitch, int width, int height);

// Lets go of everything above that is kept on a renderer's device (upload
// buffers, the frames a screenless one is held to). Call it just before
// SDL_DestroyRenderer: none of it may outlive the device.
void forgetRenderer(SDL_Renderer* renderer);

// AN HDR OUTPUT'S PICTURE AS P010, MADE ON THE GPU. A compute shader reads the
// float (scRGB, half-float) compositor and writes 10-bit BT.2020 NCL Y'CbCr,
// limited range, 4:2:0, in PQ or HLG -- core/hdr_to_sdr.hpp's
// HdrEncoder::convertHalfToP010, which stays the fallback -- and the result
// comes back through the same kind of staging ring: never waited on, a few
// frames behind, false meaning "nothing new yet". MEASURED on the CPU: 12-19 ms
// a 4K frame on 28 threads held a 4K HLG stream under 50 fps.
// Direct3D 11 only (null elsewhere, and where the shader cannot be compiled);
// width and height even. `out` gets the luma plane then the chroma plane.
// chroma422: chroma at FULL height (4:2:2, each sample the mean of a
// horizontal pair) -- P216's layout, what ST 2110-20 and SDI carry -- instead
// of 4:2:0. `out` is then twice the luma plane's size.
// Compile its shader now, on any thread (the app does at launch, on a worker).
void warmGpuReadbackShaders();
void* createHdrP010Readback(SDL_Renderer* renderer, int width, int height, bool chroma422 = false,
                            bool everyFrame = false);
void destroyHdrP010Readback(void* handle);
bool hdrP010ReadbackFrame(void* handle, SDL_Texture* source, float whiteNits, bool hlg,
                          std::uint8_t* out, std::size_t outBytes);
bool hdrP010ReadbackAgain(void* handle, std::uint8_t* out, std::size_t outBytes);   // as stagingReadbackAgain

}  // namespace deckboy::gpu

#endif  // DECKBOY_ENGINE_GPU_READBACK_HPP
