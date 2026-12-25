#include "core/operator_lock.hpp"
#include "core/midi_map.hpp"
#include "platform/artnet_bridge.hpp"
#include <chrono>
#include <thread>
#include <cstdio>
#include <string>
#include <vector>
namespace lock = deckboy::operator_lock;
namespace mm = deckboy::midimap;
static int checks = 0, failures = 0;
static void expect(bool ok, const std::string& label) {
  ++checks;
  if (!ok) { ++failures; std::printf("FAIL: %s\n", label.c_str()); }
}
// Real Art-Net receiver plus the policy with the same local event
// provenance used by ensureArtNetHooked. Full app dispatch is checked by
// tools/check_dispatch_guard.py on a built app.
static void hardwareLoopback() {
  using namespace deckboy::platform;
#ifdef _WIN32
  WSADATA ws{};
  const bool startedWinsock = WSAStartup(MAKEWORD(2, 2), &ws) == 0;
  expect(startedWinsock, "Winsock initialized");
  if (!startedWinsock) return;
#endif
  const auto probe = createBoundSocket(SOCK_DGRAM, 0, false, true);
  expect(probe != kInvalidSocket, "reserve loopback fixture port");
  if (probe != kInvalidSocket) {
    sockaddr_in addr{};
    socklen_t length = sizeof(addr);
    const bool addressOk = getsockname(probe, reinterpret_cast<sockaddr*>(&addr), &length) == 0;
    closeSocket(probe);
    expect(addressOk, "read loopback fixture port");
    if (addressOk) {
      ArtNetBridge bridge;
      std::atomic<bool> enabled{false};
      std::atomic<int> delivered{0};
      bridge.setEventSink([&](const std::string& cmd) {
        if (cmd == "ARTNETEVENT 5 127" && !lock::denied(enabled.load(), false, cmd)) ++delivered;
      });
      const bool listening = bridge.start(ntohs(addr.sin_port), true);
      expect(listening, "actual Art-Net listener starts");
      const auto sender = createDatagramSocket();
      expect(sender != kInvalidSocket, "actual UDP fixture sender starts");
      if (listening && sender != kInvalidSocket) {
        auto send = [&](std::uint8_t value, std::uint8_t seq) {
          const auto packet = buildArtDmxPacket(0, {0, 0, 0, 0, value, 0}, seq);
          return sendto(sender, reinterpret_cast<const char*>(packet.data()),
                        static_cast<int>(packet.size()), 0,
                        reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == static_cast<int>(packet.size());
        };
        auto wait = [&](int number) {
          for (int i = 0; i < 200 && delivered.load() < number; ++i)
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
          return delivered.load() == number;
        };
        expect(send(127, 1) && wait(1), "real configured hardware event works with default lock off");
        expect(send(0, 2), "reset Art-Net channel edge");
        enabled.store(true);
        expect(send(127, 3) && wait(2), "local configured hardware event works with text lock on");
        expect(lock::denied(true, true, "ARTNETEVENT 5 127"),
               "same event issued as direct peer text is refused");
      }
      if (sender != kInvalidSocket) closeSocket(sender);
      bridge.stop();
    }
  }
#ifdef _WIN32
  WSACleanup();
#endif
}
int main() {
  for (const auto* s : {"GO", "stop", "PAUSE", "PLAY", "PANIC", "STOPALL", "RERACK",
      "DECK 1 GO", "DECK 2 DECK 1 SELECT 4", "TAKE", "TAKE 3 AUTO",
      "SELECT opening titles", "GOTO 1", "TAKEID d581", "BLACKOUT ON",
      "BLACKOUT OFF", "RECORD START", "REC STOP", "SEEK -5.25", "VOLUME 0.5",
      "MASTERVOL +2", "MASTERVOLUME 1.2x", "DIMMER 50", "CROSSFADE 80",
      "TRACKER GO", "TRACKER STEP 4", "STANDBY NEXT", "DECK 1 STANDBY 4",
      "SHOWLOCK STATUS", "SHOWLOCK", "FOLLOW backup desk backup", "FOLLOW phone pocket backup",
      "FOLLOW mini mini fleet", "UNFOLLOW", "SYNC STATUS", " \tgo\t "}) {
    expect(lock::allowed(s), s);
    expect(!lock::denied(true, true, s), std::string("peer action ") + s);
  }
  for (const auto* s : {"", "UNKNOWN", "DELETE 1", "NEW", "OPEN test.show", "SAVE",
      "DASH 1", "DASH SET 1 X | GO", "SEQ GO; WAIT 1; DELETE 1",
      "DECK 2 DELETE 1", "DECK 2 DECK 1 DASH 1", "DECK 2 DECK 1 SHOWLOCK OFF",
      "DECK 2x GO", "DECK 0 GO", "DECK -1 GO", "DECK 1234567890 GO",
      "GO extra", "GO;DELETE 1", "GO\nDELETE 1", "PLAY\r", "GO | DELETE 1",
      "PANIC profile", "LOOP ON", "KEY F2", "CLICK 1 1", "SCRIPTCUE ADD GO",
      "OUTPUT NDI ON", "OUTPUT 1 OFF", "TC SET 01:00:00:00", "TRACKER MODE SFX",
      "TRACKER SET 1 1 3", "TRACKER STEP 1x", "SHOWLOCK OFF", "SHOWLOCK ON",
      "FOLLOW bad unknown backup", "FOLLOW backup desk bad", "FOLLOW backup desk backup extra",
      "SYNC LEAD OFF", "SYNC FOLLOW 192.0.2.1 BACKUP", "SYNC DRILL", "UNFOLLOW extra",
      "SHOWLOCK STATUS OFF", "VOLUME nan", "SEEK inf", "SEEK --2", "DIMMER 1..2",
      "CROSSFADE 1 2 30", "RECORD /etc/x", "BLACKOUT ON extra",
      "DECK 1 DECK 1 DECK 1 DECK 1 DECK 1 DECK 1 DECK 1 DECK 1 DECK 1 GO"}) {
    expect(lock::denied(true, true, s), s);
    expect(!lock::denied(false, true, s), std::string("off leaves previous control policy ") + s);
    expect(!lock::denied(true, false, s), std::string("local commands remain available ") + s);
  }
  expect(!lock::allowed(std::string("GO\0BAD", 6)), "embedded NUL refused");
  for (const bool enabled : {false, true}) {
    expect(lock::learnSampleAllowed(enabled, false), "local physical MIDI learning always available");
    expect(lock::learnSampleAllowed(enabled, true) == !enabled, "peer learn samples follow opt-in state");
    for (const auto* command : {"ARTNETEVENT 5 127", "MIDINOTE 1", "OSCTRIGGER /cue"}) {
      expect(!lock::denied(enabled, false, command), "configured local hardware callback unchanged");
      expect(lock::denied(enabled, true, command) == enabled, "direct text event from peer follows lock");
    }
  }
  // Real map engine retains the source across hold/repeat rather than
  // laundering a remote OSC mapping into a local command on the next tick.
  for (const bool peer : {false, true}) {
    for (const auto read : {mm::Read::Hold, mm::Read::Repeat}) {
      mm::Row row;
      row.source = mm::Source::Osc;
      row.oscAddress = "/danger";
      row.read = read;
      row.command = "DELETE 1";
      row.holdSeconds = 1.;
      mm::Message msg;
      msg.source = mm::Source::Osc;
      msg.oscAddress = "/danger";
      msg.hasOscValue = true;
      msg.oscValue = 1.;
      msg.operatorPeer = peer;
      mm::Engine engine;
      engine.setRows({}, {row});
      engine.process({msg}, 10.);
      const auto actions = engine.tick(11.1);
      expect(actions.size() == 1 && actions[0].command == row.command, "delayed map action fires");
      if (!actions.empty()) {
        expect(actions[0].operatorPeer == peer, "delayed map preserves exact origin");
        expect(lock::denied(true, actions[0].operatorPeer, actions[0].command) == peer,
               "delayed remote edit refused, local control remains");
      }
    }
  }
  hardwareLoopback();
  std::printf("%d/%d operator-lock assertions passed\n", checks-failures, checks);
  return failures != 0;
}
