#include "core/operator_lock.hpp"
#include "core/midi_map.hpp"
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
  std::printf("%d/%d operator-lock assertions passed\n", checks-failures, checks);
  return failures != 0;
}
