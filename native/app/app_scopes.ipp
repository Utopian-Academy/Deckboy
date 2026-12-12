// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// app_scopes.ipp -- the picture scopes, measured on the OUTPUT.
//
// WHAT IS MEASURED: the programme output (or the one SOURCE picks), its own
// finished frame at its full raster, through a private 60 Hz capture tap. On an
// HDR output that frame is the SDR copy, with every highlight clipped at
// white, so the scopes read the float compositor instead, as PQ BT.2020
// (readHdrCompositorRaw + a PQ HdrEncoder, the HDR recording's picture), graduated in nits. Not the desk's preview, which is a
// scaled-down copy: a scope fed from that reads wrong numbers, and a camera
// shaded against wrong numbers is wrong on air. Every pixel of the frame is
// counted; only the waveform's horizontal resolution is reduced, which loses
// no level information because each column still accumulates every pixel
// under it.
//
// The analysis is the SDL-free core in core/scopes.hpp. Reusable workers
// analyse vertical strips aligned to waveform columns and chroma pairs.
// The coordinator also builds the trace images off the renderer thread.
// EBU R 103's FILTERED gamut count needs neighbouring rows,
// so it runs separately on the whole frame every two seconds; the raw count is
// exact on every update.
//
// Drawn on scope black with fixed scope colours in every theme: a waveform
// read against a theme's tint is a waveform read wrong.

  enum class MonitorView : int { Program = 0, Scopes = 1, Both = 2 };
  enum ScopePanel : int {
    kScopeWaveform = 0, kScopeParade, kScopeVector, kScopeDiamond, kScopeHistogram, kScopeFalseColour,
    kScopeSound, kScopeAvSync, kScopePanelCount
  };

  struct ScopeImages {
    std::array<std::vector<std::uint8_t>, kScopeDiamond + 1> rgba;
    std::array<int, kScopeDiamond + 1> width{}, height{};
  };
  struct ScopesOutcome {
    std::shared_ptr<const ScopeImages> images;
    std::string outputId;
    Uint64 capturedNs = 0, completedNs = 0;
    std::uint64_t generation = 0;
    std::shared_ptr<const deckboy::core::scopes::Result> result;
    int width = 0, height = 0, output = -1;
    double analysisMs = 0.0, prepareMs = 0.0;
    deckboy::core::scopes::Matrix matrix = deckboy::core::scopes::Matrix::Bt709;
    unsigned sentDepth = 0;  // 0: the R'G'B' frame; 8/10: the Y'CbCr 4:2:2 SDI or ST 2110 sends
    bool sentSdi = false;
    bool hdr = false;        // the float compositor as 16-bit PQ BT.2020
    int hdrWhiteNits = 0;    // where SDR material sits on it
    double peakNits = 0.0;   // the brightest component in the picture
    // FALSE COLOUR: the picture itself, small, each pixel's Y' shown as the
    // band it falls in (falseColourFor). RGBA, ready for a texture; only made
    // while the panel is up (scopesFalseColourWanted_).
    std::shared_ptr<const std::vector<std::uint8_t>> falseColour;
    int falseWidth = 0, falseHeight = 0;
    bool gpu = false;        // binned by the GPU analyser (engine/gpu_scopes)
    double gpuMs = 0.0;      // its submit-to-counts time
  };

  MonitorView monitorView_ = MonitorView::Program;
  int scopesBig_ = -1;           // a panel shown alone, or -1 for all of them
  bool scopesFrozen_ = false;
  bool scopesBt2020_ = false;
  int scopesSource_ = -1;        // -1: the programme; otherwise an output
  bool scopesDrawHdr_ = false;   // the graticule in nits, for the result drawn
  struct ScopeJob {
    ScopesOutcome outcome;
    std::shared_ptr<std::vector<std::uint8_t>> pixels;
    bool halfFloat = false;
    std::shared_ptr<SDL_Surface> raw;
    std::shared_ptr<const deckboy::gpu::GpuScopeCounts> gpuCounts;  // the GPU's counts, not pixels
  };
  std::mutex scopesMutex_;
  std::condition_variable scopesWake_;
  std::thread scopesWorker_, scopesFilterWorker_;
  std::optional<ScopeJob> scopesPending_;
  // TWO STAGES: one thread analyses frame N+1 while the other draws frame N,
  // so the rate is set by the slower stage, not the sum of both.
  std::thread scopesDrawWorker_;
  std::condition_variable scopesDrawWake_;
  std::optional<ScopesOutcome> scopesDrawPending_;   // scopesMutex_
  bool scopesStopping_ = false;
  std::atomic<bool> scopesFilterBusy_ {false};
  std::atomic<std::uint64_t> scopesGeneration_ {1};
  ScopesOutcome scopesLatest_;                         // scopesMutex_
  std::uint64_t scopesSerial_ = 0;                     // scopesMutex_
  std::deque<Uint64> scopesUpdateTimes_;                // completion times, scopesMutex_
  deckboy::core::scopes::GamutCounts scopesFiltered_;  // scopesMutex_
  bool scopesFilteredValid_ = false;                   // scopesMutex_
  Uint64 scopesFilteredAtNs_ = 0;
  std::uint64_t scopesDrawnSerial_ = 0;
  Uint64 scopesLastFilterMs_ = 0;
  Uint64 scopesLastWireCaptureNs_ = 0;
  double scopesCaptureMs_ = 0, scopesUploadMs_ = 0;
  // ONE ANALYSIS PER NEW PICTURE (James, 2026-10-21: "the scopes should
  // reflect the refresh rate and fps of the source material"). Main thread.
  std::uint64_t scopesLastFingerprint_ = 0;  // the last picture sent for analysis
  std::deque<Uint64> scopesPictureTimes_;    // when the scoped picture changed
  double scopesOutputHz_ = 0;                // the scoped output's present rate
  Uint64 scopesConfirmedNs_ = 0;             // last time the picture was seen unchanged
  // SMOOTH AT 4K (James, 2026-10-21: "massive performance issues ... on my 4k
  // monitor"). Measured: reading back and fingerprinting EVERY presented 4K
  // frame cost the render thread 5.6 ms a frame, and the analyser kept ~11
  // cores busy. Now a frame is read back only when the analyser can take it,
  // an unchanged picture is re-checked 4 times a second rather than 60, and
  // the analyser has a fixed share of the machine.
  Uint64 scopesNextProbeNs_ = 0;             // main thread: earliest next look at a still picture
  // WHICH PRESENTS CAN HOLD A NEW PICTURE (audit 2026-10-22, #5). A 25 fps clip
  // on a 60 Hz output presents each frame two or three times; the first repeat
  // used to read as "still" and hold the scopes off for 250 ms, so they measured
  // 64 of 250 pictures. The engines count the frames they display: a change in
  // that count is a new source picture, found without reading anything back.
  std::uint64_t scopesLastSourceKey_ = 0;
  bool scopesPictureAnimating_ = false;      // changing with no new source frame
  std::atomic<bool> scopesAnalysing_ {false};
  std::atomic<bool> scopesDrawing_ {false};
  std::string scopesCaptureKey_;
  SDL_Renderer* scopesCaptureRenderer_ = nullptr;
  SDL_Texture* scopesCaptureTexture_ = nullptr;
  void* scopesReadback_ = nullptr;
  bool scopesReadbackUnavailable_ = false;
  // THE GPU ANALYSER (engine/gpu_scopes; James, 2026-10-31: "lets do the real
  // fix"). Where the output renderer has one, the 8-bit frame is binned on
  // the GPU where it already is and only the counts come back, so a 4K60
  // output is measured on every new picture: no frame readback, and the CPU
  // only unpacks. The 4:2:2 wire and the HDR signal still go to the CPU.
  // Main thread, like the capture.
  void* scopesGpu_ = nullptr;
  bool scopesGpuUnavailable_ = false;
  struct ScopesGpuSubmission { bool explained = false; std::uint64_t generation = 0; };
  std::deque<ScopesGpuSubmission> scopesGpuSubmitted_;   // in flight, oldest first
  int scopesReadbackMisses_ = 0;
  std::vector<std::shared_ptr<std::vector<std::uint8_t>>> scopesBuffers_;
  SDL_Texture* scopeTex_[kScopeDiamond + 1] {};
  std::uint64_t scopeTexSerial_[kScopeDiamond + 1] {};
  int scopeTexW_[kScopeDiamond + 1] {};
  int scopeTexH_[kScopeDiamond + 1] {};
  SDL_Rect scopesViewBtnRect_ {};
  SDL_Rect scopesFreezeBtnRect_ {};
  SDL_Rect scopesSourceBtnRect_ {};
  SDL_Rect scopesPanelRects_[kScopePanelCount] {};
  SDL_Rect scopesFalseBtnRect_ {};
  SDL_Texture* falseColourTex_ = nullptr;
  int falseColourTexW_ = 0, falseColourTexH_ = 0;
  std::atomic<bool> scopesFalseColourWanted_ {false};
  // SOUND (drawSoundPanel). The focused playlist's tap queues every sample
  // here, on its audio thread, while the panel is up; the desk drains it.
  SDL_Rect scopesSoundBtnRect_ {};
  SDL_Rect scopesSoundResetBtnRect_ {};
  std::atomic<bool> soundScopeWanted_ {false};
  std::mutex soundScopeMutex_;
  std::vector<std::int16_t> soundScopeFifo_;
  int soundScopeDeck_ = -1;                     // whose sound the readings are
  std::vector<std::int16_t> soundScopeRecent_;  // the last 8192 frames, oldest first
  std::unique_ptr<deckboy::audiofx::ProgramLoudnessMeter> soundScopeMeter_;  // 256 KB, so made on open
  Uint64 soundScopeSinceMs_ = 0, soundScopeFedAtMs_ = 0, soundScopeLastMs_ = 0;
  Uint64 soundScopeSpectrumAtMs_ = 0;
  double soundScopeCorrelation_ = 0.0, soundScopeGonioPeak_ = 0.0;
  std::array<double, deckboy::audiofx::kThirdOctaveBands> soundScopeBands_ {}, soundScopeBandPeaks_ {};
  std::array<Uint64, deckboy::audiofx::kThirdOctaveBands> soundScopeBandPeakAtMs_ {};
  // The SPECTROGRAM view of the spectrum panel (drawSoundSpectrogram). The
  // analysis (core/audio_effects.hpp) runs on the desk thread, only while the
  // panel is open AND this view is chosen; the picture is a ring of columns in
  // one streaming texture, and each new column is written alone.
  bool soundSpectrogram_ = false;
  SDL_Rect scopesSoundViewBtnRect_ {};
  SDL_Texture* spectrogramTex_ = nullptr;
  std::unique_ptr<deckboy::audiofx::SpectrogramAnalyser> spectrogramAnalyser_;
  int spectrogramHead_ = 0;                       // the column written next (also the oldest)
  std::uint64_t spectrogramColumns_ = 0;          // written since the last reset
  std::array<float, deckboy::audiofx::kSpectrogramRows> spectrogramNewest_ {};

  static const char* scopePanelName(int panel) {
    switch (panel) {
      case kScopeWaveform: return "waveform";
      case kScopeParade: return "parade";
      case kScopeVector: return "vector";
      case kScopeDiamond: return "diamond";
      case kScopeHistogram: return "histogram";
      case kScopeFalseColour: return "falsecolour";
      case kScopeSound: return "sound";
      case kScopeAvSync: return "avsync";
      default: return "";
    }
  }

  static const char* monitorViewName(MonitorView view) {
    return view == MonitorView::Scopes ? "SCOPES" : view == MonitorView::Both ? "BOTH" : "PROGRAM";
  }

  // The programme -- the output the audience sees -- unless SOURCE picked one.
  // NEVER an output that shows the scopes: with one output set to SCOPES the
  // programme fallback chose that very output, and the scopes measured a
  // picture of themselves (review of scopes-1113, 2026-11-14). -1 when every
  // output shows the scopes.
  bool outputShowsScopes(int index) const {
    return index >= 0 && index < static_cast<int>(project_.outputs.size()) &&
           normalizeOutputType(project_.outputs[static_cast<std::size_t>(index)].outputType) == "scopes";
  }
  int scopesOutputIndex() const {
    const int count = static_cast<int>(project_.outputs.size());
    if (scopesSource_ >= 0 && scopesSource_ < count && !outputShowsScopes(scopesSource_)) return scopesSource_;
    const int programme = primaryProgrammeOutputIndex(-1);
    if (programme >= 0 && !outputShowsScopes(programme)) return programme;
    for (int i = 0; i < count; ++i) {
      if (!outputShowsScopes(i)) return i;
    }
    return count > 0 ? -1 : 0;
  }

  std::string scopesSourceLabel() const {
    return scopesSource_ < 0 || scopesSource_ >= static_cast<int>(project_.outputs.size())
      ? std::string("PROGRAMME") : "OUTPUT " + std::to_string(scopesSource_ + 1);
  }

  void cycleScopesSource() {
    const int count = static_cast<int>(project_.outputs.size());
    // PROGRAMME, then each output that is not itself showing the scopes.
    int next = scopesSource_;
    do {
      next = next < 0 ? (count > 0 ? 0 : -1) : next + 1 >= count ? -1 : next + 1;
    } while (next >= 0 && outputShowsScopes(next));
    scopesSource_ = next;
    releaseScopesCapture();
    triggerToast("scopes: " + scopesSourceLabel() + " (" + outputLabel(scopesOutputIndex()) + ")");
  }

  // The output render loop asks this before the independent scopes capture.
  bool scopesWatching(int outputIndex) const {
    return (monitorView_ != MonitorView::Program || scopesShownOnOutput() ||
            (project_.multiviewMode == 1 && multiviewHasScopesWindow())) && scopesBig_ != kScopeSound &&
           scopesBig_ != kScopeAvSync &&
           !scopesFrozen_ && outputIndex == scopesOutputIndex();
  }

  // A multiview window set to the scopes, on the desk's MULTI monitor or in
  // the arrangement an output carries.
  bool multiviewHasScopesWindow() const {
    for (const MultiviewTile& tile : project_.multiviewTiles) {
      if (multiviewTileIsScopes(tile)) return true;
    }
    return false;
  }

  // An output set to show SCOPES, or a stream that carries one, is armed. Its
  // picture is the scopes, so the analyser has to run for it even when the
  // desk's monitor shows the programme.
  bool scopesShownOnOutput() const {
    const auto draws = [&](const OutputTarget& out) {
      const std::string type = normalizeOutputType(out.outputType);
      return type == "scopes" || (type == "multiview" && multiviewHasScopesWindow());
    };
    for (const OutputTarget& out : project_.outputs) {
      if (!out.enabled) continue;
      if (draws(out)) return true;
      if (normalizeOutputType(out.outputType) == "stream" && out.mirrorSourceOutputIndex >= 0 &&
          out.mirrorSourceOutputIndex < static_cast<int>(project_.outputs.size()) &&
          draws(project_.outputs[static_cast<std::size_t>(out.mirrorSourceOutputIndex)])) {
        return true;
      }
    }
    return false;
  }

  static deckboy::core::scopes::Options scopesOptions(int width, bool bt2020) {
    deckboy::core::scopes::Options options;
    options.matrix = bt2020 ? deckboy::core::scopes::Matrix::Bt2020Ncl
                            : deckboy::core::scopes::Matrix::Bt709;
    options.columns = static_cast<std::size_t>(std::clamp(width, 1, 960));
    options.levelBins = 256;
    options.vectorBins = 256;
    options.histogramBins = 256;
    options.gamutBitDepth = 10;
    options.gamutFilter = deckboy::core::scopes::GamutFilter::None;
    return options;
  }

  // The signal an output actually sends. SDI and ST 2110 carry the frame as
  // BT.709 Y'CbCr 4:2:2, where a saturated edge can leave gamut; the 8-bit
  // R'G'B' frame every other route sends cannot. Asked of the OPEN sender, at
  // the depth it opened (DeckLink drops to 8-bit when the card has no 10):
  // a switch that is on with no card behind it sends nothing. SDI first.
  unsigned scopesSentDepth(int outputIndex, bool* sdi = nullptr) const {
    if (sdi) *sdi = false;
    if (outputIndex < 0 || outputIndex >= static_cast<int>(outputRuntimes_.size())) return 0;
    const OutputRuntime& rt = outputRuntimes_[static_cast<std::size_t>(outputIndex)];
#if defined(DECKBOY_HAS_DECKLINK)
    if (rt.deckLinkOutput && rt.deckLinkOutput->isInitialized()) {
      if (sdi) *sdi = true;
      return rt.deckLinkOutput->isTenBit() ? 10u : 8u;
    }
#endif
    if (rt.st2110Sender && rt.st2110Sender->isOpen()) {
      return rt.st2110Sender->config().sampling == deckboy::platform::video::St2110Sampling::YCbCr422_10bit
        ? 10u : 8u;
    }
    return 0;
  }

  // An HDR output with nothing sending SDI or ST 2110 from it: its picture is
  // the float compositor, and the scopes read that.
  bool scopesReadsHdr(int outputIndex, const OutputRuntime& runtime) const {
    return runtime.hdr && runtime.compositorTexture && runtime.outputRenderer &&
           scopesSentDepth(outputIndex) == 0;
  }

