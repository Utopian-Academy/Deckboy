// The A/V SYNC analyser: one flash in the picture, one 1 kHz burst in the
// sound, and the gap between them. Shared by the desk (Scopes > A/V SYNC) and
// Pocket (its A/V SYNC view), so the two read alike.
//
// The caller times both halves on ONE clock (SDL_GetTicksNS): each picture
// as it goes up, with its mean brightness (addPicture); the sound as the
// device played it, with the time its last sample played (addSound, from
// the engine's tap, which releases samples only once they have played). A
// flash is the brightness rising through the middle of what the picture has
// done for three seconds, by a real margin. A burst is 1 kHz rising out of
// the noise, found in 10 ms Hann windows every 2 ms; its edge is the first
// window at half its peak, where the tone fills half the window. Each flash
// is paired with the burst nearest it within half a second, once both can
// have arrived; + is sound late.
//
// CALIBRATION: a receiving end's own input path (a capture card, a camera
// and microphone) has an offset of its own, audio and video being buffered
// differently. Play a source known to be in sync through just that path,
// calibrate (the median then is the path's own offset), and every reading
// after has it taken off: what is left is the chain.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <string>
#include <utility>
#include <vector>

namespace deckboy::core {

class AvSyncAnalyser {
 public:
  struct Reading {
    int count = 0;
    double median = 0, last = 0, lo = 0, hi = 0;   // with the calibration taken off
  };

  explicit AvSyncAnalyser(int sampleRate = 48000) : rate_(sampleRate) {}

  void reset() {
    mono_.clear();
    monoEndNs_ = 0;
    floorDb_ = -120.0;
    toneOn_ = false;
    toneWindows_.clear();
    flashNs_.clear();
    burstNs_.clear();
    offsetsMs_.clear();
    luma_.clear();
    flashOn_ = false;
    lastFlashNs_ = lastBurstNs_ = 0;
    flashes_ = bursts_ = 0;
  }

  // A picture as it went up, and its mean brightness (0..255).
  void addPicture(std::uint64_t atNs, float luma) {
    luma_.push_back({atNs, luma});
    while (!luma_.empty() && luma_.front().first + 3000000000ull < atNs) luma_.pop_front();
    float lo = 255.0f, hi = 0.0f;
    for (const auto& [t, v] : luma_) {
      lo = std::min(lo, v);
      hi = std::max(hi, v);
    }
    if (hi - lo < 40.0f) return;
    if (!flashOn_ && luma >= lo + (hi - lo) * 0.5f) {
      flashOn_ = true;
      flashNs_.push_back(atNs);
      lastFlashNs_ = atNs;
      ++flashes_;
    } else if (flashOn_ && luma < lo + (hi - lo) * 0.3f) {
      flashOn_ = false;
    }
  }

