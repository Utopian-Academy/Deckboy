// SPDX-License-Identifier: GPL-3.0-or-later
// Optional native GPU lifecycle regression. The actual Deckboy dump smoke is
// in check_isf.py; this smaller harness controls GPU submission and slot state.
#include "engine/gpu_effects.hpp"
#include "engine/isf_audio.hpp"
#include <SDL3/SDL.h>
#include <array>
#include <iostream>
#include <stdexcept>
#include <vector>
using namespace deckboy;
static unsigned pass = 0;
static void require(bool ok, const char* what) {
  if (!ok) throw std::runtime_error(std::string(what) + ": " + SDL_GetError());
}
static void check(bool ok, const char* what) {
  require(ok, what);
  std::cout << "PASS " << ++pass << " " << what << '\n';
}
int main(int argc, char** argv) {
  if (argc != 4) {
    std::cerr << "usage: isf_audio_gpu_check audio_fft.fs audio_fft_import.fs spectrum_prism.fs\n";
    return 2;
  }
  try {
    const auto spectrumShader = isf::loadShader(argv[1]);
    const auto mixedShader = isf::loadShader(argv[2]);
    const auto prism = isf::loadShader(argv[3]);
    for (const auto& s : {spectrumShader, mixedShader, prism}) {
      if (!s->ok()) std::cerr << s->path << ": " << s->problem << '\n';
    }
    check(spectrumShader->ok() && mixedShader->ok() && prism->ok(), "all three actual shaders compile");
    check(spectrumShader->spirv[0] == 0x07230203u &&
          spectrumShader->hlsl.find("Texture2D") != std::string::npos &&
          spectrumShader->msl.find("texture2d") != std::string::npos,
          "actual Vulkan SPIR-V, D3D11 HLSL and Metal MSL generated");
    check(mixedShader->hlsl.find("register(t0)") != std::string::npos &&
          mixedShader->hlsl.find("register(t1)") != std::string::npos &&
          mixedShader->msl.find("[[texture(0)]]") != std::string::npos &&
          mixedShader->msl.find("[[texture(1)]]") != std::string::npos &&
          mixedShader->msl.find("[[texture(2)]]") != std::string::npos,
          "cross-compiled sampled textures precede storage image on native backend layouts");
    isf::SpectrumPcm pcm;
    pcm.frames = isf::kSpectrumFrames; pcm.revision = 1;
    for (std::size_t i = 0; i < pcm.frames; ++i) {
      const double phase = 6.283185307179586 * i / pcm.frames;
      pcm.samples[i*2] = static_cast<std::int16_t>(std::lround(26214.0 * std::sin(32.0 * phase)));
      pcm.samples[i*2+1] = static_cast<std::int16_t>(std::lround(16384.0 * std::sin(352.0 * phase)));
    }
    std::array<std::complex<double>, isf::kSpectrumFrames> scratch;
    auto sound = std::make_shared<isf::SpectrumFrame>();
    sound->serial = 1;
    isf::calculateSpectrum(pcm, *sound, scratch);

    require(SDL_Init(SDL_INIT_VIDEO), "SDL init");
    auto* window = SDL_CreateWindow("Spectrum GPU regression", 64,64,SDL_WINDOW_HIDDEN);
    require(window != nullptr, "window");
    auto* renderer = SDL_CreateRenderer(window, "gpu");
    require(renderer != nullptr, "renderer");
    auto* device = SDL_GetGPURendererDevice(renderer);
    require(device != nullptr, "device");
    auto* g = gpu::createGpuEffects(renderer);
    require(g != nullptr, "effects");
    std::cout << "backend " << gpu::gpuEffectsBackend(g) << '\n';
    constexpr int slot = 0, w = 160, h = 80;
    gpu::SourcePlan p;
    p.kind = gpu::SourcePlan::Isf; p.isfGeneration = 1; p.width = p.srcW = w; p.height = p.srcH = h;
    p.shader = spectrumShader; isf::defaultsFor(*p.shader, p.isfValues);
    p.deskW = 80; p.deskH = 40;
    auto read = [&] {
      std::vector<std::uint8_t> px; int rw=0,rh=0;
      require(SDL_WaitForGPUIdle(device), "gpu completion");
      require(gpu::readGpuEffectsResult(g,slot,px,rw,rh) && rw==w && rh==h, "full read");
      return px;
    };
    auto rgbAt = [](const std::vector<std::uint8_t>& px,int width,int x,int y) {
      const auto offset=(y*width+x)*4;
      return std::array<int,3>{px[offset],px[offset+1],px[offset+2]};
    };
    const std::array<int,3> zero{0,0,0}, still{17,79,203};
    auto render = [&] {
      ++p.moment; require(gpu::runGpuSource(g,slot,p) != nullptr,"GPU render");
      return read();
    };
    auto zeroFrame = render();
    bool black=true;
    for (std::size_t i=0;i<zeroFrame.size();++i) black &= zeroFrame[i] == (i%4==3?255:0);
    check(black,"unavailable PCM actual shader output is opaque black");
    // Drain the desk fence before next dispatch. The actual full/desk texture
    // must agree, not merely the CPU reference.
    std::vector<std::uint8_t> desk; int dw=0,dh=0; std::uint64_t moment=0;
    gpu::readGpuSourceDesk(g,slot,desk,dw,dh,moment);
    p.isfSpectrum=sound;
    const auto full = render();
    const auto left=rgbAt(full,w,15,60), right=rgbAt(full,w,115,20);
    check(left[0]>=203 && right[0]>=127 && left[0]==left[1] && left[1]==left[2] &&
          right[0]==right[1] && right[1]==right[2] &&
          rgbAt(full,w,15,20)==zero && rgbAt(full,w,115,60)==zero,
          "actual shader sampling: correct stereo rows, bins, amplitude and quiet bins");
    require(gpu::readGpuSourceDesk(g,slot,desk,dw,dh,moment),"desk read");
    check(dw==80 && dh==40 && rgbAt(desk,dw,7,30)==left && rgbAt(desk,dw,57,10)==right,
          "same logical spectrum on full and desk compute dispatch");
    p.shader=mixedShader; isf::defaultsFor(*p.shader,p.isfValues);
    auto mixed=render();
    check(rgbAt(mixed,w,15,20)==left && rgbAt(mixed,w,115,20)==zero &&
          rgbAt(mixed,w,80,60)==still,"immutable imported image and mutable FFT never alias");
    p.shader=spectrumShader; isf::defaultsFor(*p.shader,p.isfValues);
    p.deskW=p.deskH=0;
    p.isfSpectrum=sound; render();
    // Deliberate unpaced changing PCM. A pending transfer may retain the
    // last good output, never replace it with an unwritten texture or wait.
    // This is a lifecycle/back-pressure check, not a frame-rate benchmark.
    for (unsigned i=0;i<40;++i) {
      auto next=std::make_shared<isf::SpectrumFrame>(*sound);
      next->serial=i+2;
      next->bins[0][32]=i/40.0f;
      p.isfSpectrum=next;
      ++p.moment;
      require(gpu::runGpuSource(g,slot,p)!=nullptr,"unpaced render or retained valid frame");
    }
    require(SDL_WaitForGPUIdle(device),"backlog completion");
    p.isfSpectrum.reset();
    auto after=render();
    check(after==zeroFrame,"bounded upload recovers latest silence after unpaced queue");
    // Rapidly retire audio GPU uploads without waiting; total active+retired
    // fence tickets are capped even as slots are recycled.
    for (unsigned i=0;i<128;++i) {
      auto next=std::make_shared<isf::SpectrumFrame>(*sound);
      next->serial=100+i;
      p.isfSpectrum=next; ++p.moment; ++p.isfGeneration;
      gpu::runGpuSource(g, 7 + static_cast<int>(i%32), p);
      // Switching away releases the imports without a GPU-idle wait; this
      // exercises the actual asynchronous retired-fence path even on builds
      // that explicitly wait when deleting an entire output slot.
      gpu::SourcePlan switchedOff;
      gpu::runGpuSource(g, 7 + static_cast<int>(i%32), switchedOff);
      const auto stats = gpu::gpuIsfAudioQueueStats(g);
      require(stats.cap == 16 && stats.pending <= stats.cap &&
              stats.retired <= stats.pending && stats.peak <= stats.cap,"device-wide bounded active+retired fence count");
    }
    require(SDL_WaitForGPUIdle(device),"retired queue completion");
    p.isfSpectrum=sound; ++p.isfGeneration;
    check(render()==full,"rapid retire/reuse recovers latest frame without fence exhaustion");
    const auto stats=gpu::gpuIsfAudioQueueStats(g);
    std::cout << "audio upload peak " << stats.peak << "/" << stats.cap << ", pending " << stats.pending
              << ", retired " << stats.retired << '\n';
    check(stats.peak > 0 && stats.peak <= stats.cap && stats.retired == 0 && stats.pending <= 1,
          "actual bounded device fence budget and retirement reclamation");
    p.shader=prism; isf::defaultsFor(*p.shader,p.isfValues); p.isfSpectrum=sound;
    auto visual=render();
    check(visual != zeroFrame,"original Spectrum Prism renders a picture");
    gpu::releaseGpuEffectsSlot(g,slot);
    p.shader=spectrumShader; isf::defaultsFor(*p.shader,p.isfValues); p.isfSpectrum=sound;
    check(render()==full, "release and reuse recreates stereo resources without stale bindings");
    gpu::destroyGpuEffects(g); SDL_DestroyRenderer(renderer); SDL_DestroyWindow(window); SDL_Quit();
    std::cout << pass << " native GPU audioFFT checks passed\n";
  } catch(const std::exception& e) {
    std::cerr << "FAIL " << e.what() << '\n'; return 1;
  }
}
