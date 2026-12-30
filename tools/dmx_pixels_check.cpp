// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/dmx_pixels.hpp"
#include "platform/artnet_bridge.hpp"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <thread>
#include <vector>

using namespace deckboy::dmx;
using deckboy::platform::ArtNetBridge;
using deckboy::platform::buildArtDmxPacket;

namespace {
int fails = 0, checks = 0;
void check(bool ok, const char* what) {
  ++checks;
  std::printf("%s %s\n", ok ? "ok" : "FAIL", what);
  if (!ok) ++fails;
}
constexpr std::uint32_t kLoop = 0x7f000001u;
constexpr std::uint32_t kOther = 0x7f000002u;

PixelMap map(int w, int h, int u, PixelOrder order = PixelOrder::RGB) {
  PixelMap p;
  p.width = w;
  p.height = h;
  p.firstUniverse = u;
  p.order = order;
  p.source = kLoop;
  return p;
}
std::vector<std::uint8_t> syncPacket() {
  return {'A','r','t','-','N','e','t',0,0,0x52,0,14,0,0};
}
std::vector<std::uint8_t> fill(int count, std::uint8_t value) {
  return std::vector<std::uint8_t>(static_cast<std::size_t>(count), value);
}
template<class F> bool until(F f) {
  for (int i = 0; i < 200; ++i) {
    if (f()) return true;
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  return f();
}
bool pixel(const std::shared_ptr<const PixelFrame>& f, std::size_t at, int r, int g, int b) {
  return f && 4*at + 3 < f->rgba.size() && f->rgba[4*at] == r &&
    f->rgba[4*at+1] == g && f->rgba[4*at+2] == b && f->rgba[4*at+3] == 255;
}

void pure() {
  const std::array<std::string_view,8> operands {"127.0.0.1","3","2","12","1","GRB","SERPENTINE","SYNC"};
  const auto config = parsePixelRoute(operands);
  check(config && config->source == kLoop && config->width == 3 && config->height == 2 &&
        config->firstUniverse == 12 && config->order == PixelOrder::GRB &&
        config->serpentine && config->synchronized, "local commissioning parses exact bounded route");
  auto bad = operands; bad[0] = "127.0.0.1/24";
  check(!parsePixelRoute(bad), "source pin must be literal unicast, not a subnet");
  bad=operands; bad[0]="239.1.1.1"; check(!parsePixelRoute(bad), "multicast source pin refused");
  bad=operands; bad[1]="3garbage"; check(!parsePixelRoute(bad), "partial numeric input refused");
  bad=operands; bad[1]="65"; check(!parsePixelRoute(bad), "unbounded raster refused");
  bad=operands; bad[3]="32768"; check(!parsePixelRoute(bad), "invalid universe refused");
  bad=operands; bad[4]="511"; check(!parsePixelRoute(bad), "partial first pixel refused");
  bad=operands; bad[5]="BGR"; check(!parsePixelRoute(bad), "unsupported pixel order refused");
  bad=operands; bad[6]="AUTO"; check(!parsePixelRoute(bad), "unknown raster order refused");
  bad=operands; bad[7]="AUTO"; check(!parsePixelRoute(bad), "unknown sync policy refused");
  PixelSourceMailbox mailbox;
  int w=0,h=0; std::vector<std::uint8_t> pixels;
  mailbox.raster(w,h,pixels);
  check(w==2 && h==2 && pixels==std::vector<std::uint8_t>{0,0,0,255,0,0,0,255,0,0,0,255,0,0,0,255}, "uncommissioned pixel source has opaque black fallback");
  auto frame=std::make_shared<PixelFrame>(); frame->width=2;frame->height=1;frame->generation=1;frame->publishedAtMs=100;
  frame->rgba={255,0,0,255,0,255,0,255};
  mailbox.publish(frame); mailbox.raster(w,h,pixels);
  check(w==2 && h==1 && pixels==frame->rgba, "render mailbox preserves native raster and exact colours");
  check(pixelSourceStatus(config,true,frame,1100).find("signal=fresh")!=std::string::npos &&
        pixelSourceStatus(config,true,frame,1101).find("signal=stale_hold")!=std::string::npos,
        "status distinguishes stale hold from fresh signal");
  check(pixelSourceStatus(config,false,{},1101).find("receiver=unavailable")!=std::string::npos &&
        pixelSourceStatus(config,true,{},1101).find("signal=waiting")!=std::string::npos,
        "status distinguishes unavailable receiver from no packets");
  mailbox.publish({}); mailbox.raster(w,h,pixels);
  check(!mailbox.latest() && w==2 && h==2 && pixels[0]==0 && pixels[3]==255, "OFF clears source snapshot");
  auto bytes = buildArtDmxPacket(0x0102, {1,2,3}, 255);
  const auto parsed = parseArtPacket(bytes);
  check(parsed && parsed->universe == 0x0102 && parsed->sequence == 255 && parsed->slots.size() == 4 &&
        parsed->slots[2] == 3 && parsed->slots[3] == 0, "strict parser accepts real builder output, padding and endian fields");
  for (std::size_t n = 0; n < bytes.size(); ++n) {
    check(!parseArtPacket(std::span<const std::uint8_t>(bytes.data(), n)), "truncated packet refused");
  }
  auto malformed = bytes;
  malformed[15] |= 0x80;
  check(!parseArtPacket(malformed), "reserved port-address bit refused");
  malformed = bytes; malformed[11] = 13;
  check(!parseArtPacket(malformed), "pre-14 protocol refused");
  malformed = bytes; malformed[17] = 3;
  check(!parseArtPacket(malformed), "odd length refused");
  malformed = bytes; malformed.push_back(0);
  check(!parseArtPacket(malformed), "trailing garbage refused");
  malformed = bytes; malformed[9] = 0x51;
  check(!parseArtPacket(malformed), "other opcode refused");
  const auto sync = syncPacket();
  check(parseArtPacket(sync) && parseArtPacket(sync)->kind == ArtPacketKind::Sync, "real ArtSync envelope recognized");

  auto rgb = makeMapping(map(64, 64, 0));
  auto rgbw = makeMapping(map(64, 64, 0, PixelOrder::RGBW));
  check(rgb && rgb->needed.size() == 25 && rgb->needed[0] == 510 &&
        rgb->pixels[169].slot == 507 && rgb->pixels[170].slot == 0 &&
        rgb->pixels[170].universe == 1, "RGB 64x64 uses 25 universes without splitting a pixel");
  check(rgbw && rgbw->needed.size() == 32 && rgbw->needed[0] == 512,
        "RGBW 64x64 uses 32 full universes");
  auto offset = map(2, 1, 10);
  offset.firstChannel = 510;
  const auto at = makeMapping(offset);
  check(at && at->pixels[0].slot == 509 && at->pixels[1].universe == 11, "nonzero start address safely crosses boundary");
  offset.firstChannel = 511;
  check(!makeMapping(offset), "partial first pixel refused");
  check(!makeMapping(map(64,64,32767)), "universe overflow refused");
  check(!makeMapping(map(65,1,10)) && !makeMapping(map(0,1,10)), "unbounded dimensions refused");
  auto noSource = map(2,2,10); noSource.source = 0;
  check(!makeMapping(noSource), "pixel input requires pinned source");

  ArtNetIngress ingress;
  std::vector<Trigger> events;
  const auto sink = [&](Trigger e) { events.push_back(e); };
  // Existing projects call configure({}), and keep legacy semantics. Old
  // valid threshold/held/nonzero channel behaviour must not change.
  check(ingress.configure({}), "legacy trigger-only project still valid");
  ingress.ingest(buildArtDmxPacket(99, {127}, 1), kLoop, 0, sink);
  ingress.ingest(buildArtDmxPacket(99, {127}, 2), kLoop, 1, sink);
  ingress.ingest(buildArtDmxPacket(99, {0}, 3), kLoop, 2, sink);
  ingress.ingest(buildArtDmxPacket(99, {255}, 4), kLoop, 3, sink);
  auto values = fill(10,0); values[8] = 9;
  ingress.ingest(buildArtDmxPacket(99, values, 5), kLoop, 4, sink);
  ingress.ingest(buildArtDmxPacket(99, values, 6), kLoop, 5, sink);
  check(events.size() == 3 && events[0].channel == 1 && events[0].value == 127 &&
        events[1].channel == 1 && events[2].channel == 9 && events[2].value == 9,
        "legacy threshold, held key, re-arm and nonzero values preserved");

  // Desks that fire cues with packets the picture reader refuses go on
  // firing them: an odd count, no protocol version, a length too long.
  events.clear();
  const auto fires = [&](std::vector<std::uint8_t> rough, const char* what) {
    ingress.ingest(buildArtDmxPacket(3, fill(10,0), 0), kLoop, 6, sink);
    events.clear();
    ingress.ingest(rough, kLoop, 7, sink);
    check(events.size() == 1 && events[0].channel == 2 && events[0].value == 200, what);
  };
  const auto sound = buildArtDmxPacket(3, {0,200,0,0}, 0);
  auto odd = sound; odd.pop_back(); odd[17] = 3;
  fires(odd, "an odd channel count still fires a cue");
  auto old = sound; old[10] = old[11] = 0;
  fires(old, "a packet with no protocol version still fires a cue");
  auto longer = sound; longer[16] = 2; longer[17] = 0;
  fires(longer, "a declared length past the packet still fires a cue");

  RouteConfig cfg;
  cfg.pixels = map(2,1,20);
  check(!ingress.configure(cfg), "legacy any-universe trigger mixed with pixels rejected");
  events.clear();
  ingress.ingest(buildArtDmxPacket(20, fill(10,255), 1), kLoop, 1, sink);
  check(events.empty() && !ingress.latest(), "invalid configuration fails closed");
  cfg.triggerUniverse = 20;
  check(!ingress.configure(cfg), "overlapping trigger/pixel universes rejected even with separate sources");
  cfg.triggerUniverse = 19;
  cfg.triggerSource = kLoop;
  check(ingress.configure(cfg), "disjoint routes accepted");
  ingress.ingest(buildArtDmxPacket(20, {255,0,0,0,255,0}, 255), kLoop, 10, sink);
  auto first = ingress.latest();
  check(pixel(first,0,255,0,0) && pixel(first,1,0,255,0) && events.empty(), "red and green input is a picture, not a TAKE");
  ingress.ingest(buildArtDmxPacket(20, fill(10,255), 1), kOther, 11, sink);
  ingress.ingest(buildArtDmxPacket(21, fill(10,255), 1), kLoop, 11, sink);
  check(ingress.latest() == first && events.empty(), "wrong-source or unrelated universe cannot fire transport");
  auto roughPixels = buildArtDmxPacket(20, fill(10,255), 0);
  roughPixels[11] = 0;
  ingress.ingest(roughPixels, kLoop, 11, sink);
  check(ingress.latest() == first && events.empty(), "a rough packet on a pixel universe makes neither a picture nor a cue");
  ingress.ingest(buildArtDmxPacket(20, fill(10,255), 1), kLoop, 12, sink);
  auto wrapped = ingress.latest();
  check(wrapped && wrapped != first && pixel(wrapped,0,255,255,255) && events.empty(), "sequence wraps 255->1, white does not fire PANIC");
  ingress.ingest(buildArtDmxPacket(20, fill(10,0), 255), kLoop, 13, sink);
  ingress.ingest(buildArtDmxPacket(20, fill(10,0), 1), kLoop, 14, sink);
  check(ingress.latest() == wrapped && events.empty(), "late and duplicate packets do not change picture");
  check(pixel(first,0,255,0,0), "published snapshots remain immutable");
  ingress.ingest(buildArtDmxPacket(19, fill(10,255), 1), kOther, 15, sink);
  check(events.empty(), "trigger source filter blocks wrong sender");
  ingress.ingest(buildArtDmxPacket(19, {127,0}, 1), kLoop, 16, sink);
  check(events.size() == 1 && events[0].channel == 1, "separate trigger universe still fires");

  cfg.triggers = false;
  cfg.pixels = map(2,2,20,PixelOrder::GRB);
  cfg.pixels->serpentine = true;
  check(ingress.configure(cfg), "pixel-only mode accepted");
  events.clear();
  ingress.ingest(buildArtDmxPacket(20, {0,255,0,255,0,0,0,0,255,255,255,255}, 0), kLoop, 20, sink);
  const auto q = ingress.latest();
  check(pixel(q,0,255,0,0) && pixel(q,1,0,255,0) &&
        pixel(q,2,255,255,255) && pixel(q,3,0,0,255), "GRB and serpentine raster order exact");
  cfg.pixels = map(1,1,20,PixelOrder::RGBW);
  check(ingress.configure(cfg), "RGBW configuration accepted");
  ingress.ingest(buildArtDmxPacket(20, {10,50,240,20}, 0), kLoop, 21, sink);
  check(pixel(ingress.latest(),0,30,70,255), "RGBW additive preview clips safely");

  cfg.pixels = map(64,3,30);   // 192 RGB pixels, two universes.
  cfg.pixels->synchronized = true;
  check(ingress.configure(cfg), "two-universe ArtSync setup accepted");
  ingress.ingest(buildArtDmxPacket(30, fill(510,255), 1), kLoop, 100, sink);
  ingress.ingest(sync, kLoop, 101, sink);
  check(!ingress.latest(), "incomplete synchronized cohort cannot publish");
  ingress.ingest(buildArtDmxPacket(31, fill(66,100), 1), kLoop, 102, sink);
  ingress.ingest(sync, kLoop, 103, sink);
  check(!ingress.latest(), "missing universe cannot leak into next sync epoch");
  ingress.ingest(buildArtDmxPacket(30, fill(510,128), 2), kLoop, 104, sink);
  ingress.ingest(buildArtDmxPacket(31, fill(66,64), 2), kLoop, 105, sink);
  check(!ingress.latest(), "all received still wait for ArtSync");
  ingress.ingest(sync, kOther, 106, sink);
  check(!ingress.latest(), "wrong-source sync does not commit");
  ingress.ingest(sync, kLoop, 107, sink);
  const auto good = ingress.latest();
  check(pixel(good,169,128,128,128) && pixel(good,170,64,64,64), "sync publishes both universes together");
  ingress.ingest(buildArtDmxPacket(30, fill(510,1), 3), kLoop, 110, sink);
  ingress.ingest(buildArtDmxPacket(31, fill(66,2), 3), kLoop, 200, sink);
  ingress.ingest(sync, kLoop, 201, sink);
  check(ingress.latest() == good && events.empty(), "stale cohort holds last complete snapshot, no events");

  cfg.pixels->synchronized = false;
  check(ingress.configure(cfg), "unsynchronized multi-universe mode accepted");
  ingress.ingest(buildArtDmxPacket(30, fill(510,3), 1), kLoop, 300, sink);
  ingress.ingest(buildArtDmxPacket(31, fill(2,4), 1), kLoop, 301, sink);
  check(!ingress.latest(), "short universe cannot publish zero-filled picture");
  ingress.ingest(buildArtDmxPacket(31, fill(66,4), 1), kLoop, 302, sink);
  check(pixel(ingress.latest(),169,3,3,3) && pixel(ingress.latest(),170,4,4,4),
        "complete unsynchronized cohort publishes without extra wait");
}

void realSocket() {
#ifdef _WIN32
  WSADATA ws {};
  if (WSAStartup(MAKEWORD(2, 2), &ws) != 0) {
    check(false, "Winsock starts");
    return;
  }
#endif
  using namespace deckboy::platform;
  // What the bridge's thread writes to is made first, so it outlives the bridge.
  std::atomic<int> events {0};
  std::atomic<bool> sawTake {false};
  PixelSourceMailbox render;
  ArtNetBridge bridge;
  bridge.setEventSink([&](const std::string& s) {
    if (s == "ARTNETEVENT 1 127") sawTake.store(true);
    ++events;
  });
  bridge.setPixelSink([&](std::shared_ptr<const PixelFrame> frame) { render.publish(std::move(frame)); });
  RouteConfig cfg;
  cfg.triggerUniverse = 9;
  cfg.triggerSource = kLoop;
  cfg.pixels = map(4,1,10);
  const bool started = bridge.start(0,true,cfg);
  check(started && bridge.port() > 0, "actual Art-Net listener starts on an ephemeral loopback port");
  SocketHandle tx = createDatagramSocket();
  check(tx != kInvalidSocket, "loopback sender opens");
  if (started && tx != kInvalidSocket) {
    sockaddr_in destination {};
    destination.sin_family = AF_INET;
    destination.sin_port = htons(static_cast<std::uint16_t>(bridge.port()));
    destination.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    auto send = [&](int u, const std::vector<std::uint8_t>& slots, std::uint8_t seq) {
      const auto p = buildArtDmxPacket(u, slots, seq);
      return sendto(tx, reinterpret_cast<const char*>(p.data()), static_cast<int>(p.size()), 0,
                    reinterpret_cast<sockaddr*>(&destination), sizeof(destination)) == static_cast<int>(p.size());
    };
    check(send(10, fill(12,255), 1) && until([&] { return bool(bridge.latestPixels()); }),
          "actual UDP all-white pixel input reaches renderer mailbox");
    check(pixel(bridge.latestPixels(),3,255,255,255) && events.load() == 0, "actual white picture triggers no commands");
    check(until([&] {return pixel(render.latest(),3,255,255,255);}) && render.latest()->publishedAtMs>0,
          "actual UDP publishes a timestamped immutable program snapshot");
    check(send(9, {127,0}, 1) && until([&] { return sawTake.load(); }), "actual disjoint trigger packet reaches transport sink");
    check(events.load() == 1, "no extra command from either packet");
    bridge.stop();
    check(!bridge.running() && !bridge.latestPixels(), "stop clears renderer mailbox and listener");
    check(!render.latest(), "stop also clears the actual program source sink");
    check(bridge.start(0,true,{}), "legacy start works after stop");
    destination.sin_port = htons(static_cast<std::uint16_t>(bridge.port()));
    check(send(7, {127,0}, 1) && until([&] { return events.load() == 2; }), "legacy any-universe trigger still works on wire");
    bridge.stop();
    cfg.triggerUniverse = 10;
    check(!bridge.start(0,true,cfg) && !bridge.running() && !bridge.latestPixels(),
          "actual listener refuses unsafe route, does not bind");
  }
  bridge.stop();
  // An idle receive thread previously blocked stop/remap for about 175 ms
  // (200 ms select minus the 25 ms settling delay). Use a median to exclude
  // an ordinary scheduling outlier, not to change any existing test gate.
  std::array<double, 5> stops {};
  bool stopped = true;
  const int eventsBeforeWake = events.load();
  for (auto& elapsed : stops) {
    if (!bridge.start(0,true,{})) { stopped = false; break; }
    std::this_thread::sleep_for(std::chrono::milliseconds(25));
    const auto start = std::chrono::steady_clock::now();
    bridge.stop();
    elapsed = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now()-start).count();
    stopped = stopped && !bridge.running();
  }
  std::sort(stops.begin(), stops.end());
  std::printf("idle stop median %.3f ms\n", stops[2]);
  check(stopped && stops[2] < 100.0, "idle stop wakes the actual socket before its receive timeout");
  check(events.load() == eventsBeforeWake, "local stop wake produces no transport events");
  if (tx != kInvalidSocket) closeSocket(tx);
#ifdef _WIN32
  WSACleanup();
#endif
}
}  // namespace

int main() {
  pure();
  realSocket();
  std::printf("dmx-pixels: %d/%d passed\n", checks-fails, checks);
  return fails ? 1 : 0;
}