  // Interleaved stereo s16 that has just played; endNs is when its last sample did.
  void addSound(const std::int16_t* stereo, std::size_t frames, std::uint64_t endNs) {
    constexpr int kWindow = 480, kHop = 96;
    for (std::size_t i = 0; i < frames; ++i) {
      mono_.push_back(0.5f * (static_cast<float>(stereo[i * 2]) + static_cast<float>(stereo[i * 2 + 1])));
    }
    monoEndNs_ = endNs;
    if (hann_.empty()) {
      hann_.resize(kWindow);
      for (int i = 0; i < kWindow; ++i) hann_[static_cast<std::size_t>(i)] = 0.5 - 0.5 * std::cos(6.283185307179586 * i / (kWindow - 1));
    }
    const double coeff = 2.0 * std::cos(6.283185307179586 * 1000.0 / rate_);
    std::size_t start = 0;
    while (mono_.size() - start >= static_cast<std::size_t>(kWindow)) {
      double s1 = 0.0, s2 = 0.0;
      for (int i = 0; i < kWindow; ++i) {
        const double v = mono_[start + static_cast<std::size_t>(i)] * hann_[static_cast<std::size_t>(i)] + coeff * s1 - s2;
        s2 = s1;
        s1 = v;
      }
      const double power = s1 * s1 + s2 * s2 - coeff * s1 * s2;
      const double amp = 2.0 * std::sqrt(std::max(0.0, power)) / (kWindow * 0.5);
      const double db = 20.0 * std::log10(std::max(1e-9, amp / 32768.0));
      const double fromEnd = static_cast<double>(mono_.size() - start) - kWindow * 0.5;
      const std::uint64_t centre = monoEndNs_ - static_cast<std::uint64_t>(std::max(0.0, fromEnd) / rate_ * 1e9);
      floorDb_ = db < floorDb_ ? db : floorDb_ + 0.02;   // down at once, up slowly
      if (!toneOn_ && db > std::max(floorDb_ + 20.0, -60.0)) {
        toneOn_ = true;
        toneWindows_.clear();
      }
      if (toneOn_) {
        toneWindows_.push_back({centre, db});
        double peak = -200.0;
        for (const auto& w : toneWindows_) peak = std::max(peak, w.second);
        if (db < peak - 20.0 || toneWindows_.size() > 400) {
          for (const auto& w : toneWindows_) {
            if (w.second >= peak - 6.0) {
              burstNs_.push_back(w.first);
              lastBurstNs_ = w.first;
              ++bursts_;
              break;
            }
          }
          toneOn_ = false;
          toneWindows_.clear();
        }
      }
      start += kHop;
    }
    mono_.erase(mono_.begin(), mono_.begin() + static_cast<std::ptrdiff_t>(start));
  }

  // Pair what has arrived: a flash and the burst nearest it, half a second either way.
  void pair(std::uint64_t nowNs) {
    while (!flashNs_.empty() && flashNs_.front() + 600000000ull < nowNs) {
      const std::uint64_t flash = flashNs_.front();
      flashNs_.pop_front();
      auto best = burstNs_.end();
      double bestGap = 0.5e9;
      for (auto it = burstNs_.begin(); it != burstNs_.end(); ++it) {
        const double gap = std::abs(static_cast<double>(*it) - static_cast<double>(flash));
        if (gap < bestGap) {
          bestGap = gap;
          best = it;
        }
      }
      if (best != burstNs_.end()) {
        offsetsMs_.push_back((static_cast<double>(*best) - static_cast<double>(flash)) / 1e6);
        if (offsetsMs_.size() > 30) offsetsMs_.pop_front();
        burstNs_.erase(best);
      }
    }
    while (!burstNs_.empty() && burstNs_.front() + 2000000000ull < nowNs) burstNs_.pop_front();
  }

  Reading reading() const {
    Reading r;
    r.count = static_cast<int>(offsetsMs_.size());
    if (!r.count) return r;
    std::vector<double> v(offsetsMs_.begin(), offsetsMs_.end());
    r.last = v.back() - calibrationMs_;
    std::sort(v.begin(), v.end());
    r.median = v[v.size() / 2] - calibrationMs_;
    r.lo = v.front() - calibrationMs_;
    r.hi = v.back() - calibrationMs_;
    return r;
  }
  // Each reading, oldest first, with the calibration taken off.
  std::vector<double> readings() const {
    std::vector<double> v;
    for (double ms : offsetsMs_) v.push_back(ms - calibrationMs_);
    return v;
  }

  // The median as it stands becomes the input path's own offset. False
  // (nothing changed) with fewer than five readings to take it from.
  bool calibrate() {
    if (offsetsMs_.size() < 5) return false;
    std::vector<double> v(offsetsMs_.begin(), offsetsMs_.end());
    std::sort(v.begin(), v.end());
    calibrationMs_ = v[v.size() / 2];
    offsetsMs_.clear();
    return true;
  }
  void setCalibration(double ms) { calibrationMs_ = std::clamp(ms, -1000.0, 1000.0); }
  double calibration() const { return calibrationMs_; }