#include "app_scopes_pipeline.ipp"

  // Density -> an RGBA texture. Brightness follows log(count) so a single
  // pixel's trace is visible next to a flat field of millions.
  static void uploadScopeDensity(int slot, const deckboy::core::scopes::Density& density, int columns,
                          int xOffset, int textureW, int textureH, bool flipY, SDL_Color tint,
                          std::vector<std::uint8_t>& rgba) {
    std::uint64_t peak = 1;
    for (const auto count : density.bins) peak = std::max(peak, count);
    const double scale = 1.0 / std::log1p(static_cast<double>(peak));
    // Many cells have the same population. Cache the exact display colour,
    // not an approximation to log/pow, with bounded storage even at 8K.
    std::array<std::array<std::uint8_t, 4>, 4096> colours{};
    const auto colour = [&](std::uint64_t count) {
      const double level = count ? std::pow(std::log1p(static_cast<double>(count)) * scale, 0.55) : 0.0;
      const double lift = count ? 0.18 + 0.82 * level : 0.0;
      return std::array<std::uint8_t, 4>{
        static_cast<std::uint8_t>(std::min(255.0, tint.r * lift)),
        static_cast<std::uint8_t>(std::min(255.0, tint.g * lift)),
        static_cast<std::uint8_t>(std::min(255.0, tint.b * lift)), 255};
    };
    const int rows = static_cast<int>(density.height);
    for (int row = 0; row < rows; ++row) {
      const int y = flipY ? (rows - 1 - row) : row;
      for (int x = 0; x < columns; ++x) {
        const std::uint64_t count = density.bins[static_cast<std::size_t>(row) * density.width + x];
        std::array<std::uint8_t, 4> pixel;
        if (count < colours.size()) {
          auto& cached = colours[static_cast<std::size_t>(count)];
          if (!cached[3]) cached = colour(count);
          pixel = cached;
        } else {
          pixel = colour(count);
        }
        std::memcpy(&rgba[(static_cast<std::size_t>(y) * textureW + x + xOffset) * 4],
                    pixel.data(), pixel.size());
      }
    }
    (void)textureH;
    (void)slot;
  }

  void ensureScopeTexture(int slot, int width, int height) {
    if (scopeTex_[slot] && scopeTexW_[slot] == width && scopeTexH_[slot] == height) return;
    if (scopeTex_[slot]) SDL_DestroyTexture(scopeTex_[slot]);
    scopeTex_[slot] = deckboyCreateTexture(controlRenderer_, SDL_PIXELFORMAT_RGBA32,
                                           SDL_TEXTUREACCESS_STATIC, width, height);
    if (scopeTex_[slot]) SDL_SetTextureScaleMode(scopeTex_[slot], SDL_SCALEMODE_LINEAR);
    scopeTexW_[slot] = width;
    scopeTexH_[slot] = height;
  }

  static std::shared_ptr<const ScopeImages> buildScopeImages(
      const std::shared_ptr<const deckboy::core::scopes::Result>& result) {
    auto images = std::make_shared<ScopeImages>();
    // Colour lookup makes these memory copies cheap enough for the existing
    // draw worker; no per-picture thread creation competes with playback.
    std::function<void()> tasks[4];
    const auto keep = [&](int slot, int w, int h, std::vector<std::uint8_t>& pixels) {
      images->width[slot] = w;
      images->height[slot] = h;
      images->rgba[slot].swap(pixels);
    };
    const SDL_Color trace {150, 255, 150, 255};
    tasks[0] = [&] {  // luma waveform
      std::vector<std::uint8_t> rgba;
      const auto& d = result->lumaWaveform();
      const int w = static_cast<int>(d.width), h = static_cast<int>(d.height);
      rgba.assign(static_cast<std::size_t>(w) * h * 4, 0);
      uploadScopeDensity(kScopeWaveform, d, w, 0, w, h, true, trace, rgba);
      keep(kScopeWaveform, w, h, rgba);
    };
    tasks[1] = [&] {  // RGB parade, three side by side
      std::vector<std::uint8_t> rgba;
      const int w = static_cast<int>(result->rgbParade[0].width);
      const int h = static_cast<int>(result->rgbParade[0].height);
      rgba.assign(static_cast<std::size_t>(w) * 3 * h * 4, 0);
      const SDL_Color tints[3] {{255, 110, 110, 255}, {120, 255, 120, 255}, {120, 160, 255, 255}};
      for (int c = 0; c < 3; ++c) {
        uploadScopeDensity(kScopeParade, result->rgbParade[c], w, c * w, w * 3, h, true, tints[c], rgba);
      }
      keep(kScopeParade, w * 3, h, rgba);
    };
    tasks[2] = [&] {  // vectorscope, Cr up
      std::vector<std::uint8_t> rgba;
      const auto& d = result->vectorscope;
      const int w = static_cast<int>(d.width), h = static_cast<int>(d.height);
      rgba.assign(static_cast<std::size_t>(w) * h * 4, 0);
      uploadScopeDensity(kScopeVector, d, w, 0, w, h, true, trace, rgba);
      keep(kScopeVector, w, h, rgba);
    };
    tasks[3] = [&] {  // diamond: upper half B/G with white at the top, lower
      // half R/G with white at the bottom, the two meeting at black in the middle
      std::vector<std::uint8_t> rgba;
      const auto& up = result->diamond[0];
      const auto& low = result->diamond[1];
      const int w = static_cast<int>(up.width), h = static_cast<int>(up.height);
      rgba.assign(static_cast<std::size_t>(w) * h * 2 * 4, 0);
      std::vector<std::uint8_t> half(static_cast<std::size_t>(w) * h * 4, 0);
      uploadScopeDensity(kScopeDiamond, up, w, 0, w, h, true, trace, half);
      std::copy(half.begin(), half.end(), rgba.begin());
      std::fill(half.begin(), half.end(), 0);
      uploadScopeDensity(kScopeDiamond, low, w, 0, w, h, false, trace, half);
      std::copy(half.begin(), half.end(), rgba.begin() + static_cast<std::ptrdiff_t>(half.size()));
      keep(kScopeDiamond, w, h * 2, rgba);
    };
    for (auto& task : tasks) task();
    return images;
  }

  // ── FALSE COLOUR ─────────────────────────────────────────────────────────
  //
  // The exposure check a camera monitor has: the picture in grey, with the
  // levels that matter painted over it (the roadmap's "false colour on the
  // picture scopes"). ARRI's Rec 709 bands, the ones a camera operator
  // already reads, on the frame's full-range Y' (BT.709 weights) in percent
  // of white: 0-2.5 purple (crushed), 2.5-4 blue (just above black), 38-42
  // green (18% grey), 52-56 pink (a stop over: skin), 97-99 yellow (nearly
  // clipped), 99 and up red (clipped). Everything else is its own grey,
  // darkened a touch so the bands stand off it.
  static SDL_Color falseColourFor(double percent) {
    if (percent < 2.5) return {128, 0, 160, 255};
    if (percent < 4.0) return {40, 80, 255, 255};
    if (percent >= 38.0 && percent < 42.0) return {0, 200, 60, 255};
    if (percent >= 52.0 && percent < 56.0) return {255, 120, 190, 255};
    if (percent >= 99.0) return {235, 20, 20, 255};
    if (percent >= 97.0) return {255, 225, 0, 255};
    const auto grey = static_cast<std::uint8_t>(std::lround(std::clamp(percent, 0.0, 100.0) * 2.55 * 0.85));
    return {grey, grey, grey, 255};
  }

  // The BGRA capture, nearest-sampled down to a picture to read levels off.
  static std::shared_ptr<const std::vector<std::uint8_t>> buildFalseColour(
      const std::vector<std::uint8_t>& bgra, int width, int height, int& outWidth, int& outHeight) {
    outWidth = std::max(1, std::min(width, 480));
    outHeight = std::max(1, static_cast<int>(std::lround(
                              static_cast<double>(height) * outWidth / std::max(1, width))));
    auto rgba = std::make_shared<std::vector<std::uint8_t>>(
      static_cast<std::size_t>(outWidth) * outHeight * 4, 0);
    if (width <= 0 || height <= 0 || bgra.size() < static_cast<std::size_t>(width) * height * 4) {
      return rgba;
    }
    for (int y = 0; y < outHeight; ++y) {
      const int sy = std::min(height - 1, y * height / outHeight);
      for (int x = 0; x < outWidth; ++x) {
        const int sx = std::min(width - 1, x * width / outWidth);
        const std::uint8_t* px = &bgra[(static_cast<std::size_t>(sy) * width + sx) * 4];
        const double luma = 0.2126 * px[2] + 0.7152 * px[1] + 0.0722 * px[0];
        const SDL_Color c = falseColourFor(luma / 2.55);
        std::uint8_t* out = &(*rgba)[(static_cast<std::size_t>(y) * outWidth + x) * 4];
        out[0] = c.r;
        out[1] = c.g;
        out[2] = c.b;
        out[3] = 255;
      }
    }
    return rgba;
  }

  static unsigned scopeTextureMask(MonitorView view, int panel) {
    if (view == MonitorView::Program) return 0;
    if (panel >= 0) return panel <= kScopeDiamond ? 1u << panel : 0;
    return view == MonitorView::Both ? (1u << kScopeWaveform) | (1u << kScopeVector) : 15u;
  }

  // Only visible textures are uploaded. Each remembers its own serial so a
  // panel opened on a frozen/still picture receives the cached image too.
  std::shared_ptr<const deckboy::core::scopes::Result> refreshScopeTextures(ScopesOutcome& outcome) {
    std::uint64_t serial;
    { std::lock_guard lock(scopesMutex_); outcome = scopesLatest_; serial = scopesSerial_; }
    if (outcome.images) {
      const auto started = SDL_GetTicksNS();
      bool uploaded = false;
      const unsigned visible = scopeTextureMask(monitorView_, scopesBig_);
      for (int slot = 0; slot <= kScopeDiamond; ++slot) {
        if (!(visible & (1u << slot)) || (scopeTex_[slot] && scopeTexSerial_[slot] == serial)) continue;
        const int w = outcome.images->width[slot], h = outcome.images->height[slot];
        ensureScopeTexture(slot, w, h);
        if (scopeTex_[slot] && SDL_UpdateTexture(scopeTex_[slot], nullptr,
            outcome.images->rgba[slot].data(), w * 4)) {
          scopeTexSerial_[slot] = serial;
          uploaded = true;
        }
      }
      if (scopesBig_ == kScopeFalseColour && serial != scopesDrawnSerial_ &&
          outcome.falseColour && outcome.falseWidth > 0) {
        if (!falseColourTex_ || falseColourTexW_ != outcome.falseWidth ||
            falseColourTexH_ != outcome.falseHeight) {
          if (falseColourTex_) SDL_DestroyTexture(falseColourTex_);
          falseColourTex_ = deckboyCreateTexture(controlRenderer_, SDL_PIXELFORMAT_RGBA32,
                                                 SDL_TEXTUREACCESS_STATIC, outcome.falseWidth,
                                                 outcome.falseHeight);
          falseColourTexW_ = outcome.falseWidth;
          falseColourTexH_ = outcome.falseHeight;
        }
        if (falseColourTex_ && SDL_UpdateTexture(falseColourTex_, nullptr, outcome.falseColour->data(),
                                                outcome.falseWidth * 4)) {
          scopesDrawnSerial_ = serial;
          uploaded = true;
        }
      }
      if (uploaded) scopesUploadMs_ = (SDL_GetTicksNS() - started) / 1000000.0;
    }
    return outcome.result;
  }

  // ── Drawing ────────────────────────────────────────────────────────────────

  static constexpr SDL_Color kScopeBlack {8, 10, 8, 255};
  static constexpr SDL_Color kScopeGrat {150, 140, 96, 150};
  static constexpr SDL_Color kScopeLabel {205, 195, 150, 255};
  static constexpr SDL_Color kScopeAlarm {255, 90, 70, 255};

  void scopeLine(int x1, int y1, int x2, int y2, SDL_Color color) {
    SDL_SetRenderDrawBlendMode(controlRenderer_, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(controlRenderer_, color.r, color.g, color.b, color.a);
    SDL_RenderLine(controlRenderer_, static_cast<float>(x1), static_cast<float>(y1),
                   static_cast<float>(x2), static_cast<float>(y2));
  }

  void scopeDashed(int x1, int y1, int x2, int y2, SDL_Color color) {
    const double length = std::hypot(x2 - x1, y2 - y1);
    const int dashes = std::max(1, static_cast<int>(length / uiScaled(6)));
    for (int i = 0; i < dashes; i += 2) {
      const double a = static_cast<double>(i) / dashes, b = std::min(1.0, (i + 1.0) / dashes);
      scopeLine(static_cast<int>(x1 + (x2 - x1) * a), static_cast<int>(y1 + (y2 - y1) * a),
                static_cast<int>(x1 + (x2 - x1) * b), static_cast<int>(y1 + (y2 - y1) * b), color);
    }
  }

  void scopeText(int x, int y, const std::string& text, SDL_Color color, bool right = false) {
    TTF_Font* font = fontSmall_;
    int w = 0;
    if (font) textSizeShown(font, text.c_str(), text.size(), &w, nullptr);
    const int h = textLineHeight(font);
    drawTextSafe(controlRenderer_, font, SDL_Rect {right ? x - w - uiScaled(4) : x, y - h / 2, w + uiScaled(8), h},
                 text, color);
  }

  // A panel: black field, a title, and the plot rect inside its margins.
  SDL_Rect scopePanel(const SDL_Rect& rect, const char* title, int panel, int leftMargin, int rightMargin) {
    scopesPanelRects_[panel] = rect;
    Primitives::fillRect(controlRenderer_, rect, kScopeBlack);
    Primitives::strokeRect(controlRenderer_, rect, SDL_Color {60, 70, 60, 255});
    const int titleH = textLineHeight(fontSmall_);
    scopeText(rect.x + uiScaled(6), rect.y + titleH / 2 + uiScaled(2), title, kScopeLabel);
    return SDL_Rect {rect.x + leftMargin, rect.y + titleH + uiScaled(6),
                     std::max(1, rect.w - leftMargin - rightMargin),
                     std::max(1, rect.h - titleH - uiScaled(12))};
  }

  void drawScopeTexture(int slot, const SDL_Rect& plot) {
    if (!scopeTex_[slot]) return;
    if (slot == kScopeVector || slot == kScopeDiamond) {
      // A flat colour lands in ONE bin; drawn once it is a pinpoint. Four
      // offset copies make it a dot without moving where it is.
      SDL_SetTextureBlendMode(scopeTex_[slot], SDL_BLENDMODE_ADD);
      for (int d = 0; d < 4; ++d) {
        const float dx = (d % 2) ? 1.0f : -1.0f, dy = (d / 2) ? 1.0f : -1.0f;
        const SDL_FRect spot {plot.x + dx, plot.y + dy, static_cast<float>(plot.w), static_cast<float>(plot.h)};
        SDL_RenderTexture(controlRenderer_, scopeTex_[slot], nullptr, &spot);
      }
    }
    const SDL_FRect dst {static_cast<float>(plot.x), static_cast<float>(plot.y),
                         static_cast<float>(plot.w), static_cast<float>(plot.h)};
    SDL_SetTextureBlendMode(scopeTex_[slot], SDL_BLENDMODE_ADD);
    SDL_RenderTexture(controlRenderer_, scopeTex_[slot], nullptr, &dst);
  }

  // Levels graticule shared by the waveform and each parade column: % on the
  // left, mV on the right, and the EBU R 103 preferred limits dashed.
  void drawLevelGraticule(const SDL_Rect& plot, bool labels, bool millivolts = true) {
    if (scopesDrawHdr_) {
      drawNitsGraticule(plot, labels, millivolts);
      return;
    }
    for (int pct = 0; pct <= 100; pct += 10) {
      const int y = plot.y + plot.h - static_cast<int>(std::lround(plot.h * pct / 100.0));
      const bool major = pct % 25 == 0 || pct == 100;
      scopeLine(plot.x, y, plot.x + plot.w, y, major ? kScopeGrat : SDL_Color {150, 140, 96, 70});
      if (labels && (pct % 25 == 0)) {
        scopeText(plot.x, y, std::to_string(pct), kScopeLabel, true);
        if (millivolts) scopeText(plot.x + plot.w + uiScaled(2), y, std::to_string(pct * 7), kScopeLabel);
      }
    }
  }

  // The HDR graticule: PQ is absolute, so each line IS a brightness. Nits on
  // the left, the PQ signal in % on the right, and SDR white dashed where SDR
  // material sits (Settings' "SDR material at", 203 by default).
  void drawNitsGraticule(const SDL_Rect& plot, bool labels, bool pqPercent) {
    namespace s = deckboy::core::scopes;
    const auto yAt = [&](double nits) {
      return plot.y + plot.h - static_cast<int>(std::lround(plot.h * s::nitsToPq(nits)));
    };
    struct NitsLine { double nits; const char* label; };
    static constexpr NitsLine kLines[] = {
      {0.0, "0"}, {1.0, "1"}, {10.0, "10"}, {100.0, "100"}, {1000.0, "1k"}, {4000.0, "4k"}, {10000.0, "10k"}};
    for (const auto& line : kLines) {
      const int y = yAt(line.nits);
      scopeLine(plot.x, y, plot.x + plot.w, y, kScopeGrat);
      if (labels) scopeText(plot.x, y, line.label, kScopeLabel, true);
      if (labels && pqPercent) {
        scopeText(plot.x + plot.w + uiScaled(2), y,
                  std::to_string(static_cast<int>(std::lround(100.0 * s::nitsToPq(line.nits)))), kScopeLabel);
      }
    }
    for (const double nits : {400.0, 600.0, 2000.0}) {
      const int y = yAt(nits);
      scopeLine(plot.x, y, plot.x + plot.w, y, SDL_Color {150, 140, 96, 70});
    }
    const int white = yAt(static_cast<double>(std::clamp(project_.hdrSdrWhiteNits, 80, 500)));
    scopeDashed(plot.x, white, plot.x + plot.w, white, SDL_Color {120, 200, 255, 220});
    if (labels) {
      scopeText(plot.x + uiScaled(2), white - textLineHeight(fontSmall_) / 2, "SDR",
                SDL_Color {120, 200, 255, 255});
    }
  }

  void drawWaveformPanel(const SDL_Rect& rect) {
    const SDL_Rect plot = scopePanel(rect, scopesDrawHdr_ ? "WAVEFORM Y'  nits  |  PQ %" : "WAVEFORM Y'  %  |  mV",
                                     kScopeWaveform, uiScaled(30), uiScaled(34));
    drawScopeTexture(kScopeWaveform, plot);
    drawLevelGraticule(plot, true);
  }

  void drawParadePanel(const SDL_Rect& rect) {
    const SDL_Rect plot = scopePanel(rect, "RGB PARADE", kScopeParade, uiScaled(30), uiScaled(6));
    drawScopeTexture(kScopeParade, plot);
    const int third = plot.w / 3;
    for (int c = 0; c < 3; ++c) {
      SDL_Rect column {plot.x + c * third, plot.y, third, plot.h};
      drawLevelGraticule(column, c == 0, false);
      if (c > 0) scopeLine(column.x, plot.y, column.x, plot.y + plot.h, kScopeGrat);
    }
  }

  void drawVectorPanel(const SDL_Rect& rect, deckboy::core::scopes::Matrix matrix) {
    namespace s = deckboy::core::scopes;
    SDL_Rect plot = scopePanel(rect, "VECTOR  75% []  100% +", kScopeVector, uiScaled(6), uiScaled(6));
    const int side = std::min(plot.w, plot.h);
    plot = SDL_Rect {plot.x + (plot.w - side) / 2, plot.y + (plot.h - side) / 2, side, side};
    drawScopeTexture(kScopeVector, plot);
    const double cx = plot.x + side / 2.0, cy = plot.y + side / 2.0;
    auto at = [&](double cb, double cr) {  // chroma -0.5..0.5 fills the square
      return SDL_Point {static_cast<int>(std::lround(cx + cb * side)),
                        static_cast<int>(std::lround(cy - cr * side))};
    };
    for (int i = 0; i < 72; ++i) {  // the 100% saturation circle
      const double a0 = i * 2 * 3.14159265358979 / 72, a1 = (i + 1) * 2 * 3.14159265358979 / 72;
      const SDL_Point p0 = at(0.5 * std::cos(a0), 0.5 * std::sin(a0));
      const SDL_Point p1 = at(0.5 * std::cos(a1), 0.5 * std::sin(a1));
      scopeLine(p0.x, p0.y, p1.x, p1.y, SDL_Color {150, 140, 96, 90});
    }
    scopeLine(plot.x, static_cast<int>(cy), plot.x + side, static_cast<int>(cy), SDL_Color {150, 140, 96, 90});
    scopeLine(static_cast<int>(cx), plot.y, static_cast<int>(cx), plot.y + side, SDL_Color {150, 140, 96, 90});
    const int box = std::max(4, side / 28);
    for (const auto& target : s::vectorTargets(matrix, s::TargetLevel::Percent75)) {
      const SDL_Point p = at(target.point.cb, target.point.cr);
      Primitives::strokeRect(controlRenderer_, SDL_Rect {p.x - box, p.y - box, box * 2, box * 2}, kScopeGrat);
      scopeText(p.x + box + uiScaled(2), p.y - box, target.label, kScopeLabel);
    }
    for (const auto& target : s::vectorTargets(matrix, s::TargetLevel::Percent100)) {
      const SDL_Point p = at(target.point.cb, target.point.cr);
      scopeLine(p.x - box / 2, p.y, p.x + box / 2, p.y, kScopeGrat);
      scopeLine(p.x, p.y - box / 2, p.x, p.y + box / 2, kScopeGrat);
    }
    const s::VectorPoint skin = s::skinToneLine(matrix);
    const SDL_Point edge = at(skin.cb, skin.cr);
    scopeDashed(static_cast<int>(cx), static_cast<int>(cy), edge.x, edge.y, SDL_Color {230, 190, 150, 200});
  }

  void drawDiamondPanel(const SDL_Rect& rect) {
    SDL_Rect plot = scopePanel(rect, "DIAMOND  B'G' / R'G'", kScopeDiamond, uiScaled(14), uiScaled(14));
    // Each half is a square (x -1..1, y 0..2), so the whole is twice as tall as wide.
    const int halfSide = std::min(plot.w, plot.h / 2);
    plot = SDL_Rect {plot.x + (plot.w - halfSide) / 2, plot.y + (plot.h - halfSide * 2) / 2, halfSide, halfSide * 2};
    drawScopeTexture(kScopeDiamond, plot);
    const int cx = plot.x + halfSide / 2, mid = plot.y + halfSide;
    const int top = plot.y, bottom = plot.y + halfSide * 2, left = plot.x, right = plot.x + halfSide;
    const SDL_Color edge {150, 140, 96, 200};
    // Upper diamond: black at the middle, white at the top, G left, B right.
    scopeLine(cx, mid, right, mid - halfSide / 2, edge);
    scopeLine(right, mid - halfSide / 2, cx, top, edge);
    scopeLine(cx, top, left, mid - halfSide / 2, edge);
    scopeLine(left, mid - halfSide / 2, cx, mid, edge);
    // Lower diamond: black at the middle, white at the bottom, G left, R right.
    scopeLine(cx, mid, right, mid + halfSide / 2, edge);
    scopeLine(right, mid + halfSide / 2, cx, bottom, edge);
    scopeLine(cx, bottom, left, mid + halfSide / 2, edge);
    scopeLine(left, mid + halfSide / 2, cx, mid, edge);
    scopeText(right + uiScaled(2), mid - halfSide / 2, "B", kScopeLabel);
    scopeText(right + uiScaled(2), mid + halfSide / 2, "R", kScopeLabel);
    scopeText(left - uiScaled(12), mid - halfSide / 2, "G", kScopeLabel);
    scopeText(left - uiScaled(12), mid + halfSide / 2, "G", kScopeLabel);
  }

  void drawHistogramPanel(const SDL_Rect& rect, const deckboy::core::scopes::Result& result) {
    const SDL_Rect plot = scopePanel(rect, "HISTOGRAM Y'", kScopeHistogram, uiScaled(6), uiScaled(6));
    const auto& bins = result.lumaHistogram.bins;
    std::uint64_t peak = 1;
    for (const auto count : bins) peak = std::max(peak, count);
    const double scale = 1.0 / std::log1p(static_cast<double>(peak));
    const int n = static_cast<int>(bins.size());
    SDL_SetRenderDrawBlendMode(controlRenderer_, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(controlRenderer_, 150, 255, 150, 220);
    for (int i = 0; i < n; ++i) {
      if (!bins[static_cast<std::size_t>(i)]) continue;
      const double v = std::log1p(static_cast<double>(bins[static_cast<std::size_t>(i)])) * scale;
      const int x0 = plot.x + plot.w * i / n, x1 = plot.x + plot.w * (i + 1) / n;
      const int hgt = std::max(1, static_cast<int>(plot.h * v));
      const SDL_FRect bar {static_cast<float>(x0), static_cast<float>(plot.y + plot.h - hgt),
                           static_cast<float>(std::max(1, x1 - x0)), static_cast<float>(hgt)};
      SDL_RenderFillRect(controlRenderer_, &bar);
    }
    const double total = std::max<double>(1.0, static_cast<double>(result.validPixels));
    char crushed[48], clipped[48];
    std::snprintf(crushed, sizeof(crushed), "0%%: %.2f%%", 100.0 * bins.front() / total);
    std::snprintf(clipped, sizeof(clipped), "100%%: %.2f%%", 100.0 * bins.back() / total);
    scopeText(plot.x, plot.y + textLineHeight(fontSmall_) / 2, crushed, kScopeLabel);
    scopeText(plot.x + plot.w, plot.y + textLineHeight(fontSmall_) / 2, clipped, kScopeLabel, true);
  }

  // The R 103 verdict: raw on every update, filtered every two seconds.
  void drawFalseColourPanel(const SDL_Rect& rect) {
    const SDL_Rect plot = scopePanel(rect, "FALSE COLOUR", kScopeFalseColour, uiScaled(6), uiScaled(6));
    const int legendH = textLineHeight(fontSmall_) + uiScaled(8);
    const SDL_Rect picture {plot.x, plot.y, plot.w, std::max(1, plot.h - legendH)};
    if (scopesDrawHdr_) {
      drawCenteredTextSafe(controlRenderer_, fontSmall_, picture, "false colour reads SDR pictures",
                           kScopeLabel);
    } else if (falseColourTex_ && falseColourTexW_ > 0 && falseColourTexH_ > 0) {
      const double scale = std::min(static_cast<double>(picture.w) / falseColourTexW_,
                                    static_cast<double>(picture.h) / falseColourTexH_);
      const float w = static_cast<float>(falseColourTexW_ * scale);
      const float h = static_cast<float>(falseColourTexH_ * scale);
      const SDL_FRect dst {picture.x + (picture.w - w) / 2.0f, picture.y + (picture.h - h) / 2.0f, w, h};
      SDL_RenderTexture(controlRenderer_, falseColourTex_, nullptr, &dst);
    } else {
      drawCenteredTextSafe(controlRenderer_, fontSmall_, picture, "waiting for a picture", kScopeLabel);
    }
    // The key: each band's colour and what it means.
    struct Band { double percent; const char* label; };
    static const Band kBands[] = {{1.0, "crushed"}, {3.0, "near black"}, {40.0, "18% grey"},
                                  {54.0, "skin"}, {98.0, "near white"}, {100.0, "clipped"}};
    const int swatch = std::max(4, legendH - uiScaled(10));
    int lx = plot.x;
    const int ly = plot.y + plot.h - legendH;
    for (const Band& band : kBands) {
      Primitives::fillRect(controlRenderer_, SDL_Rect {lx, ly + (legendH - swatch) / 2, swatch, swatch},
                           falseColourFor(band.percent));
      lx += swatch + uiScaled(4);
      scopeText(lx, ly + uiScaled(2), band.label, kScopeLabel);
      lx += measuredTextWidth(fontSmall_, band.label) + uiScaled(12);
    }
  }

  std::string scopesGamutText(const deckboy::core::scopes::Result& result, bool& alarm) {
    deckboy::core::scopes::GamutCounts filtered;
    bool filteredValid = false;
    {
      std::lock_guard<std::mutex> lock(scopesMutex_);
      filtered = scopesFiltered_;
      filteredValid = scopesFilteredValid_;
    }
    const double total = std::max<double>(1.0, static_cast<double>(result.rawGamut.validPixels));
    char text[160];
    if (filteredValid) {
      const double ftotal = std::max<double>(1.0, static_cast<double>(filtered.validPixels));
      alarm = filtered.outOfGamut();
      std::snprintf(text, sizeof(text), "R 103 %s  raw %.2f%%  filtered %.2f%%", alarm ? "OUT" : "OK",
                    100.0 * result.rawGamut.preferred.pixels / total,
                    100.0 * filtered.preferred.pixels / ftotal);
    } else {
      // The verdict is the FILTERED count's; until it lands (two seconds at
      // most) the raw one is shown as raw, never as a verdict. 4:2:2 edge
      // overshoot alone read "OUT" here on a legal picture.
      alarm = false;
      std::snprintf(text, sizeof(text), "R 103 measuring  raw %.2f%%",
                    100.0 * result.rawGamut.preferred.pixels / total);
    }
    return text;
  }

  // The whole scope area, inside the programme monitor.
  // ── SOUND ─────────────────────────────────────────────────────────────────
  //
  // Phase (a goniometer, and the correlation it is read with), a third-octave
  // spectrum, and loudness to EBU R 128 with true peak. They read what the VU
  // meter reads -- the focused playlist's audio tap, the stereo its device has
  // actually played -- so they need no output armed, and cost nothing while
  // the panel is shut: the tap queues for them only while soundScopeWanted_
  // is set. The arithmetic is core/audio_effects.hpp's, where --smoke checks
  // it against signals with known answers.

  // Opening starts the readings again: the integrated loudness of a stretch
  // nobody measured is not a number worth showing.
  void setSoundScopeWanted(bool wanted) {
    if (wanted && !soundScopeWanted_.load(std::memory_order_relaxed)) {
      {
        std::lock_guard<std::mutex> lock(soundScopeMutex_);
        soundScopeFifo_.clear();
      }
      soundScopeMeter_.reset();
    }
    soundScopeWanted_.store(wanted, std::memory_order_relaxed);
  }

  void resetSoundScope(int deck) {
    soundScopeDeck_ = deck;
    soundScopeMeter_ = std::make_unique<deckboy::audiofx::ProgramLoudnessMeter>();
    soundScopeRecent_.clear();
    soundScopeCorrelation_ = 0.0;
    soundScopeGonioPeak_ = 0.0;
    soundScopeBands_.fill(-140.0);
    soundScopeBandPeaks_.fill(-140.0);
    soundScopeBandPeakAtMs_.fill(0);
    soundScopeSinceMs_ = SDL_GetTicks();
    soundScopeFedAtMs_ = 0;
    soundScopeLastMs_ = 0;
    soundScopeSpectrumAtMs_ = 0;
    clearSpectrogram();
  }

  SDL_Texture* spectrogramTexture() {
    namespace afx = deckboy::audiofx;
    if (spectrogramTex_) return spectrogramTex_;
    spectrogramTex_ = deckboyCreateTexture(controlRenderer_, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STREAMING,
                                           afx::kSpectrogramColumns, afx::kSpectrogramRows);
    if (!spectrogramTex_) {
      spectrogramTex_ = deckboyCreateTexture(controlRenderer_, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC,
                                             afx::kSpectrogramColumns, afx::kSpectrogramRows);
    }
    if (spectrogramTex_) {
      SDL_SetTextureScaleMode(spectrogramTex_, SDL_SCALEMODE_LINEAR);   // a smooth picture, not blocks
      SDL_SetTextureBlendMode(spectrogramTex_, SDL_BLENDMODE_NONE);
      clearSpectrogram();
    }
    return spectrogramTex_;
  }

  // An empty picture: opaque black, and the next column starts at the left.
  void clearSpectrogram() {
    namespace afx = deckboy::audiofx;
    spectrogramHead_ = 0;
    spectrogramColumns_ = 0;
    spectrogramNewest_.fill(-140.0f);
    if (spectrogramAnalyser_) spectrogramAnalyser_->reset();
    if (!spectrogramTex_) return;
    const auto black = afx::spectrogramColour(-140.0);
    std::vector<std::uint8_t> pixels(static_cast<std::size_t>(afx::kSpectrogramColumns) * afx::kSpectrogramRows * 4);
    for (std::size_t i = 0; i < pixels.size(); i += 4) {
      pixels[i] = black[0]; pixels[i + 1] = black[1]; pixels[i + 2] = black[2]; pixels[i + 3] = 255;
    }
    SDL_UpdateTexture(spectrogramTex_, nullptr, pixels.data(), afx::kSpectrogramColumns * 4);
  }

  // One column, alone: this is the whole of the streaming update.
  void writeSpectrogramColumn(const std::array<float, deckboy::audiofx::kSpectrogramRows>& levels) {
    namespace afx = deckboy::audiofx;
    std::array<std::uint8_t, afx::kSpectrogramRows * 4> column;
    for (int row = 0; row < afx::kSpectrogramRows; ++row) {
      const auto c = afx::spectrogramColour(levels[row]);
      column[row * 4] = c[0]; column[row * 4 + 1] = c[1]; column[row * 4 + 2] = c[2]; column[row * 4 + 3] = 255;
    }
    const SDL_Rect where {spectrogramHead_, 0, 1, afx::kSpectrogramRows};
    SDL_UpdateTexture(spectrogramTex_, &where, column.data(), 4);
    spectrogramNewest_ = levels;
    spectrogramHead_ = (spectrogramHead_ + 1) % afx::kSpectrogramColumns;
    ++spectrogramColumns_;
  }

  // Time keeps passing when nothing plays: silence is fed in by the clock, so
  // the picture scrolls on, and a gap in a sound is a gap in the picture.
  void serviceSpectrogram(const std::vector<std::int16_t>& fresh, double dt) {
    namespace afx = deckboy::audiofx;
    if (!spectrogramTexture()) return;
    if (!spectrogramAnalyser_) spectrogramAnalyser_ = std::make_unique<afx::SpectrogramAnalyser>(kAudioRate);
    std::vector<std::int16_t> silence;
    const std::int16_t* data = fresh.data();
    std::size_t frames = fresh.size() / 2;
    if (fresh.empty() && !soundScopeSounding()) {
      frames = static_cast<std::size_t>(dt * kAudioRate);
      silence.assign(frames * 2, 0);
      data = silence.data();
    }
    if (frames) {
      spectrogramAnalyser_->push(data, frames, [&](const auto& levels) { writeSpectrogramColumn(levels); });
    }
  }

  // Sound has arrived within the last quarter second.
  bool soundScopeSounding() const {
    return soundScopeFedAtMs_ != 0 && SDL_GetTicks() - soundScopeFedAtMs_ < 250;
  }

  void serviceSoundScope() {
    namespace afx = deckboy::audiofx;
    std::vector<std::int16_t> fresh;
    {
      std::lock_guard<std::mutex> lock(soundScopeMutex_);
      fresh.swap(soundScopeFifo_);
    }
    const int deck = vuFocusedDeck_.load(std::memory_order_relaxed);
    if (!soundScopeMeter_ || deck != soundScopeDeck_) {
      // Another playlist's readings are not this one's. What arrived around
      // the change may be from either, so it goes too.
      resetSoundScope(deck);
      return;
    }
    const Uint64 now = SDL_GetTicks();
    const double dt = soundScopeLastMs_ ? static_cast<double>(std::min<Uint64>(now - soundScopeLastMs_, 250)) / 1000.0
                                        : 0.0;
    soundScopeLastMs_ = now;
    fresh.resize(fresh.size() & ~static_cast<std::size_t>(1));   // whole frames only
    if (soundSpectrogram_) serviceSpectrogram(fresh, dt);
    if (!fresh.empty()) {
      soundScopeMeter_->push(fresh);
      soundScopeFedAtMs_ = now;
      soundScopeRecent_.insert(soundScopeRecent_.end(), fresh.begin(), fresh.end());
      const std::size_t keep = afx::kSpectrumFrames * 2;
      if (soundScopeRecent_.size() > keep) {
        soundScopeRecent_.erase(soundScopeRecent_.begin(),
                                soundScopeRecent_.end() - static_cast<std::ptrdiff_t>(keep));
      }
    } else if (!soundScopeSounding() && dt > 0.0) {
      // NOTHING PLAYING IS SILENCE, the way a meter on the output bus sees
      // it: momentary and short-term fall, and the gate keeps it out of the
      // integrated reading.
      soundScopeMeter_->push(std::vector<std::int16_t>(static_cast<std::size_t>(dt * kAudioRate) * 2, 0));
    }
    const bool sounding = soundScopeSounding();
    const std::size_t frames = soundScopeRecent_.size() / 2;
    // The last 85 ms, integrated over about 300 ms like a phase meter's
    // needle, so one transient does not throw it about.
    const std::size_t corrFrames = std::min<std::size_t>(frames, 4096);
    const double target = sounding && corrFrames
      ? afx::stereoCorrelation(soundScopeRecent_.data() + (frames - corrFrames) * 2, corrFrames)
      : 0.0;
    soundScopeCorrelation_ += (target - soundScopeCorrelation_) * (1.0 - std::exp(-dt / 0.3));
    // Twenty spectra a second. The bars rise at once and fall at 20 dB a
    // second; each band's peak holds for two seconds.
    if (now - soundScopeSpectrumAtMs_ >= 50) {
      const double since = soundScopeSpectrumAtMs_
        ? static_cast<double>(std::min<Uint64>(now - soundScopeSpectrumAtMs_, 250)) / 1000.0 : 0.0;
      soundScopeSpectrumAtMs_ = now;
      std::array<double, afx::kThirdOctaveBands> levels;
      levels.fill(-140.0);
      if (sounding && frames) levels = afx::thirdOctaveLevels(soundScopeRecent_.data(), frames, kAudioRate);
      for (int b = 0; b < afx::kThirdOctaveBands; ++b) {
        soundScopeBands_[b] = std::max(levels[b], soundScopeBands_[b] - 20.0 * since);
        if (soundScopeBands_[b] >= soundScopeBandPeaks_[b]) {
          soundScopeBandPeaks_[b] = soundScopeBands_[b];
          soundScopeBandPeakAtMs_[b] = now;
        } else if (now - soundScopeBandPeakAtMs_[b] > 2000) {
          soundScopeBandPeaks_[b] = std::max(soundScopeBands_[b], soundScopeBandPeaks_[b] - 20.0 * since);
        }
      }
    }
  }

  // The goniometer: mid up, side across, left and right on the diagonals,
  // so mono is a vertical line, one channel inverted a horizontal one, and
  // a wide mix a fat blob. Scaled to its own recent peak, since the shape is
  // the reading; the correlation bar under it is the number.
  void drawSoundPhase(const SDL_Rect& rect) {
    SDL_Rect plot = scopePanel(rect, "PHASE", kScopeSound, uiScaled(6), uiScaled(6));
    const int lineH = textLineHeight(fontSmall_);
    const int barBlock = lineH * 2 + uiScaled(8);
    const int side = std::max(1, std::min(plot.w, plot.h - barBlock));
    const SDL_Rect square {plot.x + (plot.w - side) / 2, plot.y, side, side};
    const int cx = square.x + side / 2, cy = square.y + side / 2;
    const SDL_Color faint {150, 140, 96, 90};
    scopeLine(cx, square.y, cx, square.y + side, faint);
    scopeLine(square.x, cy, square.x + side, cy, faint);
    scopeDashed(square.x, square.y, square.x + side, square.y + side, faint);
    scopeDashed(square.x + side, square.y, square.x, square.y + side, faint);
    scopeText(cx + uiScaled(4), square.y + lineH / 2, "M", kScopeLabel);
    scopeText(square.x + uiScaled(2), square.y + lineH / 2, "L", kScopeLabel);
    scopeText(square.x + side, square.y + lineH / 2, "R", kScopeLabel, true);
    scopeText(square.x + side, cy - lineH / 2, "S", kScopeLabel, true);

    const std::size_t frames = soundScopeRecent_.size() / 2;
    const std::size_t count = soundScopeSounding() ? std::min<std::size_t>(frames, 2048) : 0;
    const std::int16_t* samples = soundScopeRecent_.data() + (frames - count) * 2;
    constexpr double kRoot = 0.70710678118654752;
    double peak = 0.0;
    for (std::size_t i = 0; i < count; ++i) {
      const double l = samples[2 * i] / 32768.0, r = samples[2 * i + 1] / 32768.0;
      peak = std::max({peak, std::fabs((l + r) * kRoot), std::fabs((r - l) * kRoot)});
    }
    soundScopeGonioPeak_ = std::max(peak, soundScopeGonioPeak_ * 0.97);
    // At most 40 dB of gain: quieter than that is drawn as the dot it is.
    const double gain = (side / 2.0 - 2.0) * 0.92 / std::max(soundScopeGonioPeak_, 0.01);
    std::vector<SDL_FPoint> points;
    points.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
      const double l = samples[2 * i] / 32768.0, r = samples[2 * i + 1] / 32768.0;
      points.push_back(SDL_FPoint {static_cast<float>(cx + (r - l) * kRoot * gain),
                                   static_cast<float>(cy - (l + r) * kRoot * gain)});
    }
    // Joined, not dotted: forty-eight samples a cycle at 1 kHz drawn as points
    // were a faint dotted line lost on the M axis they lay along.
    if (points.size() > 1) {
      SDL_SetRenderDrawBlendMode(controlRenderer_, SDL_BLENDMODE_BLEND);
      SDL_SetRenderDrawColor(controlRenderer_, 150, 255, 150, 230);
      SDL_RenderLines(controlRenderer_, points.data(), static_cast<int>(points.size()));
    }

    // CORRELATION, -1 to +1 from the middle. Red below zero: folded to mono,
    // that programme loses what is out of phase.
    const int barY = square.y + side + uiScaled(4) + lineH;
    const SDL_Rect bar {plot.x + uiScaled(8), barY, std::max(1, plot.w - uiScaled(16)), std::max(4, lineH / 2)};
    Primitives::fillRect(controlRenderer_, bar, SDL_Color {30, 36, 30, 255});
    const int mid = bar.x + bar.w / 2;
    const double value = std::clamp(soundScopeCorrelation_, -1.0, 1.0);
    const int end = mid + static_cast<int>(std::lround(value * bar.w / 2.0));
    const SDL_Color fill = value < 0.0 ? kScopeAlarm : value < 0.3 ? SDL_Color {230, 190, 60, 255}
                                                                   : SDL_Color {120, 220, 120, 255};
    Primitives::fillRect(controlRenderer_, SDL_Rect {std::min(mid, end), bar.y, std::max(1, std::abs(end - mid)), bar.h},
                         fill);
    scopeLine(mid, bar.y - uiScaled(2), mid, bar.y + bar.h + uiScaled(2), kScopeGrat);
    scopeText(bar.x, bar.y - lineH / 2 - uiScaled(1), "-1", kScopeLabel);
    scopeText(bar.x + bar.w, bar.y - lineH / 2 - uiScaled(1), "+1", kScopeLabel, true);
    char reading[48];
    std::snprintf(reading, sizeof(reading), "CORRELATION %+.2f", value);
    scopeText(mid - measuredTextWidth(fontSmall_, reading) / 2, bar.y + bar.h + lineH / 2 + uiScaled(2),
              soundScopeSounding() ? reading : "CORRELATION --", kScopeLabel);
  }

  // The longest of a panel's titles that leaves room for the view button.
  std::string soundPanelTitle(const SDL_Rect& rect, const char* shortTitle, const char* longTitle,
                              const char* buttonLabel) {
    const int room = rect.w - measuredTextWidth(fontSmall_, buttonLabel) - uiScaled(40);
    return measuredTextWidth(fontSmall_, longTitle) <= room ? std::string(longTitle) : std::string(shortTitle);
  }

  // The switch between the two views of this panel, in its title row. It
  // names the view a click goes TO.
  void drawSoundViewButton(const SDL_Rect& rect, const char* label) {
    const int lineH = textLineHeight(fontSmall_);
    const int w = measuredTextWidth(fontSmall_, label) + uiScaled(16);
    scopesSoundViewBtnRect_ = SDL_Rect {rect.x + rect.w - w - uiScaled(4), rect.y + uiScaled(2), w,
                                        lineH + uiScaled(4)};
    drawUIPanel(scopesSoundViewBtnRect_, paletteToggleFill(false), pal.deep, pal.light);
    drawCenteredTextSafe(controlRenderer_, fontSmall_, scopesSoundViewBtnRect_, label, paletteToggleInk(false));
  }

  // Frequency up the side on a log scale, the last 8 seconds across with the
  // newest on the right, level as colour (the bar on the right). The picture
  // is the streaming texture, drawn in two pieces where its ring wraps.
  void drawSoundSpectrogram(const SDL_Rect& rect) {
    namespace afx = deckboy::audiofx;
    const int lineH = textLineHeight(fontSmall_);
    const int barW = std::max(4, uiScaled(8));
    const int scaleLabelW = measuredTextWidth(fontSmall_, "-96") + uiScaled(8);
    const std::string title = soundPanelTitle(rect, "SPECTROGRAM", "SPECTROGRAM  25 Hz - 20 kHz  dBFS", "SPECTRUM");
    SDL_Rect plot = scopePanel(rect, title.c_str(), kScopeSound, uiScaled(34),
                               uiScaled(6) + barW + scaleLabelW);
    drawSoundViewButton(rect, "SPECTRUM");
    plot.h = std::max(1, plot.h - lineH);
    SDL_Texture* tex = spectrogramTexture();
    if (tex) {
      const int columns = afx::kSpectrogramColumns, head = spectrogramHead_;
      // Oldest part first: columns head..end, then 0..head.
      const int oldestW = static_cast<int>(std::lround(static_cast<double>(plot.w) * (columns - head) / columns));
      const SDL_FRect srcA {static_cast<float>(head), 0.0f, static_cast<float>(columns - head),
                            static_cast<float>(afx::kSpectrogramRows)};
      const SDL_FRect dstA {static_cast<float>(plot.x), static_cast<float>(plot.y), static_cast<float>(oldestW),
                            static_cast<float>(plot.h)};
      if (head < columns) SDL_RenderTexture(controlRenderer_, tex, &srcA, &dstA);
      if (head > 0) {
        const SDL_FRect srcB {0.0f, 0.0f, static_cast<float>(head), static_cast<float>(afx::kSpectrogramRows)};
        const SDL_FRect dstB {static_cast<float>(plot.x + oldestW), static_cast<float>(plot.y),
                              static_cast<float>(plot.w - oldestW), static_cast<float>(plot.h)};
        SDL_RenderTexture(controlRenderer_, tex, &srcB, &dstB);
      }
    }
    Primitives::strokeRect(controlRenderer_, plot, SDL_Color {60, 70, 60, 255});
    // Frequency grid and labels. A row's centre is half a row in.
    const double octaves = std::log2(afx::kSpectrogramHighHz / afx::kSpectrogramLowHz);
    const double pxPerOctave = plot.h / octaves;
    auto yFor = [&](double hz) {
      const double t = std::log(hz / afx::kSpectrogramHighHz) / std::log(afx::kSpectrogramLowHz / afx::kSpectrogramHighHz);
      return plot.y + static_cast<int>(std::lround((t * (afx::kSpectrogramRows - 1) + 0.5) / afx::kSpectrogramRows * plot.h));
    };
    struct Mark { double hz; const char* label; bool minor; };
    static constexpr Mark marks[] {{50, "50", true}, {100, "100", false}, {500, "500", true}, {1000, "1k", false},
                                   {5000, "5k", true}, {10000, "10k", false}, {20000, "20k", true}};
    for (const Mark& m : marks) {
      if (m.minor && pxPerOctave < lineH * 1.3) continue;
      const int y = yFor(m.hz);
      scopeLine(plot.x, y, plot.x + plot.w, y, SDL_Color {150, 140, 96, static_cast<Uint8>(m.minor ? 40 : 70)});
      scopeText(plot.x - uiScaled(2), y, m.label, kScopeLabel, true);
    }
    // Time along the bottom.
    const int bottom = plot.y + plot.h;
    scopeText(plot.x, bottom + lineH / 2 + uiScaled(1), "-8 s", kScopeLabel);
    scopeText(plot.x + plot.w / 2 - measuredTextWidth(fontSmall_, "-4 s") / 2, bottom + lineH / 2 + uiScaled(1),
              "-4 s", kScopeLabel);
    scopeText(plot.x + plot.w, bottom + lineH / 2 + uiScaled(1), "0", kScopeLabel, true);
    // The level scale: 0 dBFS at the top.
    const int barX = plot.x + plot.w + uiScaled(6);
    for (int y = 0; y < plot.h; ++y) {
      const double db = afx::kSpectrogramFloorDb * (static_cast<double>(y) / std::max(1, plot.h - 1));
      const auto c = afx::spectrogramColour(db);
      Primitives::fillRect(controlRenderer_, SDL_Rect {barX, plot.y + y, barW, 1}, SDL_Color {c[0], c[1], c[2], SDL_ALPHA_OPAQUE});
    }
    scopeText(barX + barW, plot.y + lineH / 2, "0", kScopeLabel);
    scopeText(barX + barW, plot.y + plot.h / 2, "-48", kScopeLabel);
    scopeText(barX + barW, bottom - lineH / 2, "-96", kScopeLabel);
  }

  // Third octaves, 25 Hz to 20 kHz, in dBFS: a sine reads its own level.
  void drawSoundSpectrum(const SDL_Rect& rect) {
    namespace afx = deckboy::audiofx;
    const std::string title = soundPanelTitle(rect, "SPECTRUM", "SPECTRUM  1/3 OCTAVE  dBFS", "SPECTROGRAM");
    SDL_Rect plot = scopePanel(rect, title.c_str(), kScopeSound, uiScaled(34), uiScaled(8));
    drawSoundViewButton(rect, "SPECTROGRAM");
    const int lineH = textLineHeight(fontSmall_);
    plot.h = std::max(1, plot.h - lineH);
    constexpr double kFloorDb = 80.0;
    auto yFor = [&](double db) {
      return plot.y + static_cast<int>(std::lround(plot.h * std::clamp(-db, 0.0, kFloorDb) / kFloorDb));
    };
    for (int db = 0; db >= -80; db -= 10) {
      const int y = yFor(db);
      scopeLine(plot.x, y, plot.x + plot.w, y, db % 20 == 0 ? kScopeGrat : SDL_Color {150, 140, 96, 60});
      if (db % 20 == 0) scopeText(plot.x - uiScaled(2), y, std::to_string(db), kScopeLabel, true);
    }
    const double slot = plot.w / static_cast<double>(afx::kThirdOctaveBands);
    const int bottom = plot.y + plot.h;
    for (int b = 0; b < afx::kThirdOctaveBands; ++b) {
      const int x0 = plot.x + static_cast<int>(std::lround(b * slot)) + 1;
      const int x1 = plot.x + static_cast<int>(std::lround((b + 1) * slot)) - 1;
      const int top = yFor(soundScopeBands_[b]);
      if (top < bottom) {
        Primitives::fillRect(controlRenderer_, SDL_Rect {x0, top, std::max(1, x1 - x0), bottom - top},
                             soundScopeBands_[b] > -1.0 ? kScopeAlarm : SDL_Color {110, 210, 110, 255});
      }
      if (soundScopeBandPeaks_[b] > -kFloorDb) {
        Primitives::fillRect(controlRenderer_, SDL_Rect {x0, yFor(soundScopeBandPeaks_[b]), std::max(1, x1 - x0),
                                                         std::max(1, uiScaled(2))}, kScopeLabel);
      }
      if (b % 3 == 1) {   // 31.5, 63, 125 ... 16k: an octave apart
        const std::string label = afx::kThirdOctaveLabels[b];
        scopeText((x0 + x1) / 2 - measuredTextWidth(fontSmall_, label) / 2, bottom + lineH / 2 + uiScaled(1),
                  label, kScopeLabel);
      }
    }
  }

  // EBU R 128: momentary (400 ms), short-term (3 s) and integrated since the
  // panel opened or RESET, on the EBU +9 scale around -23 LUFS, and the
  // highest true peak in that time against the -1 dBTP ceiling.
  void drawSoundLoudness(const SDL_Rect& rect) {
    SDL_Rect plot = scopePanel(rect, "LOUDNESS  EBU R 128", kScopeSound, uiScaled(8), uiScaled(8));
    const auto& meter = *soundScopeMeter_;
    const int lineH = textLineHeight(fontSmall_);
    const int labelW = measuredTextWidth(fontSmall_, "I") + uiScaled(10);
    const int valueW = measuredTextWidth(fontSmall_, "-00.0 LUFS  +00.0 LU") + uiScaled(8);
    const int rowH = std::max(lineH, (plot.h - lineH * 2) / 4);
    constexpr double kLow = -41.0, kHigh = -14.0, kTarget = -23.0;   // EBU +9
    const int barX = plot.x + labelW;
    const int barW = std::max(1, plot.w - labelW - valueW);
    auto xFor = [&](double lufs) {
      return barX + static_cast<int>(std::lround(barW * (std::clamp(lufs, kLow, kHigh) - kLow) / (kHigh - kLow)));
    };
    struct Row { const char* name; double lufs; };
    const Row rows[3] {{"M", meter.momentary}, {"S", meter.shortTerm}, {"I", meter.integrated}};
    int y = plot.y;
    for (const Row& row : rows) {
      const int barH = std::max(4, rowH - uiScaled(8));
      const SDL_Rect track {barX, y + (rowH - barH) / 2, barW, barH};
      Primitives::fillRect(controlRenderer_, track, SDL_Color {30, 36, 30, 255});
      const bool measured = row.lufs > -70.0;
      if (measured) {
        const SDL_Color fill = row.lufs > kTarget + 1.0 ? SDL_Color {230, 190, 60, 255} : SDL_Color {110, 210, 110, 255};
        Primitives::fillRect(controlRenderer_, SDL_Rect {barX, track.y, std::max(1, xFor(row.lufs) - barX), barH}, fill);
      }
      const int targetX = xFor(kTarget);
      scopeLine(targetX, track.y - uiScaled(2), targetX, track.y + barH + uiScaled(2), kScopeLabel);
      scopeText(plot.x, y + rowH / 2, row.name, kScopeLabel);
      char value[48];
      if (measured) {
        std::snprintf(value, sizeof(value), "%.1f LUFS  %+.1f LU", row.lufs, row.lufs - kTarget);
      } else {
        std::snprintf(value, sizeof(value), "-- LUFS");
      }
      scopeText(plot.x + plot.w, y + rowH / 2, value, kScopeLabel, true);
      y += rowH;
    }
    // The scale under the bars: -41, the -23 target, -14.
    scopeText(barX, y + lineH / 2, "-41", kScopeGrat);
    scopeText(xFor(kTarget) - measuredTextWidth(fontSmall_, "-23") / 2, y + lineH / 2, "-23", kScopeGrat);
    scopeText(barX + barW, y + lineH / 2, "-14", kScopeGrat, true);
    y += lineH + uiScaled(4);
    // TRUE PEAK, and RESET for both it and the integrated reading.
    const double peak = meter.peakDb();
    char peakText[64];
    if (peak > -120.0) {
      std::snprintf(peakText, sizeof(peakText), "TRUE PEAK  max %.1f dBTP", peak);
    } else {
      std::snprintf(peakText, sizeof(peakText), "TRUE PEAK  --");
    }
    const int seconds = static_cast<int>((SDL_GetTicks() - soundScopeSinceMs_) / 1000);
    char sinceText[48];
    std::snprintf(sinceText, sizeof(sinceText), "   over %d:%02d", seconds / 60, seconds % 60);
    const int resetW = measuredTextWidth(fontSmall_, "RESET") + uiScaled(16);
    scopesSoundResetBtnRect_ = SDL_Rect {plot.x + plot.w - resetW, y, resetW, lineH + uiScaled(4)};
    drawUIPanel(scopesSoundResetBtnRect_, paletteToggleFill(false), pal.deep, pal.light);
    drawCenteredTextSafe(controlRenderer_, fontSmall_, scopesSoundResetBtnRect_, "RESET", paletteToggleInk(false));
    scopeText(plot.x, y + scopesSoundResetBtnRect_.h / 2, std::string(peakText) + sinceText,
              peak > -1.0 ? kScopeAlarm : kScopeLabel);
  }

  void drawSoundPanel(const SDL_Rect& body) {
    serviceSoundScope();
    scopesSoundResetBtnRect_ = {};
    if (!soundScopeMeter_) return;   // reset this frame; drawn from the next
    const int gap = uiScaled(4);
    const int phaseW = std::clamp(body.h, uiScaled(140), body.w * 2 / 5);
    const int restX = body.x + phaseW + gap, restW = body.w - phaseW - gap;
    const int spectrumH = (body.h - gap) * 11 / 20;
    scopesSoundViewBtnRect_ = {};
    drawSoundPhase(SDL_Rect {body.x, body.y, phaseW, body.h});
    if (soundSpectrogram_) {
      // The picture wants the height: it takes the whole column, and the
      // loudness readings (still running) come back with SPECTRUM.
      drawSoundSpectrogram(SDL_Rect {restX, body.y, restW, body.h});
    } else {
      drawSoundSpectrum(SDL_Rect {restX, body.y, restW, spectrumH});
      drawSoundLoudness(SDL_Rect {restX, body.y + spectrumH + gap, restW, body.h - spectrumH - gap});
    }
    scopesPanelRects_[kScopeSound] = body;   // a click on it goes back, as on every other panel
  }

  // ── THE A/V SYNC ANALYSER ────────────────────────────────────────────
  //
  // Where a MatchBox analyser sits at the end of a chain, this sits where
  // Deckboy pairs picture and sound: the PICTURE is the focused playlist's
  // own frame, timed as the engine puts it up (it is chosen against the
  // sound already played); the SOUND is that playlist's tap, timed when the
  // device played it (the tap releases samples only then). Measuring the
  // output's drawn frame instead read a matched file 31 ms "sound early":
  // the output draws a pass or two after the playlist. A flash is the picture's brightness
  // jumping; a burst is 1 kHz rising out of the noise. Each flash is paired
  // with the burst nearest it, within half a second, and the gap is the
  // reading: + is sound late. Play the A/V Sync pattern -- or any feed that
  // carries a flash with a 1 kHz beep, such as a camera and microphone
  // looking at a screen showing it -- on the focused playlist.
  std::atomic<bool> avSyncWanted_ {false};   // the screen is up, or SCOPES AVSYNC ON
  bool avSyncArmed_ = false;                 // SCOPES AVSYNC ON: measures with the screen shut
  std::mutex avSyncMutex_;
  struct AvSyncChunk { std::vector<std::int16_t> samples; Uint64 atNs = 0; };
  std::vector<AvSyncChunk> avSyncFifo_;      // filled on the audio thread (the tap)
  SDL_Rect scopesAvSyncBtnRect_ {};
  SDL_Rect scopesAvSyncResetBtnRect_ {};
  int avSyncDeck_ = -1;
  std::vector<float> avSyncMono_;            // played sound not yet analysed, oldest first
  Uint64 avSyncMonoEndNs_ = 0;               // when the newest of it played
  double avSyncFloorDb_ = -120.0;
  bool avSyncToneOn_ = false;
  std::vector<std::pair<Uint64, double>> avSyncToneWindows_;   // this burst's windows: centre time, level
  std::deque<Uint64> avSyncFlashNs_, avSyncBurstNs_;           // edges not yet paired
  std::deque<double> avSyncOffsetsMs_;                         // the last 30 readings, oldest first
  std::deque<std::pair<Uint64, float>> avSyncLuma_;            // the picture's brightness, the last 3 s
  std::uint64_t avSyncFrameIndex_ = ~std::uint64_t {0};          // the playlist's frame last measured
  std::vector<std::pair<Uint64, float>> avSyncFrameLuma_;      // frames gone up since the last tick
  Uint64 avSyncLastLookNs_ = 0;                                // the last tick that looked
  DecodedFrame avSyncGpuScratch_;                              // a decode on the card, brought down to measure
  bool avSyncFlashOn_ = false;
  Uint64 avSyncLastFlashNs_ = 0, avSyncLastBurstNs_ = 0;
  int avSyncFlashes_ = 0, avSyncBursts_ = 0;

  void resetAvSync() {
    {
      std::lock_guard<std::mutex> lock(avSyncMutex_);
      avSyncFifo_.clear();
    }
    avSyncMono_.clear();
    avSyncMonoEndNs_ = 0;
    avSyncFloorDb_ = -120.0;
    avSyncToneOn_ = false;
    avSyncToneWindows_.clear();
    avSyncFlashNs_.clear();
    avSyncBurstNs_.clear();
    avSyncOffsetsMs_.clear();
    avSyncLuma_.clear();
    avSyncFlashOn_ = false;
    avSyncLastFlashNs_ = avSyncLastBurstNs_ = 0;
    avSyncFlashes_ = avSyncBursts_ = 0;
  }

  // A picture's mean brightness: RGBA as it is, NV12 from its Y plane, a
  // decode still on the card brought down first (only while measuring).
  bool avSyncFrameLuma(const DecodedFrame& frame, float& luma) {
    const DecodedFrame* f = &frame;
#if DECKBOY_INPROC_DECODE
    if (f->isGpu()) {
      if (f->format != FramePixelFormat::NV12 || !deckboy::libav::downloadGpuFrameNV12(*f, avSyncGpuScratch_)) return false;
      f = &avSyncGpuScratch_;
    }
#else
    if (f->isGpu()) return false;
#endif
    if (f->width <= 0 || f->height <= 0 || f->pixels.empty()) return false;
    const int stepX = std::max(1, f->width / 64), stepY = std::max(1, f->height / 36);
    double sum = 0.0;
    int n = 0;
    if (f->format == FramePixelFormat::RGBA32) {
      if (f->pixels.size() < static_cast<std::size_t>(f->width) * f->height * 4) return false;
      for (int y = 0; y < f->height; y += stepY) {
        const std::uint8_t* row = f->pixels.data() + static_cast<std::size_t>(y) * f->width * 4;
        for (int x = 0; x < f->width; x += stepX, ++n) {
          const std::uint8_t* p = row + static_cast<std::size_t>(x) * 4;
          sum += 0.2126 * p[0] + 0.7152 * p[1] + 0.0722 * p[2];
        }
      }
    } else if (f->format == FramePixelFormat::NV12) {
      if (f->pixels.size() < static_cast<std::size_t>(f->width) * f->height) return false;
      for (int y = 0; y < f->height; y += stepY) {
        const std::uint8_t* row = f->pixels.data() + static_cast<std::size_t>(y) * f->width;
        for (int x = 0; x < f->width; x += stepX, ++n) sum += row[x];
      }
    } else {
      return false;
    }
    if (!n) return false;
    luma = static_cast<float>(sum / n);
    return true;
  }

  // THE PLAYLIST'S PICTURE, read straight after its engine updates -- the
  // moment a new frame goes up. Read at the start of the next tick instead,
  // every frame was seen a tick (~16 ms) late.
  void noteAvSyncFrame(int deckIndex) {
    if (!avSyncWanted_.load(std::memory_order_relaxed) || deckIndex != avSyncDeck_) return;
    DeckRuntime* rt = runtimeForDeck(deckIndex);
    if (!rt || !rt->mediaEngine) return;
    // The frame went up some time since the last look: stamped at the middle
    // of that tick, not its end (which read every source half a tick early).
    const Uint64 now = SDL_GetTicksNS();
    const Uint64 since = avSyncLastLookNs_ && now > avSyncLastLookNs_ && now - avSyncLastLookNs_ < 100000000ull
      ? now - avSyncLastLookNs_ : 0;
    avSyncLastLookNs_ = now;
    const DecodedFrame* frame = rt->mediaEngine->currentFrame();
    if (!frame || frame->index == avSyncFrameIndex_) return;
    avSyncFrameIndex_ = frame->index;
    float luma = 0.0f;
    if (avSyncFrameLuma(*frame, luma) && avSyncFrameLuma_.size() < 512) avSyncFrameLuma_.push_back({now - since / 2, luma});
  }

  // Every tick: is anyone looking, then read the picture and the sound.
  void serviceAvSync() {
    const bool wanted = avSyncArmed_ || (monitorView_ != MonitorView::Program && scopesBig_ == kScopeAvSync);
    const bool was = avSyncWanted_.exchange(wanted);
    if (!wanted) {
      if (was) resetAvSync();
      return;
    }
    const int deck = vuFocusedDeck_.load(std::memory_order_relaxed);
    if (deck != avSyncDeck_ || !was) {
      resetAvSync();
      avSyncDeck_ = deck;
    }
    const Uint64 now = SDL_GetTicksNS();
    // THE PICTURE: measured as each frame goes up (noteAvSyncFrame, called
    // straight after the playlist's engine updates in the tick).
    std::vector<std::pair<Uint64, float>> taps;
    taps.swap(avSyncFrameLuma_);
    for (const auto& [at, luma] : taps) {
      {
        avSyncLuma_.push_back({at, luma});
        while (!avSyncLuma_.empty() && avSyncLuma_.front().first + 3000000000ull < at) avSyncLuma_.pop_front();
        float lo = 255.0f, hi = 0.0f;
        for (const auto& [t, v] : avSyncLuma_) { lo = std::min(lo, v); hi = std::max(hi, v); }
        // A flash: the brightness rising through the middle of what this
        // picture has done for three seconds, by a real margin.
        const float mid = lo + (hi - lo) * 0.5f;
        if (hi - lo >= 40.0f) {
          if (!avSyncFlashOn_ && luma >= mid) {
            avSyncFlashOn_ = true;
            avSyncFlashNs_.push_back(at);
            avSyncLastFlashNs_ = at;
            ++avSyncFlashes_;
          } else if (avSyncFlashOn_ && luma < lo + (hi - lo) * 0.3f) {
            avSyncFlashOn_ = false;
          }
        }
      }
    }
    // THE SOUND: 1 kHz, in 10 ms Hann windows every 2 ms.
    std::vector<AvSyncChunk> chunks;
    {
      std::lock_guard<std::mutex> lock(avSyncMutex_);
      chunks.swap(avSyncFifo_);
    }
    constexpr int kWindow = 480, kHop = 96;
    const double rate = static_cast<double>(kAudioRate);
    static const std::vector<double> hann = [] {
      std::vector<double> w(kWindow);
      for (int i = 0; i < kWindow; ++i) w[static_cast<std::size_t>(i)] = 0.5 - 0.5 * std::cos(6.283185307179586 * i / (kWindow - 1));
      return w;
    }();
    const double coeff = 2.0 * std::cos(6.283185307179586 * 1000.0 / rate);   // the card's burst (MediaEngine::kAvSyncBurstHz)
    for (const AvSyncChunk& chunk : chunks) {
      const std::size_t frames = chunk.samples.size() / 2;
      for (std::size_t i = 0; i < frames; ++i) {
        avSyncMono_.push_back(0.5f * (static_cast<float>(chunk.samples[i * 2]) + static_cast<float>(chunk.samples[i * 2 + 1])));
      }
      avSyncMonoEndNs_ = chunk.atNs;
      std::size_t start = 0;
      while (avSyncMono_.size() - start >= static_cast<std::size_t>(kWindow)) {
        double s1 = 0.0, s2 = 0.0;
        for (int i = 0; i < kWindow; ++i) {
          const double v = avSyncMono_[start + static_cast<std::size_t>(i)] * hann[static_cast<std::size_t>(i)] + coeff * s1 - s2;
          s2 = s1;
          s1 = v;
        }
        const double power = s1 * s1 + s2 * s2 - coeff * s1 * s2;
        const double amp = 2.0 * std::sqrt(std::max(0.0, power)) / (kWindow * 0.5);   // full-scale 32768
        const double db = 20.0 * std::log10(std::max(1e-9, amp / 32768.0));
        const double centreSamplesFromEnd = static_cast<double>(avSyncMono_.size() - start) - kWindow * 0.5;
        const Uint64 centre = avSyncMonoEndNs_ - static_cast<Uint64>(std::max(0.0, centreSamplesFromEnd) / rate * 1e9);
        // The noise floor: down at once, up slowly.
        avSyncFloorDb_ = db < avSyncFloorDb_ ? db : avSyncFloorDb_ + 0.02;
        if (!avSyncToneOn_) {
          if (db > std::max(avSyncFloorDb_ + 20.0, -60.0)) {
            avSyncToneOn_ = true;
            avSyncToneWindows_.clear();
          }
        }
        if (avSyncToneOn_) {
          avSyncToneWindows_.push_back({centre, db});
          double peak = -200.0;
          for (const auto& w : avSyncToneWindows_) peak = std::max(peak, w.second);
          if (db < peak - 20.0 || avSyncToneWindows_.size() > 400) {
            // The burst's edge: the first window at half its peak level,
            // which is where the tone fills half the window.
            for (const auto& w : avSyncToneWindows_) {
              if (w.second >= peak - 6.0) {
                avSyncBurstNs_.push_back(w.first);
                avSyncLastBurstNs_ = w.first;
                ++avSyncBursts_;
                break;
              }
            }
            avSyncToneOn_ = false;
            avSyncToneWindows_.clear();
          }
        }
        start += kHop;
      }
      avSyncMono_.erase(avSyncMono_.begin(), avSyncMono_.begin() + static_cast<std::ptrdiff_t>(start));
    }
    // PAIRS: a flash and the burst nearest it, once both can have arrived.
    while (!avSyncFlashNs_.empty() && avSyncFlashNs_.front() + 600000000ull < now) {
      const Uint64 flash = avSyncFlashNs_.front();
      avSyncFlashNs_.pop_front();
      auto best = avSyncBurstNs_.end();
      double bestGap = 0.5e9;
      for (auto it = avSyncBurstNs_.begin(); it != avSyncBurstNs_.end(); ++it) {
        const double gap = std::abs(static_cast<double>(*it) - static_cast<double>(flash));
        if (gap < bestGap) { bestGap = gap; best = it; }
      }
      if (best != avSyncBurstNs_.end()) {
        avSyncOffsetsMs_.push_back((static_cast<double>(*best) - static_cast<double>(flash)) / 1e6);
        if (avSyncOffsetsMs_.size() > 30) avSyncOffsetsMs_.pop_front();
        avSyncBurstNs_.erase(best);
      }
    }
    while (!avSyncBurstNs_.empty() && avSyncBurstNs_.front() + 2000000000ull < now) avSyncBurstNs_.pop_front();
  }

  struct AvSyncReading { int count = 0; double median = 0, last = 0, lo = 0, hi = 0; };
  AvSyncReading avSyncReading() const {
    AvSyncReading r;
    r.count = static_cast<int>(avSyncOffsetsMs_.size());
    if (!r.count) return r;
    std::vector<double> v(avSyncOffsetsMs_.begin(), avSyncOffsetsMs_.end());
    r.last = v.back();
    std::sort(v.begin(), v.end());
    r.median = v[v.size() / 2];
    r.lo = v.front();
    r.hi = v.back();
    return r;
  }
  // The published limits, + = sound late.
  static const char* avSyncVerdict(double ms) {
    if (ms >= -40.0 && ms <= 60.0) return "within EBU R37";
    if (ms >= -45.0 && ms <= 125.0) return "outside EBU R37, not detectable (BT.1359)";
    if (ms >= -90.0 && ms <= 185.0) return "detectable, still acceptable (BT.1359)";
    return "not acceptable (BT.1359)";
  }

  std::string avSyncReadings() {
    if (!avSyncWanted_.load(std::memory_order_relaxed)) return "closed: SCOPES BIG avsync or SCOPES AVSYNC ON opens it";
    const AvSyncReading r = avSyncReading();
    const Uint64 now = SDL_GetTicksNS();
    auto age = [&](Uint64 at) { return at ? static_cast<double>(now - std::min(now, at)) / 1e9 : -1.0; };
    char text[320];
    std::snprintf(text, sizeof(text),
                  "deck=%d measurements=%d median=%+.1f last=%+.1f min=%+.1f max=%+.1f flashes=%d bursts=%d "
                  "flash_age=%.1f burst_age=%.1f verdict=\"%s\"",
                  avSyncDeck_ + 1, r.count, r.median, r.last, r.lo, r.hi, avSyncFlashes_, avSyncBursts_,
                  age(avSyncLastFlashNs_), age(avSyncLastBurstNs_), r.count ? avSyncVerdict(r.median) : "no reading yet");
    return text;
  }

  // The A/V SYNC screen: the reading, the scale the card draws, every recent
  // measurement on it, and what was last seen and heard.
  void drawAvSyncPanel(const SDL_Rect& body) {
    const SDL_Rect plot = scopePanel(body, "A/V SYNC  + SOUND LATE  - SOUND EARLY", kScopeAvSync, uiScaled(24), uiScaled(24));
    scopesPanelRects_[kScopeAvSync] = body;   // a click on it goes back, as on every other panel
    const AvSyncReading r = avSyncReading();
    const int lineH = textLineHeight(fontSmall_) + uiScaled(4);
    // RESET, top right.
    const int resetW = measuredTextWidth(fontSmall_, "MEASURE AGAIN") + uiScaled(16);
    scopesAvSyncResetBtnRect_ = SDL_Rect {plot.x + plot.w - resetW, plot.y, resetW, lineH + uiScaled(4)};
    drawUIPanel(scopesAvSyncResetBtnRect_, pal.light, pal.deep, pal.light);
    drawCenteredTextSafe(controlRenderer_, fontSmall_, scopesAvSyncResetBtnRect_, "MEASURE AGAIN", pal.deep);
    // The reading, large.
    const SDL_Rect big {plot.x, plot.y + lineH + uiScaled(10), plot.w, textLineHeight(fontLarge_) + uiScaled(6)};
    std::string headline;
    SDL_Color headColour = kScopeLabel;
    if (!r.count) {
      headline = "waiting for a flash with a 1 kHz beep";
    } else {
      char ms[48];
      std::snprintf(ms, sizeof(ms), "%+.0f ms", r.median);
      headline = std::abs(r.median) < 5.0 ? deckboy::core::i18n::format("{1}  in sync", {ms})
               : r.median > 0 ? deckboy::core::i18n::format("{1}  sound late", {ms})
                              : deckboy::core::i18n::format("{1}  sound early", {ms});
      if (!(r.median >= -40.0 && r.median <= 60.0)) headColour = kScopeAlarm;
    }
    drawCenteredTextSafe(controlRenderer_, fontLarge_, big, headline, headColour);
    // The scale, -200..+200 ms, the card's bands.
    const int scaleY = big.y + big.h + uiScaled(16);
    const int scaleH = std::max(uiScaled(26), plot.h / 8);
    auto at = [&](double ms) { return plot.x + static_cast<int>((std::clamp(ms, -200.0, 200.0) + 200.0) / 400.0 * plot.w); };
    auto band = [&](double a, double b, SDL_Color c) {
      Primitives::fillRect(controlRenderer_, SDL_Rect {at(a), scaleY, std::max(1, at(b) - at(a)), scaleH}, c);
    };
    Primitives::fillRect(controlRenderer_, SDL_Rect {plot.x, scaleY, plot.w, scaleH}, SDL_Color {28, 28, 28, 255});
    band(-90, 185, SDL_Color {92, 64, 0, 255});
    band(-45, 125, SDL_Color {104, 104, 0, 255});
    band(-40, 60, SDL_Color {0, 112, 40, 255});
    for (int ms = -200; ms <= 200; ms += 20) {
      const bool major = ms % 100 == 0;
      Primitives::fillRect(controlRenderer_, SDL_Rect {at(ms), scaleY + scaleH, 1, major ? uiScaled(8) : uiScaled(4)}, kScopeGrat);
      if (major) scopeText(at(ms) - uiScaled(10), scaleY + scaleH + uiScaled(10), ms == 0 ? "0" : (ms > 0 ? "+" : "") + std::to_string(ms), kScopeLabel);
    }
    Primitives::fillRect(controlRenderer_, SDL_Rect {at(0), scaleY - uiScaled(4), 1, scaleH + uiScaled(8)}, SDL_Color {255, 255, 255, 255});
    // Every recent reading a dot, the newest brightest; the median a bar.
    for (std::size_t i = 0; i < avSyncOffsetsMs_.size(); ++i) {
      const Uint8 a = static_cast<Uint8>(80 + 175 * (i + 1) / avSyncOffsetsMs_.size());
      Primitives::fillRect(controlRenderer_, SDL_Rect {at(avSyncOffsetsMs_[i]) - uiScaled(2), scaleY + scaleH / 2 - uiScaled(2),
                                                       uiScaled(5), uiScaled(5)}, SDL_Color {255, 255, 255, a});
    }
    if (r.count) {
      Primitives::fillRect(controlRenderer_, SDL_Rect {at(r.median) - uiScaled(2), scaleY - uiScaled(8), uiScaled(4), scaleH + uiScaled(16)},
                           SDL_Color {255, 220, 60, 255});
    }
    // The numbers and what they mean.
    int y = scaleY + scaleH + uiScaled(30);
    auto line = [&](const std::string& text, SDL_Color c) {
      drawTextSafe(controlRenderer_, fontSmall_, SDL_Rect {plot.x, y, plot.w, lineH}, text, c);
      y += lineH;
    };
    const Uint64 now = SDL_GetTicksNS();
    auto ago = [&](Uint64 when) {
      if (!when) return std::string("never");
      char t[32];
      std::snprintf(t, sizeof(t), "%.1f s ago", static_cast<double>(now - std::min(now, when)) / 1e9);
      return std::string(t);
    };
    if (r.count) {
      char stats[160];
      std::snprintf(stats, sizeof(stats), "median %+.1f ms  last %+.1f ms  range %+.1f to %+.1f ms  %d readings",
                    r.median, r.last, r.lo, r.hi, r.count);
      line(stats, kScopeLabel);
      line(avSyncVerdict(r.median), (r.median >= -40.0 && r.median <= 60.0) ? kScopeLabel : kScopeAlarm);
    }
    line(deckboy::core::i18n::format("flash seen {1}, 1 kHz burst heard {2}", {ago(avSyncLastFlashNs_), ago(avSyncLastBurstNs_)}), kScopeLabel);
    line("green: EBU R37 (-40 / +60 ms)   yellow: BT.1359 not detectable (-45 / +125)   amber: BT.1359 acceptable (-90 / +185)", kScopeGrat);
    if (!r.count) {
      line("Play the A/V Sync pattern on the focused playlist, or a feed that carries it", kScopeLabel);
      line("(a camera and microphone pointed at a screen showing it, a capture card, NDI).", kScopeLabel);
    }
    line("Measured inside Deckboy, to about one frame: each picture as the playlist puts it up, against its sound as the device plays it.", kScopeGrat);
  }

  // SCOPES SOUND: the readings, for tests and for anyone checking a feed
  // without looking at the desk.
  std::string soundScopeReadings() {
    namespace afx = deckboy::audiofx;
    if (!soundScopeWanted_.load(std::memory_order_relaxed) || !soundScopeMeter_) {
      return "closed: SCOPES BIG sound opens it";
    }
    int loudest = 0;
    for (int b = 1; b < afx::kThirdOctaveBands; ++b) {
      if (soundScopeBands_[b] > soundScopeBands_[loudest]) loudest = b;
    }
    const auto& meter = *soundScopeMeter_;
    // The spectrogram's newest column: its loudest row as Hz/dBFS, or "--"
    // when that column is silent, or "off" while the view is not the one up.
    char spectro[64] = "off";
    if (soundSpectrogram_) {
      int row = 0;
      for (int r = 1; r < afx::kSpectrogramRows; ++r) {
        if (spectrogramNewest_[r] > spectrogramNewest_[row]) row = r;
      }
      if (spectrogramColumns_ == 0 || spectrogramNewest_[row] < -90.0f) {
        std::snprintf(spectro, sizeof(spectro), "--");
      } else {
        std::snprintf(spectro, sizeof(spectro), "%.0f/%.1f", afx::spectrogramRowHz(row), spectrogramNewest_[row]);
      }
    }
    char text[384];
    std::snprintf(text, sizeof(text),
                  "deck=%d sounding=%d corr=%+.2f M=%.1f S=%.1f I=%.1f TP=%.1f loudest=%s/%.1f over=%.1fs "
                  "spectro=%s columns=%llu",
                  soundScopeDeck_ + 1, soundScopeSounding() ? 1 : 0, soundScopeCorrelation_,
                  meter.momentary, meter.shortTerm, meter.integrated, meter.peakDb(),
                  afx::kThirdOctaveLabels[loudest], soundScopeBands_[loudest],
                  static_cast<double>(SDL_GetTicks() - soundScopeSinceMs_) / 1000.0, spectro,
                  static_cast<unsigned long long>(spectrogramColumns_));
    return text;
  }

  // `display` is a scopes screen on an output: the same panels and footer,
  // without the buttons, because a projected picture has nothing to click.
  void drawScopesArea(const SDL_Rect& area, bool display = false) {
    for (auto& rect : scopesPanelRects_) rect = {};
    scopesFreezeBtnRect_ = {};
    scopesSourceBtnRect_ = {};
    scopesFalseBtnRect_ = {};
    scopesSoundBtnRect_ = {};
    scopesSoundResetBtnRect_ = {};
    scopesSoundViewBtnRect_ = {};
    scopesAvSyncBtnRect_ = {};
    scopesAvSyncResetBtnRect_ = {};
    const bool sound = scopesBig_ == kScopeSound;
    const bool avsync = scopesBig_ == kScopeAvSync;
    setSoundScopeWanted(sound);
    if (area.w < uiScaled(160) || area.h < uiScaled(120)) return;
    Primitives::fillRect(controlRenderer_, area, kScopeBlack);
    ScopesOutcome outcome;
    const auto result = refreshScopeTextures(outcome);
    const int footerH = textLineHeight(fontSmall_) + uiScaled(8);
    const SDL_Rect body {area.x, area.y, area.w, area.h - footerH};
    const SDL_Rect footer {area.x, area.y + area.h - footerH, area.w, footerH};
    scopesDrawHdr_ = outcome.hdr;
    const int source = scopesOutputIndex();
    const bool matches = result && source >= 0 && source < static_cast<int>(project_.outputs.size()) &&
      outcome.outputId == project_.outputs[static_cast<std::size_t>(source)].outputId;
    if (sound) {
      drawSoundPanel(body);   // the playlist's sound, so no output need be armed
    } else if (avsync) {
      drawAvSyncPanel(body);  // the programme's flashes against the playlist's bursts
    } else if (!matches) {
      const std::string why = project_.outputs.empty()
        ? std::string("add an output to scope it")
        : source < 0 ? std::string("every output shows the scopes - add one that shows the programme")
        : "waiting for " + outputLabel(source) + " - arm it to scope its signal";
      drawCenteredTextSafe(controlRenderer_, fontSmall_, body, why, kScopeLabel);
    } else if (scopesBig_ >= 0) {
      const int panel = scopesBig_;
      if (panel == kScopeWaveform) drawWaveformPanel(body);
      else if (panel == kScopeParade) drawParadePanel(body);
      else if (panel == kScopeVector) drawVectorPanel(body, outcome.matrix);
      else if (panel == kScopeDiamond) drawDiamondPanel(body);
      else if (panel == kScopeFalseColour) drawFalseColourPanel(body);
      else drawHistogramPanel(body, *result);
    } else if (monitorView_ == MonitorView::Both) {
      const int half = body.h / 2;
      drawWaveformPanel(SDL_Rect {body.x, body.y, body.w, half});
      drawVectorPanel(SDL_Rect {body.x, body.y + half, body.w, body.h - half}, outcome.matrix);
    } else {
      // Diamond tall on the left; waveform and parade, vector and histogram.
      const int gap = uiScaled(4);
      const int diamondW = std::max(uiScaled(90), body.w / 5);
      const int restW = body.w - diamondW - gap;
      const int colW = (restW - gap) / 2;
      const int rowH = (body.h - gap) / 2;
      drawDiamondPanel(SDL_Rect {body.x, body.y, diamondW, body.h});
      const int x1 = body.x + diamondW + gap, x2 = x1 + colW + gap;
      drawWaveformPanel(SDL_Rect {x1, body.y, colW, rowH});
      drawParadePanel(SDL_Rect {x1, body.y + rowH + gap, colW, body.h - rowH - gap});
      drawVectorPanel(SDL_Rect {x2, body.y, restW - colW - gap, rowH}, outcome.matrix);
      drawHistogramPanel(SDL_Rect {x2, body.y + rowH + gap, restW - colW - gap, body.h - rowH - gap}, *result);
    }
    // Footer: what is measured, how fresh, the gamut verdict, FREEZE.
    Primitives::fillRect(controlRenderer_, footer, SDL_Color {20, 24, 20, 255});
    int buttonsX = footer.x + footer.w;   // where the buttons start, from the right
    if (!display) {
      const int freezeW = uiScaled(84);
      scopesFreezeBtnRect_ = SDL_Rect {footer.x + footer.w - freezeW - uiScaled(4), footer.y + uiScaled(2),
                                       freezeW, footer.h - uiScaled(4)};
      drawUIPanel(scopesFreezeBtnRect_, paletteToggleFill(scopesFrozen_), pal.deep, pal.light);
      drawCenteredTextSafe(controlRenderer_, fontSmall_, scopesFreezeBtnRect_,
                           scopesFrozen_ ? "FROZEN" : "FREEZE", paletteToggleInk(scopesFrozen_));
      // SOURCE: the programme, or one output, cycled.
      const int sourceW = uiScaled(110);
      scopesSourceBtnRect_ = SDL_Rect {scopesFreezeBtnRect_.x - sourceW - uiScaled(4), scopesFreezeBtnRect_.y,
                                       sourceW, scopesFreezeBtnRect_.h};
      drawUIPanel(scopesSourceBtnRect_, paletteToggleFill(scopesSource_ >= 0), pal.deep, pal.light);
      drawCenteredTextSafe(controlRenderer_, fontSmall_, scopesSourceBtnRect_, scopesSourceLabel(),
                           paletteToggleInk(scopesSource_ >= 0));
      // FALSE COLOUR: the picture shown alone, painted by level (drawFalseColourPanel).
      const int falseW = std::max(uiScaled(110), measuredTextWidth(fontSmall_, "FALSE COLOUR") + uiScaled(16));
      scopesFalseBtnRect_ = SDL_Rect {scopesSourceBtnRect_.x - falseW - uiScaled(4), scopesSourceBtnRect_.y,
                                      falseW, scopesSourceBtnRect_.h};
      const bool falseOn = scopesBig_ == kScopeFalseColour;
      drawUIPanel(scopesFalseBtnRect_, paletteToggleFill(falseOn), pal.deep, pal.light);
      drawCenteredTextSafe(controlRenderer_, fontSmall_, scopesFalseBtnRect_, "FALSE COLOUR",
                           paletteToggleInk(falseOn));
      // SOUND: phase, spectrum and loudness of the playlist's sound (drawSoundPanel).
      const int soundW = std::max(uiScaled(70), measuredTextWidth(fontSmall_, "SOUND") + uiScaled(16));
      scopesSoundBtnRect_ = SDL_Rect {scopesFalseBtnRect_.x - soundW - uiScaled(4), scopesFalseBtnRect_.y,
                                      soundW, scopesFalseBtnRect_.h};
      drawUIPanel(scopesSoundBtnRect_, paletteToggleFill(sound), pal.deep, pal.light);
      drawCenteredTextSafe(controlRenderer_, fontSmall_, scopesSoundBtnRect_, "SOUND", paletteToggleInk(sound));
      // A/V SYNC: the analyser (drawAvSyncPanel).
      const int avW = std::max(uiScaled(80), measuredTextWidth(fontSmall_, "A/V SYNC") + uiScaled(16));
      scopesAvSyncBtnRect_ = SDL_Rect {scopesSoundBtnRect_.x - avW - uiScaled(4), scopesSoundBtnRect_.y,
                                       avW, scopesSoundBtnRect_.h};
      drawUIPanel(scopesAvSyncBtnRect_, paletteToggleFill(avsync), pal.deep, pal.light);
      drawCenteredTextSafe(controlRenderer_, fontSmall_, scopesAvSyncBtnRect_, "A/V SYNC", paletteToggleInk(avsync));
      buttonsX = scopesAvSyncBtnRect_.x;
    }
    if (avsync) {
      const std::string deckName = avSyncDeck_ >= 0 && avSyncDeck_ < static_cast<int>(project_.decks.size())
        ? project_.decks[static_cast<std::size_t>(avSyncDeck_)].name : std::string("no playlist");
      const std::string info = deckboy::core::i18n::format(
        "{1}: the focused playlist's picture and sound", {deckName});
      drawTextSafe(controlRenderer_, fontSmall_,
                   SDL_Rect {footer.x + uiScaled(6), footer.y, buttonsX - footer.x - uiScaled(12), footer.h},
                   info, kScopeLabel);
    } else if (sound) {
      // What the sound scopes read, said where the picture's numbers go.
      const std::string deckName = soundScopeDeck_ >= 0 && soundScopeDeck_ < static_cast<int>(project_.decks.size())
        ? project_.decks[soundScopeDeck_].name : std::string("no playlist");
      const std::string info = std::string(soundScopeSounding() ? "LIVE" : "NO SOUND") + "  " + deckName +
        " (the focused playlist, as the VU meter)  48 kHz stereo";
      drawTextSafe(controlRenderer_, fontSmall_,
                   SDL_Rect {footer.x + uiScaled(6), footer.y, buttonsX - footer.x - uiScaled(12), footer.h},
                   info, kScopeLabel);
    } else {
      bool alarm = false;
      std::string gamut;
      if (matches && outcome.hdr) {
        // R 103 is an SDR rule; on PQ the reading that matters is how bright.
        char peak[96];
        std::snprintf(peak, sizeof(peak), "peak %.0f nits  SDR white %d", outcome.peakNits, outcome.hdrWhiteNits);
        gamut = peak;
      } else if (matches) {
        gamut = scopesGamutText(*result, alarm);
      }
      const std::string state = scopesReadingState(outcome);
      const bool live = state == "LIVE";
      const double rate = live ? scopesUpdateRate() : 0;
      // The rate says what the scopes kept up with: "25.0/s" when every new
      // picture was analysed, "41.3 of 59.9/s" when some were not. Then the
      // source's own frame rate and the output's, so both can be checked.
      // What it should have kept up with: the source's own frame rate (no
      // faster than the output shows it) when the cue says, else how often
      // the picture was seen to change. The scopes look only when their
      // analyser is free, so the rate they SAW is not the source's rate.
      double expected = live ? scopesPictureRate() : 0;
      char sourceText[48] = "";
      if (source >= 0 && source < static_cast<int>(project_.outputs.size()) && !project_.decks.empty()) {
        const int deck = std::clamp(project_.outputs[source].hostDeckIndex, 0,
                                    static_cast<int>(project_.decks.size()) - 1);
        const Cue* cue = activeCuePtr(deck);
        if (cue && cue->kind == CueKind::Video && cue->fps > 1.0) {
          std::snprintf(sourceText, sizeof(sourceText), "src %.2f fps  ", cue->fps);
          if (live) expected = scopesOutputHz_ > 1.0 ? std::min(cue->fps, scopesOutputHz_) : cue->fps;
        }
      }
      char rateText[48];
      if (expected > 0.5 && rate < expected - 0.5)
        std::snprintf(rateText, sizeof(rateText), "%.1f of %.1f/s", rate, expected);
      else
        std::snprintf(rateText, sizeof(rateText), "%.1f/s", rate);
      char outText[32] = "";
      if (scopesOutputHz_ > 1.0) std::snprintf(outText, sizeof(outText), "out %.2f Hz  ", scopesOutputHz_);
      char info[300];
      std::snprintf(info, sizeof(info), "%s  %s  %s%s%s  %dx%d  %s  %s  ", state.c_str(), rateText,
                    sourceText, outText, outputLabel(source).c_str(),
                    outcome.width, outcome.height, scopesSignalLabel(outcome).c_str(),
                    outcome.matrix == deckboy::core::scopes::Matrix::Bt2020Ncl ? "BT.2020" : "BT.709");
      SDL_Rect infoRect {footer.x + uiScaled(6), footer.y, buttonsX - footer.x - uiScaled(12), footer.h};
      drawTextSafe(controlRenderer_, fontSmall_, infoRect,
                   matches ? std::string(info) + (live ? gamut : "last reading") : state,
                   alarm && live ? kScopeAlarm : kScopeLabel);
    }
  }

  // ── SCOPES ON AN OUTPUT ──────────────────────────────────────────────────
  //
  // An output whose Shows is SCOPES draws the same panels as the desk, full
  // screen. The panels are made of textures on the desk's renderer and an output
  // has a renderer of its own, so the desk draws the scopes into an off-screen
  // target, and the picture is read back and put on the output's own
  // texture (the way the prompter and the overlays cross renderers). A stream or
  // NDI send that mirrors the output draws it the same way on its own renderer.
  // At most about 25 times a second, and at most 1600 pixels wide: the scopes
  // themselves update more slowly than that on a 4K frame.
  // The scopes as a picture, not as the desk's monitor: no buttons, and the
  // panels the desk shows (all of them, or the one SCOPES BIG enlarged). The desk may be drawing its own
  // scopes this frame, so its hit rectangles and its view are put back.
  void drawScopesDisplay(const SDL_Rect& area) {
    SDL_Rect panels[kScopePanelCount];
    std::copy(std::begin(scopesPanelRects_), std::end(scopesPanelRects_), std::begin(panels));
    const SDL_Rect buttons[7] {scopesFreezeBtnRect_, scopesSourceBtnRect_, scopesFalseBtnRect_,
                               scopesSoundBtnRect_, scopesSoundResetBtnRect_, scopesAvSyncBtnRect_,
                               scopesAvSyncResetBtnRect_};
    const MonitorView savedView = monitorView_;
    const bool savedHdr = scopesDrawHdr_;
    monitorView_ = MonitorView::Scopes;
    drawScopesArea(area, true);
    monitorView_ = savedView;
    scopesDrawHdr_ = savedHdr;
    std::copy(std::begin(panels), std::end(panels), std::begin(scopesPanelRects_));
    scopesFreezeBtnRect_ = buttons[0];
    scopesSourceBtnRect_ = buttons[1];
    scopesFalseBtnRect_ = buttons[2];
    scopesSoundBtnRect_ = buttons[3];
    scopesSoundResetBtnRect_ = buttons[4];
    scopesAvSyncBtnRect_ = buttons[5];
    scopesAvSyncResetBtnRect_ = buttons[6];
  }

  struct ScopesBridge { SDL_Texture* shown = nullptr; Uint64 atMs = 0; int w = 0; int h = 0; };
  std::map<std::string, ScopesBridge> scopesBridges_;
  // The desk-side target each size is drawn into, one per size: a single
  // shared one was destroyed and remade on every redraw (about 25 a second)
  // once two consumers of different sizes showed the scopes.
  std::map<std::pair<int, int>, SDL_Texture*> scopesBridgeTargets_;

  void renderScopesIntoOutput(int outputIndex, const SDL_Rect& bounds) {
    OutputRuntime* runtime = runtimeForOutput(outputIndex);
    if (!runtime || !runtime->outputRenderer || !controlRenderer_ || bounds.w <= 0 || bounds.h <= 0) return;
    const int cw = std::min(bounds.w, 1600);
    const int ch = std::max(1, static_cast<int>(std::lround(static_cast<double>(bounds.h) * cw / bounds.w)));
    // One texture per size, so a screen and a smaller window on it do not
    // redraw each other every frame.
    const std::string key = "scopes " + std::to_string(cw) + "x" + std::to_string(ch);
    SDL_Texture* shown = ensureOverlayBridgeTexture(*runtime, key, cw, ch, SDL_PIXELFORMAT_RGBA32);
    if (!shown) return;
    ScopesBridge& bridge = scopesBridges_[std::to_string(outputIndex) + " " + key];
    const Uint64 now = SDL_GetTicks();
    const bool same = bridge.shown == shown && bridge.w == cw && bridge.h == ch;
    if (!same || now - bridge.atMs >= 40) {
      bridge.shown = shown;
      bridge.w = cw;
      bridge.h = ch;
      bridge.atMs = now;
      SDL_Texture*& target = scopesBridgeTargets_[{cw, ch}];
      if (!target) {
        target = deckboyCreateTexture(controlRenderer_, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET, cw, ch);
      }
      if (target) {
        SDL_Texture* savedTarget = SDL_GetRenderTarget(controlRenderer_);
        SDL_Rect savedClip {};
        const bool hadClip = SDL_RenderClipEnabled(controlRenderer_);
        if (hadClip) SDL_GetRenderClipRect(controlRenderer_, &savedClip);
        SDL_SetRenderTarget(controlRenderer_, target);
        SDL_SetRenderClipRect(controlRenderer_, nullptr);
        drawScopesDisplay(SDL_Rect {0, 0, cw, ch});
        SDL_Surface* got = SDL_RenderReadPixels(controlRenderer_, nullptr);
        SDL_SetRenderTarget(controlRenderer_, savedTarget);
        SDL_SetRenderClipRect(controlRenderer_, hadClip ? &savedClip : nullptr);
        if (got) {
          SDL_Surface* rgba = got->format == SDL_PIXELFORMAT_RGBA32 ? got
                              : SDL_ConvertSurface(got, SDL_PIXELFORMAT_RGBA32);
          if (rgba && rgba->w == cw && rgba->h == ch) {
            SDL_UpdateTexture(shown, nullptr, rgba->pixels, rgba->pitch);
          }
          if (rgba && rgba != got) SDL_DestroySurface(rgba);
          SDL_DestroySurface(got);
        }
      }
    }
    SDL_SetTextureBlendMode(shown, SDL_BLENDMODE_NONE);
    const SDL_FRect dst {static_cast<float>(bounds.x), static_cast<float>(bounds.y),
                         static_cast<float>(bounds.w), static_cast<float>(bounds.h)};
    SDL_RenderTexture(runtime->outputRenderer, shown, nullptr, &dst);
  }

  // What the footer says was measured: the wire signal, and which wire.
  static std::string scopesSignalLabel(const ScopesOutcome& outcome) {
    if (outcome.hdr) return "HDR PQ 16-bit";
    if (!outcome.sentDepth) return "RGB 8-bit";
    return std::string(outcome.sentSdi ? "SDI" : "ST 2110") + " YCbCr 4:2:2 " +
           std::to_string(outcome.sentDepth) + "-bit";
  }

  // ── Control ────────────────────────────────────────────────────────────────

  void cycleMonitorView() {
    monitorView_ = monitorView_ == MonitorView::Program ? MonitorView::Scopes
                 : monitorView_ == MonitorView::Scopes ? MonitorView::Both
                                                       : MonitorView::Program;
    scopesBig_ = -1;
    releaseScopesCapture();
    triggerToast(std::string("monitor: ") + monitorViewName(monitorView_));
  }

  void toggleScopeBig(int panel) {
    setScopeBig((scopesBig_ == panel || panel < 0 || panel >= kScopePanelCount) ? -1 : panel);
  }

  // FALSE COLOUR IS MADE BY THE ANALYSER, which only looks again when the
  // picture changes: on a still it would never be made at all. So asking for
  // it asks for a fresh look, the way changing the view already does.
  void setScopeBig(int panel) {
    scopesBig_ = panel;
    const bool wanted = panel == kScopeFalseColour;
    if (wanted && !scopesFalseColourWanted_.load()) {
      scopesFalseColourWanted_ = true;
      releaseScopesCapture();
    }
    scopesFalseColourWanted_ = wanted;
  }

  // A click inside the scope area: FREEZE, or a panel to show alone (and back).
  bool handleScopesClick(int x, int y) {
    if (monitorView_ == MonitorView::Program) return false;
    if (scopesFreezeBtnRect_.w > 0 && pointInRect(x, y, scopesFreezeBtnRect_)) {
      dispatchQuickAction(QuickAction::ScopesFreeze);
      return true;
    }
    if (scopesSourceBtnRect_.w > 0 && pointInRect(x, y, scopesSourceBtnRect_)) {
      dispatchQuickAction(QuickAction::ScopesSourceCycle);
      return true;
    }
    if (scopesFalseBtnRect_.w > 0 && pointInRect(x, y, scopesFalseBtnRect_)) {
      dispatchQuickAction(QuickAction::ScopesToggleBig, kScopeFalseColour);
      return true;
    }
    if (scopesSoundBtnRect_.w > 0 && pointInRect(x, y, scopesSoundBtnRect_)) {
      dispatchQuickAction(QuickAction::ScopesToggleBig, kScopeSound);
      return true;
    }
    if (scopesAvSyncBtnRect_.w > 0 && pointInRect(x, y, scopesAvSyncBtnRect_)) {
      dispatchQuickAction(QuickAction::ScopesToggleBig, kScopeAvSync);
      return true;
    }
    if (scopesAvSyncResetBtnRect_.w > 0 && pointInRect(x, y, scopesAvSyncResetBtnRect_)) {
      resetAvSync();
      triggerToast("A/V sync: measuring again");
      return true;
    }
    if (scopesSoundViewBtnRect_.w > 0 && pointInRect(x, y, scopesSoundViewBtnRect_)) {
      soundSpectrogram_ = !soundSpectrogram_;
      clearSpectrogram();
      return true;
    }
    if (scopesSoundResetBtnRect_.w > 0 && pointInRect(x, y, scopesSoundResetBtnRect_)) {
      resetSoundScope(vuFocusedDeck_.load(std::memory_order_relaxed));
      triggerToast("sound scopes: integrated loudness and true peak start again");
      return true;
    }
    for (int panel = 0; panel < kScopePanelCount; ++panel) {
      if (scopesPanelRects_[panel].w > 0 && pointInRect(x, y, scopesPanelRects_[panel])) {
        dispatchQuickAction(QuickAction::ScopesToggleBig, panel);
        return true;
      }
    }
    return false;
  }

  // SCOPES STATS: the numbers behind the picture, for tests and for anyone
  // checking a signal without looking at the desk.
  std::string scopesStats() {
    namespace s = deckboy::core::scopes;
    ScopesOutcome outcome;
    std::uint64_t serial;
    {
      std::lock_guard<std::mutex> lock(scopesMutex_);
      outcome = scopesLatest_;
      serial = scopesSerial_;
    }
    const std::string state = scopesReadingState(outcome);
    char telemetry[320];
    std::snprintf(telemetry, sizeof(telemetry), " state=%s serial=%llu hz=%.1f age_ms=%.1f picture_hz=%.1f out_hz=%.2f prepare_ms=%.1f capture_ms=%.1f upload_ms=%.1f",
      state == "OUTPUT OFF" ? "off" : toLower(state).c_str(), static_cast<unsigned long long>(serial),
      state == "LIVE" ? scopesUpdateRate() : 0,
      outcome.capturedNs ? (SDL_GetTicksNS() - outcome.capturedNs) / 1000000.0 : -1.0,
      state == "LIVE" ? scopesPictureRate() : 0, scopesOutputHz_,
      outcome.prepareMs, scopesCaptureMs_, scopesUploadMs_);
    if (!outcome.result) return std::string(telemetry + 1) + " no frame yet";
    const s::Result& r = *outcome.result;
    const auto& hist = r.lumaHistogram.bins;
    int lo = -1, hi = -1;
    for (int i = 0; i < static_cast<int>(hist.size()); ++i) {
      if (hist[static_cast<std::size_t>(i)]) { if (lo < 0) lo = i; hi = i; }
    }
    auto hits = [&](s::TargetLevel level) {
      int hit = 0;
      const auto& v = r.vectorscope;
      for (const auto& target : s::vectorTargets(outcome.matrix, level)) {
        std::uint64_t closeBy = 0;
        for (std::size_t row = 0; row < v.height; ++row) {
          for (std::size_t col = 0; col < v.width; ++col) {
            const double cb = v.xRange.low + (col + 0.5) * (v.xRange.high - v.xRange.low) / v.width;
            const double cr = v.yRange.low + (row + 0.5) * (v.yRange.high - v.yRange.low) / v.height;
            if (std::hypot(cb - target.point.cb, cr - target.point.cr) <= 0.012) closeBy += v.bins[row * v.width + col];
          }
        }
        if (static_cast<double>(closeBy) > 0.01 * static_cast<double>(r.validPixels)) ++hit;
      }
      return hit;
    };
    std::uint64_t diamondOut = 0;
    for (const auto& d : r.diamond) {
      diamondOut += d.xExcursions.below + d.xExcursions.above + d.yExcursions.below + d.yExcursions.above;
    }
    // Levels that hold at least 2% of the picture, as %, and how even the
    // histogram is over the bins in use (1.0 for a ramp covering every code).
    std::string peaks;
    std::uint64_t binMin = 0, binMax = 0;
    int binsUsed = 0;
    for (int i = 0; i < static_cast<int>(hist.size()); ++i) {
      const std::uint64_t count = hist[static_cast<std::size_t>(i)];
      if (!count) continue;
      ++binsUsed;
      binMin = binMin ? std::min(binMin, count) : count;
      binMax = std::max(binMax, count);
      if (static_cast<double>(count) >= 0.02 * static_cast<double>(r.validPixels)) {
        char one[16];
        std::snprintf(one, sizeof(one), "%s%.1f", peaks.empty() ? "" : ",",
                      100.0 * (i + 0.5) / static_cast<double>(hist.size()));
        peaks += one;
      }
    }
    bool alarm = false;
    std::string gamut = scopesGamutText(r, alarm);
    if (outcome.hdr) {
      char hdr[64];
      std::snprintf(hdr, sizeof(hdr), "peak_nits=%.0f sdr_white=%d", outcome.peakNits, outcome.hdrWhiteNits);
      gamut = hdr;
    }
    char spread[96];
    std::snprintf(spread, sizeof(spread), " luma_peaks=%s hist_bins=%d hist_ratio=%.2f",
                  peaks.empty() ? "-" : peaks.c_str(), binsUsed,
                  binMin ? static_cast<double>(binMax) / static_cast<double>(binMin) : 0.0);
    char text[400];
    std::snprintf(text, sizeof(text),
                  "output=%d frame=%dx%d pixels=%llu ms=%.1f luma=%.1f..%.1f%% targets75=%d/6 targets100=%d/6 "
                  "diamond_out=%llu signal=%s analyser=%s gpu_ms=%.1f %s",
                  outcome.output + 1, outcome.width, outcome.height,
                  static_cast<unsigned long long>(r.validPixels), outcome.analysisMs,
                  lo < 0 ? 0.0 : 100.0 * lo / std::max<std::size_t>(1, hist.size() - 1),
                  hi < 0 ? 0.0 : 100.0 * hi / std::max<std::size_t>(1, hist.size() - 1),
                  hits(s::TargetLevel::Percent75), hits(s::TargetLevel::Percent100),
                  static_cast<unsigned long long>(diamondOut),
                  outcome.hdr ? "pq16"
                    : outcome.sentDepth ? (outcome.sentDepth == 10 ? "ycbcr422-10" : "ycbcr422-8") : "rgb8",
                  outcome.gpu ? "gpu" : "cpu", outcome.gpuMs, gamut.c_str());
    return std::string(text) + spread + telemetry;
  }
