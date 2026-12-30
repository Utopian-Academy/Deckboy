// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Pure Art-Net ingress and low-resolution pixel mapping. Neither receiver
// nor parser can issue transport commands: only the explicitly routed
// trigger branch produces an edge. This code is also used by the real socket.
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace deckboy::dmx {

inline constexpr int kArtUniverseMax = 32767;
inline constexpr int kSlots = 512;
inline constexpr int kMaxSide = 64;
inline constexpr std::uint8_t kTriggerThreshold = 127;

enum class ArtPacketKind { Dmx, Sync };
struct ArtPacket {
  ArtPacketKind kind = ArtPacketKind::Dmx;
  int universe = 0;
  std::uint8_t sequence = 0;
  std::span<const std::uint8_t> slots;
};

// Art-Net 4: exact identifier, little-endian opcode, big-endian version and
// length, 15-bit Port-Address. Never silently truncate a declared payload:
// a malformed packet must not manufacture an edge or half-update a picture.
inline std::optional<ArtPacket> parseArtPacket(std::span<const std::uint8_t> bytes) {
  if (bytes.size() < 12 || std::memcmp(bytes.data(), "Art-Net\0", 8) != 0 ||
      ((unsigned(bytes[10]) << 8) | bytes[11]) < 14) {
    return std::nullopt;
  }
  const unsigned op = unsigned(bytes[8]) | (unsigned(bytes[9]) << 8);
  if (op == 0x5200 && bytes.size() == 14) {
    return ArtPacket {ArtPacketKind::Sync, 0, 0, {}};
  }
  if (op != 0x5000 || bytes.size() < 18 || (bytes[15] & 0x80)) return std::nullopt;
  const std::size_t count = (std::size_t(bytes[16]) << 8) | bytes[17];
  if (count < 2 || count > kSlots || count % 2 || bytes.size() != 18 + count) return std::nullopt;
  return ArtPacket {ArtPacketKind::Dmx, int(bytes[14]) | (int(bytes[15]) << 8),
                    bytes[12], bytes.subspan(18, count)};
}

// THE TRIGGERS READ WHAT THEY ALWAYS READ. Lighting desks and small controllers
// already fire cues with packets the strict reader above refuses: an odd
// number of channels, a length that is wrong, no protocol version. A picture
// must not be built from those, but a cue they fired yesterday has to fire
// today. Never used for a universe that carries pixels.
inline std::optional<ArtPacket> parseTriggerPacket(std::span<const std::uint8_t> bytes) {
  if (bytes.size() < 18 || std::memcmp(bytes.data(), "Art-Net\0", 8) != 0 ||
      (unsigned(bytes[8]) | (unsigned(bytes[9]) << 8)) != 0x5000) {
    return std::nullopt;
  }
  const std::size_t declared = (std::size_t(bytes[16]) << 8) | bytes[17];
  const std::size_t count = std::min({declared, std::size_t(kSlots), bytes.size() - 18});
  return ArtPacket {ArtPacketKind::Dmx, int(bytes[14]) | (int(bytes[15] & 0x7f) << 8),
                    bytes[12], bytes.subspan(18, count)};
}

enum class PixelOrder { RGB, GRB, RGBW };
struct PixelMap {
  int width = 1, height = 1;
  int firstUniverse = 0, firstChannel = 1;   // one-based channel, zero-based Art-Net Port-Address
  PixelOrder order = PixelOrder::RGB;
  bool serpentine = false;
  bool synchronized = false;   // wait for ArtSync; never publish partial cohort
  std::uint32_t source = 0;     // pinned IPv4, host byte order; zero invalid for pixel input
};

struct PixelAddress {
  int universe = 0, slot = 0;   // zero-based slot
};

struct Mapping {
  PixelMap config;
  std::vector<PixelAddress> pixels;    // indexed by raster position, not wire order
  std::vector<int> needed;            // max slot needed (exclusive) per consecutive universe
  int channels = 3;
  bool contains(int universe) const {
    return universe >= config.firstUniverse &&
           universe - config.firstUniverse < static_cast<int>(needed.size());
  }
};

// Pixels never straddle a universe boundary. For RGB the last two channels
// of a full universe are unused (170 pixels); RGBW packs 128. A start slot
// too late to contain even one pixel is rejected, not moved silently.
inline std::optional<Mapping> makeMapping(const PixelMap& cfg) {
  if (cfg.width < 1 || cfg.width > kMaxSide || cfg.height < 1 || cfg.height > kMaxSide ||
      cfg.firstUniverse < 0 || cfg.firstUniverse > kArtUniverseMax || cfg.source == 0 ||
      (cfg.order != PixelOrder::RGB && cfg.order != PixelOrder::GRB && cfg.order != PixelOrder::RGBW)) {
    return std::nullopt;
  }
  Mapping m;
  m.config = cfg;
  m.channels = cfg.order == PixelOrder::RGBW ? 4 : 3;
  if (cfg.firstChannel < 1 || cfg.firstChannel > kSlots - m.channels + 1) return std::nullopt;
  m.pixels.resize(static_cast<std::size_t>(cfg.width) * cfg.height);
  int universe = cfg.firstUniverse, slot = cfg.firstChannel - 1;
  m.needed.push_back(0);
  for (int y = 0; y < cfg.height; ++y) {
    for (int col = 0; col < cfg.width; ++col) {
      if (slot + m.channels > kSlots) {
        if (++universe > kArtUniverseMax) return std::nullopt;
        slot = 0;
        m.needed.push_back(0);
      }
      const int x = cfg.serpentine && y % 2 ? cfg.width - col - 1 : col;
      m.pixels[static_cast<std::size_t>(y) * cfg.width + x] = {universe, slot};
      slot += m.channels;
      m.needed.back() = slot;
    }
  }
  return m;
}

struct PixelFrame {
  int width = 0, height = 0;
  std::uint64_t generation = 0;
  std::uint64_t publishedAtMs = 0;
  std::vector<std::uint8_t> rgba;
};

// Per-source, per-universe sequence. 0 means sequencing disabled in Art-Net.
// Nonzero values cycle over 1..255: 255->1 is forward, a late or duplicate
// datagram cannot replace the newer slots. Reset after idle (> 5s lets an
// unchanged Art-Net sender retransmit), or an explicitly unsequenced packet.
inline bool freshArtSequence(std::uint8_t old, std::uint8_t next) {
  if (!old || !next) return true;
  const int delta = (int(next) - int(old) + 255) % 255;
  return delta > 0 && delta <= 127;
}

class PixelAssembler {
 public:
  explicit PixelAssembler(Mapping m) : map_(std::move(m)), data_(map_.needed.size()) {}
  bool contains(int universe) const { return map_.contains(universe); }
  const Mapping& mapping() const { return map_; }
  std::shared_ptr<const PixelFrame> latest() const { return latest_; }
  // True only when a new immutable complete raster was published.
  bool ingest(const ArtPacket& packet, std::uint32_t source, std::uint64_t nowMs) {
    if (source != map_.config.source) return false;
    if (packet.kind == ArtPacketKind::Sync) {
      if (!map_.config.synchronized) return false;
      const bool published = completeWithin(nowMs) && publish(nowMs);
      // A lost universe in this sync epoch cannot be borrowed by the next.
      clearCohort();
      return published;
    }
    if (!contains(packet.universe)) return false;
    const auto i = static_cast<std::size_t>(packet.universe - map_.config.firstUniverse);
    Universe& u = data_[i];
    if (packet.slots.size() < static_cast<std::size_t>(map_.needed[i])) return false;
    if (u.seen && nowMs >= u.atMs && nowMs - u.atMs <= 5000 &&
        !freshArtSequence(u.sequence, packet.sequence)) return false;
    if (cohortStart_ && nowMs >= *cohortStart_ && nowMs - *cohortStart_ > kCohortMs) clearCohort();
    if (!cohortStart_) cohortStart_ = nowMs;
    std::copy_n(packet.slots.begin(), map_.needed[i], u.slots.begin());
    u.sequence = packet.sequence;
    u.atMs = nowMs;
    u.seen = true;
    u.fresh = true;
    return !map_.config.synchronized && completeWithin(nowMs) && publish(nowMs);
  }

 private:
  // Receiver MVP holds the last complete frame. The bounded cohort prevents
  // a damaged/incomplete multi-universe frame from mixing with an arbitrarily
  // old universe. Sync mode additionally enforces explicit frame boundaries.
  static constexpr std::uint64_t kCohortMs = 50;
  struct Universe {
    std::array<std::uint8_t, kSlots> slots {};
    std::uint64_t atMs = 0;
    std::uint8_t sequence = 0;
    bool seen = false, fresh = false;
  };
  bool completeWithin(std::uint64_t nowMs) const {
    return cohortStart_ && nowMs >= *cohortStart_ && nowMs - *cohortStart_ <= kCohortMs &&
      std::all_of(data_.begin(), data_.end(), [](const Universe& u) { return u.fresh; });
  }
  void clearCohort() {
    for (auto& u : data_) u.fresh = false;
    cohortStart_.reset();
  }
  bool publish(std::uint64_t nowMs) {
    auto f = std::make_shared<PixelFrame>();
    f->width = map_.config.width;
    f->height = map_.config.height;
    f->generation = ++generation_;
    f->publishedAtMs = nowMs;
    f->rgba.resize(map_.pixels.size() * 4);
    for (std::size_t p = 0; p < map_.pixels.size(); ++p) {
      const auto& a = map_.pixels[p];
      const auto& v = data_[static_cast<std::size_t>(a.universe - map_.config.firstUniverse)].slots;
      const auto slot = static_cast<std::size_t>(a.slot);
      const bool grb = map_.config.order == PixelOrder::GRB;
      const unsigned white = map_.config.order == PixelOrder::RGBW ? unsigned(v[slot + 3]) : 0u;
      // Explicit uncalibrated display preview: saturating additive white,
      // NOT a colourimetric fixture simulation or a gamma conversion.
      auto addWhite = [white](unsigned c) { return static_cast<std::uint8_t>(std::min(c + white, 255u)); };
      f->rgba[4*p]     = addWhite(v[slot + (grb ? 1 : 0)]);
      f->rgba[4*p + 1] = addWhite(v[slot + (grb ? 0 : 1)]);
      f->rgba[4*p + 2] = addWhite(v[slot + 2]);
      f->rgba[4*p + 3] = 255;
    }
    latest_ = std::move(f);
    clearCohort();
    return true;
  }
  Mapping map_;
  std::vector<Universe> data_;
  std::optional<std::uint64_t> cohortStart_;
  std::uint64_t generation_ = 0;
  std::shared_ptr<const PixelFrame> latest_;
};

struct RouteConfig {
  bool triggers = true;
  int triggerUniverse = -1;    // legacy any-universe only while no pixels are configured
  std::uint32_t triggerSource = 0;   // optional pinned IPv4
  std::optional<PixelMap> pixels;
};

struct Trigger {
  int channel = 0;
  std::uint8_t value = 0;
};

// One listener, two disjoint routes. Pixel universes are consumed even from
// the wrong source or on duplicate/malformed data; NEVER fall through to the
// transport trigger state. A pixel configuration with legacy any-universe or
// overlapping trigger route is refused before the socket is started.
class ArtNetIngress {
 public:
  bool configure(const RouteConfig& cfg) {
    cfg_ = {};
    cfg_.triggers = false;   // fail closed on every invalid configuration
    pixels_.reset();
    last_.fill(0);
    if (cfg.triggerUniverse < -1 || cfg.triggerUniverse > kArtUniverseMax) return false;
    if (cfg.pixels) {
      auto m = makeMapping(*cfg.pixels);
      if (!m || (cfg.triggers && (cfg.triggerUniverse < 0 || m->contains(cfg.triggerUniverse)))) return false;
      pixels_.emplace(std::move(*m));
    }
    cfg_ = cfg;
    return true;
  }

  template<class EventSink>
  bool ingest(std::span<const std::uint8_t> bytes, std::uint32_t source, std::uint64_t nowMs,
              EventSink&& event) {
    auto packet = parseArtPacket(bytes);
    if (!packet) {
      packet = parseTriggerPacket(bytes);
      if (!packet || (pixels_ && pixels_->contains(packet->universe))) return false;
    }
    if (packet->kind == ArtPacketKind::Sync ||
        (pixels_ && pixels_->contains(packet->universe))) {
      return pixels_ && pixels_->ingest(*packet, source, nowMs);
    }
    if (!cfg_.triggers || (cfg_.triggerUniverse >= 0 && cfg_.triggerUniverse != packet->universe) ||
        (cfg_.triggerSource != 0 && cfg_.triggerSource != source)) return false;
    // Keep legacy trigger semantics (including >=127 and nonzero values) for
    // valid, existing trigger-only traffic. Pixel data has no path here.
    for (std::size_t ch = 0; ch < last_.size(); ++ch) {
      const auto value = ch < packet->slots.size() ? packet->slots[ch] : std::uint8_t{0};
      if ((ch < 8 && last_[ch] < kTriggerThreshold && value >= kTriggerThreshold) ||
          (ch >= 8 && value > 0 && value != last_[ch])) event(Trigger {static_cast<int>(ch) + 1, value});
      last_[ch] = value;
    }
    return false;
  }

  std::shared_ptr<const PixelFrame> latest() const { return pixels_ ? pixels_->latest() : nullptr; }

 private:
  RouteConfig cfg_ {false, -1, 0, {}};
  std::optional<PixelAssembler> pixels_;
  std::array<std::uint8_t, 10> last_ {};
};

}  // namespace deckboy::dmx