  int flashes() const { return flashes_; }
  int bursts() const { return bursts_; }
  std::uint64_t lastFlashNs() const { return lastFlashNs_; }
  std::uint64_t lastBurstNs() const { return lastBurstNs_; }

  // The published limits, + = sound late.
  static const char* verdict(double ms) {
    if (ms >= -40.0 && ms <= 60.0) return "within EBU R37";
    if (ms >= -45.0 && ms <= 125.0) return "outside EBU R37, not detectable (BT.1359)";
    if (ms >= -90.0 && ms <= 185.0) return "detectable, still acceptable (BT.1359)";
    return "not acceptable (BT.1359)";
  }
  static bool withinR37(double ms) { return ms >= -40.0 && ms <= 60.0; }

  // The remote's one-line reading (SCOPES AVSYNC on the desk, AVSYNC on Pocket).
  std::string status(int deck, std::uint64_t nowNs) const {
    const Reading r = reading();
    auto age = [&](std::uint64_t at) { return at ? static_cast<double>(nowNs - std::min(nowNs, at)) / 1e9 : -1.0; };
    char text[360];
    std::snprintf(text, sizeof(text),
                  "deck=%d measurements=%d median=%+.1f last=%+.1f min=%+.1f max=%+.1f calibration=%+.1f "
                  "flashes=%d bursts=%d flash_age=%.1f burst_age=%.1f verdict=\"%s\"",
                  deck, r.count, r.median, r.last, r.lo, r.hi, calibrationMs_, flashes_, bursts_, age(lastFlashNs_),
                  age(lastBurstNs_), r.count ? verdict(r.median) : "no reading yet");
    return text;
  }

 private:
  int rate_;
  std::vector<double> hann_;
  std::vector<float> mono_;
  std::uint64_t monoEndNs_ = 0;
  double floorDb_ = -120.0;
  bool toneOn_ = false;
  std::vector<std::pair<std::uint64_t, double>> toneWindows_;
  std::deque<std::uint64_t> flashNs_, burstNs_;
  std::deque<double> offsetsMs_;
  std::deque<std::pair<std::uint64_t, float>> luma_;
  bool flashOn_ = false;
  std::uint64_t lastFlashNs_ = 0, lastBurstNs_ = 0;
  int flashes_ = 0, bursts_ = 0;
  double calibrationMs_ = 0.0;
};

// A picture's mean brightness on a 64 x 36 grid: RGBA as it is, NV12 from
// its Y plane. False for anything else (a frame still on the card: the
// caller brings it down first).
inline bool avSyncPictureLuma(const std::uint8_t* pixels, std::size_t bytes, int width, int height, bool nv12,
                              float& luma) {
  if (width <= 0 || height <= 0 || !pixels) return false;
  const int stepX = std::max(1, width / 64), stepY = std::max(1, height / 36);
  double sum = 0.0;
  int n = 0;
  if (!nv12) {
    if (bytes < static_cast<std::size_t>(width) * height * 4) return false;
    for (int y = 0; y < height; y += stepY) {
      const std::uint8_t* row = pixels + static_cast<std::size_t>(y) * width * 4;
      for (int x = 0; x < width; x += stepX, ++n) {
        const std::uint8_t* p = row + static_cast<std::size_t>(x) * 4;
        sum += 0.2126 * p[0] + 0.7152 * p[1] + 0.0722 * p[2];
      }
    }
  } else {
    if (bytes < static_cast<std::size_t>(width) * height) return false;
    for (int y = 0; y < height; y += stepY) {
      const std::uint8_t* row = pixels + static_cast<std::size_t>(y) * width;
      for (int x = 0; x < width; x += stepX, ++n) sum += row[x];
    }
  }
  if (!n) return false;
  luma = static_cast<float>(sum / n);
  return true;
}

}  // namespace deckboy::core
