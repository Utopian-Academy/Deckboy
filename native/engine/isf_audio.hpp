// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
#pragma once

// Demand-only stereo spectrum for ISF's audioFFT texture. No FFT or heap
// work on the audio tap; the desk publishes at most one snapshot per tick.
// Readers pin immutable snapshots, including across the full/desk dispatch.
#include "engine/isf.hpp"
#include "core/audio_effects.hpp"
#include <array>
#include <atomic>
#include <complex>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <mutex>
#include <new>

namespace deckboy::isf {
inline constexpr std::size_t kSpectrumFrames = 1024;
inline constexpr unsigned kSpectrumWidth = kMaxAudioFftWidth;
inline constexpr unsigned kSpectrumChannels = 2;
inline constexpr std::size_t kSpectrumTextureBytes = kSpectrumWidth * kSpectrumChannels * 4;
inline constexpr std::uint64_t kSpectrumFreshMs = 150;
inline constexpr std::uint64_t kSpectrumWantedMs = 1000;

struct SpectrumPcm {
  std::array<std::int16_t, kSpectrumFrames * 2> samples {};
  std::size_t frames = 0;
  std::uint64_t revision = 0;
};

// Bounded history, protected by the EXISTING VU mutex for the playlist's
// audio tap; the live input writes/reads its own history on the desk thread.
class SpectrumHistory {
 public:
  void clear() {
    frames_ = 0; owner_ = -1; at_ = 0; ++revision_;
  }
  void push(const std::int16_t* samples, std::size_t frames, int owner, std::uint64_t now) {
    if (!samples || !frames) return;
    if (owner != owner_ || now < at_ || now - at_ > kSpectrumFreshMs) clear();
    owner_ = owner; at_ = now; ++revision_;
    if (frames >= kSpectrumFrames) {
      const auto offset = (frames - kSpectrumFrames) * 2;
      std::memcpy(samples_.data(), samples + offset, samples_.size() * sizeof(std::int16_t));
      frames_ = kSpectrumFrames;
      return;
    }
    const std::size_t keep = std::min(frames_, kSpectrumFrames - frames);
    std::memmove(samples_.data(), samples_.data() + (frames_ - keep) * 2, keep * 2 * sizeof(std::int16_t));
    std::memcpy(samples_.data() + keep * 2, samples, frames * 2 * sizeof(std::int16_t));
    frames_ = keep + frames;
  }
  SpectrumPcm read(int owner, std::uint64_t now) const {
    SpectrumPcm out;
    if (owner != owner_ || !frames_ || now < at_ || now - at_ > kSpectrumFreshMs) return out;
    out.frames = frames_;
    out.revision = revision_;
    std::copy_n(samples_.data(), frames_ * 2, out.samples.data());
    return out;
  }
 private:
  std::array<std::int16_t, kSpectrumFrames * 2> samples_ {};
  std::size_t frames_ = 0;
  int owner_ = -1;
  std::uint64_t revision_ = 0, at_ = 0;
};

// 513 linear-frequency amplitudes, including DC and Nyquist. The engine is
// 48 kHz; each channel is independent, not a mono mix with phase cancellation.
struct SpectrumFrame {
  std::uint64_t serial = 0;
  std::array<std::array<float, kSpectrumFrames / 2 + 1>, 2> bins {};
};

inline void calculateSpectrum(const SpectrumPcm& pcm, SpectrumFrame& out,
                              std::array<std::complex<double>, kSpectrumFrames>& scratch) {
  static const auto hann = [] {
    std::array<double, kSpectrumFrames> w {};
    for (std::size_t i = 0; i < w.size(); ++i)
      w[i] = 0.5 - 0.5 * std::cos(6.283185307179586 * static_cast<double>(i) / (w.size() - 1));
    return w;
  }();
  const std::size_t n = std::min(pcm.frames, kSpectrumFrames);
  const std::size_t begin = (kSpectrumFrames - n) / 2;
  double windowSum = 0.0;
  for (std::size_t i = begin; i < begin + n; ++i) windowSum += hann[i];
  for (unsigned ch = 0; ch < kSpectrumChannels; ++ch) {
    out.bins[ch].fill(0.0f);
    if (!n || windowSum <= 0) continue;
    scratch.fill({});
    for (std::size_t i = 0; i < n; ++i)
      scratch[begin + i] = static_cast<double>(pcm.samples[i * 2 + ch]) * hann[begin + i] / 32768.0;
    audiofx::fftInPlace(scratch);
    for (std::size_t i = 0; i <= kSpectrumFrames / 2; ++i) {
      const double gain = (i == 0 || i == kSpectrumFrames / 2) ? 1.0 : 2.0;
      out.bins[ch][i] = static_cast<float>(std::clamp(std::abs(scratch[i]) * gain / windowSum, 0.0, 1.0));
    }
  }
}

// RGBA8 is a deliberate bounded precision choice (ISF permits it). Frequency
// groups pool peaks, including Nyquist; MAX=1 is the strongest band. R=G=B,
// alpha=1, first row left, second right. Missing audio is opaque black.
inline void spectrumTexture(const SpectrumFrame* frame, unsigned width,
                            std::array<std::uint8_t, kSpectrumTextureBytes>& out) {
  if (!width || width > kSpectrumWidth) return;
  constexpr unsigned bins = static_cast<unsigned>(kSpectrumFrames / 2 + 1);
  for (unsigned ch = 0; ch < 2; ++ch) {
    for (unsigned x = 0; x < width; ++x) {
      float peak = 0.0f;
      if (frame) {
        for (unsigned i = x * bins / width; i < (x + 1) * bins / width; ++i) {
          const float v = frame->bins[ch][i];
          if (std::isfinite(v)) peak = std::max(peak, v);
        }
      }
      const auto u = static_cast<std::uint8_t>(std::lround(std::clamp(peak, 0.0f, 1.0f) * 255.0f));
      const std::size_t offset = (static_cast<std::size_t>(ch) * width + x) * 4;
      out[offset] = out[offset + 1] = out[offset + 2] = u;
      out[offset + 3] = 255;
    }
  }
}

// A pending upload must not make a changed TAKE or a resized output look
// like its preceding picture has actually been drawn.
inline bool retainBusySpectrumImage(bool valid, std::uint64_t heldGeneration,
                                    int heldW, int heldH, std::uint64_t requestedGeneration,
                                    int requestedW, int requestedH) {
  return valid && requestedGeneration != 0 && heldGeneration == requestedGeneration &&
         heldW == requestedW && heldH == requestedH;
}

// The sole publisher runs on the desk thread. A bounded pool means a renderer
// retaining old frames cannot cause allocation or mutate a referenced frame.
// In the busy case skip one publish; silence still clears the public pointer.
class SpectrumHub {
 public:
  std::shared_ptr<const SpectrumFrame> request() {
    // The ordinary app spends nothing calculating if no shader asks.
    asked_.store(true, std::memory_order_relaxed);
    std::lock_guard<std::mutex> lock(mutex_);
    return latest_;
  }
  bool begin(std::uint64_t now) {
    if (asked_.exchange(false, std::memory_order_relaxed)) {
      lastAsked_ = now;
      seenAsk_ = true;
    }
    const bool active = seenAsk_ && now >= lastAsked_ && now - lastAsked_ < kSpectrumWantedMs;
    wanted_.store(active, std::memory_order_relaxed);
    if (!active && lastSource_ != -1) publish({}, -1);
    return active;
  }
  bool wanted() const { return wanted_.load(std::memory_order_relaxed); }
  void publish(const SpectrumPcm& pcm, int source) {
    // Source distinguishes focused playlist index and explicit live input.
    if (!pcm.frames) {
      std::lock_guard<std::mutex> lock(mutex_);
      latest_.reset();
      lastSource_ = -1; lastRevision_ = 0;
      return;
    }
    if (source == lastSource_ && pcm.revision == lastRevision_) return;
    // First requested PCM initializes the whole small pool ONCE, outside the
    // reader mutex. Steady-state audio frames never allocate, including when
    // several outputs retain old snapshots. Memory pressure degrades to a
    // smaller pool (or silence) instead of throwing on the desk thread.
    if (!poolInitialized_) {
      for (auto& p : pool_) {
        try { p = std::make_shared<SpectrumFrame>(); }
        catch (const std::bad_alloc&) { break; }
      }
      poolInitialized_ = true;
    }
    std::shared_ptr<SpectrumFrame> next;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      for (auto& p : pool_) {
        if (p && p.use_count() == 1) { next = p; break; }
      }
    }
    if (!next) {
      if (source != lastSource_) {
        std::lock_guard<std::mutex> lock(mutex_);
        latest_.reset();
        lastSource_ = -1; lastRevision_ = 0;
      }
      return;
    }
    next->serial = ++serial_;
    calculateSpectrum(pcm, *next, scratch_);
    {
      std::lock_guard<std::mutex> lock(mutex_);
      latest_ = std::move(next);
      lastSource_ = source; lastRevision_ = pcm.revision;
    }
  }
 private:
  std::atomic<bool> asked_ {false}, wanted_ {false};
  bool seenAsk_ = false, poolInitialized_ = false;
  std::uint64_t lastAsked_ = 0, lastRevision_ = 0, serial_ = 0;
  int lastSource_ = -1;
  std::mutex mutex_;
  std::array<std::shared_ptr<SpectrumFrame>, 16> pool_ {};
  std::shared_ptr<const SpectrumFrame> latest_;
  std::array<std::complex<double>, kSpectrumFrames> scratch_ {};
};
inline SpectrumHub& spectrumHub() { static SpectrumHub hub; return hub; }

}  // namespace deckboy::isf
