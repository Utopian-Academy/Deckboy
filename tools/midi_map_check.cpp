// The MIDI map's engine, without a MIDI port: matching, value mapping, the
// knob's centre, encoders, 14-bit pairs, holds, pickup, coalescing, play rows,
// OSC, overlaps and the saved form. CTest: midi_map.
#include "core/midi_map.hpp"

#include <cstdio>
#include <string>
#include <vector>

using namespace deckboy::midimap;

static int failures = 0;

static void expect(bool ok, const std::string& what) {
  std::printf("[%s] %s\n", ok ? "ok" : "FAIL", what.c_str());
  if (!ok) ++failures;
}

static Message cc(int number, int value, int channel = 1) {
  Message m;
  m.source = Source::Cc;
  m.number = number;
  m.value = value;
  m.channel = channel;
  return m;
}
static Message note(int number, int velocity, int channel = 1) {
  Message m;
  m.source = Source::Note;
  m.number = number;
  m.value = velocity;
  m.on = velocity > 0;
  m.channel = channel;
  return m;
}

static std::string only(const std::vector<Action>& actions) {
  std::string s;
  for (const Action& a : actions) {
    if (!s.empty()) s += " | ";
    s += a.command.empty() ? "(" + a.note + ")" : a.command;
  }
  return s;
}

int main() {
  // Today's fixed behaviour, as rows.
  {
    Engine e;
    e.setRows({}, builtInRows());
    expect(only(e.process({cc(20, 64)}, 0)) == "SPEED 1.00", "CC 20 at the centre is exactly 1.0x");
    expect(only(e.process({cc(20, 0)}, 0)) == "SPEED 0.50", "CC 20 at 0 is 0.5x, as before");
    expect(only(e.process({cc(20, 127)}, 0)) == "SPEED 2.00", "CC 20 at 127 is 2.0x, as before");
    expect(only(e.process({cc(7, 127)}, 0)) == "MASTERVOL 200", "CC 7 full is 200%");
    expect(only(e.process({cc(7, 64)}, 0)) == "MASTERVOL 100", "CC 7 half is 100%");
    expect(only(e.process({note(5, 100)}, 0)) == "MIDINOTE 5", "note N goes the old way (cue N+1)");
    expect(e.process({note(5, 100)}, 0, nullptr, {5}).empty(),
           "the note row stands aside when a cue's TRIGGERS took the note");
    expect(e.process({note(5, 0)}, 0).empty(), "a note-off does nothing and says nothing");
    const auto miss = e.process({cc(30, 12)}, 0);
    expect(miss.size() == 1 && miss[0].command.empty() &&
               miss[0].note.find("nothing mapped to CC 30") == 0,
           "an unmapped CC says so: " + (miss.empty() ? std::string() : miss[0].note));
  }

  // The built-in note row is a fallback: a row of its own on a key wins.
  {
    Row mine;
    mine.source = Source::Note;
    mine.number = 43;
    mine.command = "PANIC";
    auto rows = builtInRows();
    Engine e;
    e.setRows({mine}, rows);
    expect(only(e.process({note(43, 100)}, 0)) == "PANIC", "a mapped key does not also take cue 44");
    expect(only(e.process({note(44, 100)}, 0)) == "MIDINOTE 44", "an unmapped key still does");
    expect(!overlaps(mine, rows[0]), "and the fallback is not flagged as an overlap");
  }

  // A fast knob: forty values in one frame are one action, the latest.
  {
    Row r;
    r.source = Source::Cc;
    r.number = 16;
    r.read = Read::Knob;
    r.command = "OPACITY {value}";
    r.from = 0;
    r.to = 100;
    r.target = Target::OnAir;
    r.playlist = 2;
    Engine e;
    e.setRows({}, {r});
    std::vector<Message> burst;
    for (int v = 0; v < 40; ++v) burst.push_back(cc(16, v * 3));
    burst.push_back(note(60, 100));  // a key in the middle is never dropped
    burst.push_back(cc(16, 127));
    const auto acts = e.process(burst, 0);
    int knob = 0;
    std::string last;
    for (const Action& a : acts) {
      if (a.continuous) {
        ++knob;
        last = a.command;
      }
    }
    expect(knob == 1 && last == "OPACITY 100", "a burst of a knob is one action, the last (" + last + ")");
  }

  // Channel and port are matched exactly.
  {
    Row r;
    r.source = Source::Note;
    r.number = 41;
    r.channel = 2;
    r.port = "nanoKONTROL2";
    r.command = "BLACK";
    Engine e;
    e.setRows({}, {r});
    Message m = note(41, 100, 2);
    m.port = "nanoKONTROL2";
    expect(only(e.process({m}, 0)) == "BLACK", "the right port and channel fire");
    m.channel = 1;
    expect(e.process({m}, 0)[0].command.empty(), "another channel does not");
    m.channel = 2;
    m.port = "APC40";
    expect(e.process({m}, 0)[0].command.empty(), "another port does not");
  }

  // Hold to fire.
  {
    Row r;
    r.source = Source::Note;
    r.number = 43;
    r.read = Read::Hold;
    r.holdSeconds = 1.0;
    r.command = "PANIC";
    Engine e;
    e.setRows({}, {r});
    auto a = e.process({note(43, 100)}, 10.0);
    expect(a.size() == 1 && a[0].command.empty() && a[0].note.find("waits") == 0, "a hold waits");
    expect(e.tick(10.5).empty(), "half a second is not a hold");
    expect(only(e.tick(11.0)) == "PANIC", "a second is");
    expect(e.tick(12.0).empty(), "and it fires once");
    e.process({note(43, 0)}, 12.5);
    e.process({note(43, 100)}, 20.0);
    a = e.process({note(43, 0)}, 20.3);
    expect(a.size() == 1 && a[0].note == "released at 0.3 s, nothing done", "let go early, nothing done");
    expect(e.tick(25.0).empty(), "and nothing later either");
  }

  // Press + release, and playing a synth from a keyboard.
  {
    Row r;
    r.source = Source::Note;
    r.number = 36;
    r.numberTo = 96;
    r.channel = 2;
    r.read = Read::Play;
    r.command = "SYNTHNOTEON {note} {velocity}";
    r.releaseCommand = "SYNTHNOTEOFF {note}";
    Engine e;
    e.setRows({r}, {});
    expect(only(e.process({note(60, 100, 2)}, 0)) == "SYNTHNOTEON 60 100", "a key plays the synth");
    expect(only(e.process({note(60, 0, 2)}, 0)) == "SYNTHNOTEOFF 60", "and lets go of it");
    expect(e.process({note(30, 100, 2)}, 0)[0].command.empty(), "below the range does nothing");
  }

  // An endless encoder from where the value already is.
  {
    Row r;
    r.source = Source::Cc;
    r.number = 17;
    r.read = Read::Encoder;
    r.command = "SPEED {value}";
    r.from = 0.25;
    r.hasCentre = true;
    r.centre = 1.0;
    r.to = 4.0;
    Engine e;
    e.setRows({}, {r});
    CurrentValue current = [](Origin, int, const Row&) { return std::optional<double>(1.0); };
    auto a = e.process({cc(17, 1)}, 0, current);
    expect(a.size() == 1 && a[0].value > 1.0 && a[0].value < 1.1, "one step right from 1.0 (" + only(a) + ")");
    a = e.process({cc(17, 127), cc(17, 127)}, 0, current);
    expect(a.size() == 1 && a[0].value < 1.0, "two steps left (" + only(a) + ")");
    expect(encoderDelta(EncoderMode::Auto, 65) == 1 && encoderDelta(EncoderMode::Auto, 63) == -1,
           "auto reads offset encoders");
    expect(encoderDelta(EncoderMode::SignBit, 65) == -1, "sign-bit reads 65 as one step left");
    expect(guessEncoder({65, 65, 66}) == EncoderMode::Offset64 &&
               guessEncoder({1, 1, 127}) == EncoderMode::TwosComplement,
           "learn guesses the kind");
  }

  // 14-bit: CC 1 and CC 33.
  {
    Row r;
    r.source = Source::Cc;
    r.number = 1;
    r.read = Read::Fine;
    r.command = "MASTERVOL {value}";
    r.from = 0;
    r.to = 200;
    r.decimals = 1;
    Engine e;
    e.setRows({}, {r});
    auto a = e.process({cc(1, 64), cc(33, 0)}, 0);
    expect(only(a) == "MASTERVOL 100.0", "MSB 64 + LSB 0 is the centre (" + only(a) + ")");
    a = e.process({cc(1, 127), cc(33, 127)}, 0);
    expect(only(a) == "MASTERVOL 200.0", "both full is the top (" + only(a) + ")");
  }

  // The wheel.
  {
    Row r;
    r.source = Source::PitchBend;
    r.read = Read::Knob;
    r.command = "SEEK {value}";
    r.from = -10;
    r.hasCentre = true;
    r.centre = 0;
    r.to = 10;
    r.decimals = 1;
    r.target = Target::Selected;
    Engine e;
    e.setRows({}, {r});
    Message m;
    m.source = Source::PitchBend;
    m.value = 8192;
    expect(only(e.process({m}, 0)) == "SEEK 0.0", "the wheel at rest is the centre");
    m.value = 0;
    expect(only(e.process({m}, 0)) == "SEEK -10.0", "fully down is the bottom");
  }

  // Pickup: the knob does nothing until it meets the value.
  {
    Row r;
    r.source = Source::Cc;
    r.number = 16;
    r.read = Read::Knob;
    r.command = "SPEED {value}";
    r.from = 0.25;
    r.hasCentre = true;
    r.centre = 1.0;
    r.to = 4.0;
    r.pickup = true;
    Engine e;
    e.setRows({}, {r});
    CurrentValue current = [](Origin, int, const Row&) { return std::optional<double>(2.5); };
    auto a = e.process({cc(16, 64)}, 0, current);
    expect(a.size() == 1 && a[0].command.empty() && a[0].note.find("pickup: it is 2.50") == 0,
           "not caught: " + only(a));
    a = e.process({cc(16, 110)}, 0, current);
    expect(a.size() == 1 && !a[0].command.empty(), "passing the value catches it (" + only(a) + ")");
  }

  // OSC in the same map.
  {
    Row r;
    r.source = Source::Osc;
    r.oscAddress = "/deck/speed";
    r.read = Read::Knob;
    r.command = "SPEED {value}";
    r.from = 0.5;
    r.to = 2.0;
    Engine e;
    e.setRows({}, {r});
    Message m;
    m.source = Source::Osc;
    m.oscAddress = "/DECK/speed/";
    m.hasOscValue = true;
    m.oscValue = 1.0;
    expect(only(e.process({m}, 0)) == "SPEED 2.00", "an OSC fader, address in any case");
    Row b;
    b.source = Source::Osc;
    b.oscAddress = "/go";
    b.command = "GO";
    e.setRows({b}, {});
    Message g;
    g.source = Source::Osc;
    g.oscAddress = "/go";
    expect(only(e.process({g}, 0)) == "GO", "an OSC button");
  }

  // Aftertouch: the channel's pressure, and one key's.
  {
    Row r;
    r.source = Source::Pressure;
    r.read = Read::Knob;
    r.command = "OPACITY {value}";
    r.from = 0;
    r.to = 100;
    Row k;
    k.source = Source::PolyPressure;
    k.number = 60;
    k.read = Read::Knob;
    k.command = "MASTERVOL {value}";
    k.from = 0;
    k.to = 200;
    Engine e;
    e.setRows({}, {r, k});
    Message m;
    m.source = Source::Pressure;
    m.value = 127;
    expect(only(e.process({m}, 0)) == "OPACITY 100", "full aftertouch is the top");
    m.value = 0;
    expect(only(e.process({m}, 0)) == "OPACITY 0", "none is the bottom");
    Message pk;
    pk.source = Source::PolyPressure;
    pk.number = 60;
    pk.value = 127;
    expect(only(e.process({pk}, 0)) == "MASTERVOL 200", "one key's pressure");
    pk.number = 61;
    expect(e.process({pk}, 0)[0].command.empty(), "another key's does not");
    auto back = rowFromLine(rowToLine(k));
    expect(back && back->source == Source::PolyPressure && back->number == 60, "and it saves");
  }

  // Overlaps are found; a cue's own note is found.
  {
    Row a;
    a.source = Source::Note;
    a.number = 36;
    a.command = "GOTO 4";
    Row b = a;
    b.number = 30;
    b.numberTo = 40;
    Row c = a;
    c.number = 50;
    expect(overlaps(a, b) && !overlaps(a, c), "two rows on one note overlap, others do not");
    expect(rowClaimsNote(a, 36) && !rowClaimsNote(builtInRows()[0], 36),
           "a row claims a TRIGGERS note; the built-in note row does not");
  }

  // A JOG WHEEL: its steps add up within a frame, a hand on or off the platter
  // keeps its place among them, and a wheel spun hard is read the way its first
  // slow steps showed.
  {
    Row turn;
    turn.source = Source::Cc;
    turn.number = 34;
    turn.read = Read::Jog;
    turn.command = "TURNTABLE JOG {value} 720";
    Row touch;
    touch.source = Source::Note;
    touch.number = 54;
    touch.read = Read::PressRelease;
    touch.command = "TURNTABLE HOLD";
    touch.releaseCommand = "TURNTABLE RELEASE";
    auto cc = [](int v) { Message m; m.source = Source::Cc; m.number = 34; m.value = v; return m; };
    auto hand = [](bool on) { Message m; m.source = Source::Note; m.number = 54; m.value = on ? 127 : 0; m.on = on; return m; };
    auto run = [](Engine& e, const std::vector<Message>& in) {
      std::string all;
      for (const auto& a : e.process(in, 0.0)) all += a.command + "; ";
      return all;
    };
    Engine e;
    e.setRows({}, {turn, touch});
    expect(run(e, {cc(65), cc(66), cc(63), cc(64)}) == "TURNTABLE JOG 2 720; ", "a wheel's steps add up in a frame");
    expect(run(e, {cc(24), cc(110)}) == "TURNTABLE JOG 6 720; ", "a wheel spun hard is read as its slow steps were");
    expect(run(e, {hand(true), cc(60), cc(61), hand(false), cc(66)}) ==
               "TURNTABLE HOLD; TURNTABLE JOG -7 720; TURNTABLE RELEASE; TURNTABLE JOG 2 720; ",
           "a hand on and off keeps its place among the steps: " +
               run(e, {hand(true), cc(60), cc(61), hand(false), cc(66)}));
    Engine twos;
    twos.setRows({}, {turn});
    expect(run(twos, {cc(1), cc(127), cc(3), cc(40), cc(90)}) == "TURNTABLE JOG 5 720; ", "a two's complement wheel");
    const auto back = rowFromLine(rowToLine(turn));
    expect(back && back->read == Read::Jog && rowToLine(*back) == rowToLine(turn), "a jog row survives saving");
  }

  // The saved form: every field, a command holding a tab, and an old reader
  // ignoring a key it does not know.
  {
    Row r;
    r.port = "nanoKONTROL2";
    r.source = Source::Cc;
    r.channel = 3;
    r.number = 16;
    r.read = Read::Encoder;
    r.encoder = EncoderMode::Offset64;
    r.command = "TEXT SET a\tb {value}";
    r.from = 0.25;
    r.hasCentre = true;
    r.centre = 1.0;
    r.to = 4.0;
    r.pickup = true;
    r.target = Target::Named;
    r.cue = "Intro";
    r.feedback = false;
    const std::string line = rowToLine(r) + "\tfuture=1";
    auto back = rowFromLine(line);
    expect(back && rowToLine(*back) == rowToLine(r), "a row survives saving: " + rowToLine(r));
    expect(!rowFromLine("src=cc\tnum=4"), "a row with no command is refused");
    expect(!rowFromLine("src=banana\tcmd=GO"), "an unknown source is refused");
  }

  // The ready-made maps: every row saves and comes back the same, and no
  // two rows of one map answer the same message.
  for (const auto& map : controllerMaps()) {
    bool saved = true;
    int clashes = 0;
    for (std::size_t i = 0; i < map.rows.size(); ++i) {
      auto back = rowFromLine(rowToLine(map.rows[i]));
      if (!back || rowToLine(*back) != rowToLine(map.rows[i])) saved = false;
      for (std::size_t j = i + 1; j < map.rows.size(); ++j) {
        if (overlaps(map.rows[i], map.rows[j])) ++clashes;
      }
    }
    expect(saved && clashes == 0 && !map.rows.empty(),
           std::string(map.label) + ": " + std::to_string(map.rows.size()) + " rows, " +
             std::to_string(clashes) + " clashes");
  }

  // ── GAME CONTROLLERS (2026-11-29) ──
  {
    auto press = [](Source s, int n, bool on, const std::string& port = "Pad") {
      Message m;
      m.source = s;
      m.number = n;
      m.on = on;
      m.value = on ? 127 : 0;
      m.port = port;
      return m;
    };
    // A Repeat row: once on the press, then again while held, never after.
    Engine e;
    Row r;
    r.source = Source::PadButton;
    r.number = pad::DpadDown;
    r.read = Read::Repeat;
    r.command = "NEXT";
    e.setRows({}, {}, {r});
    auto first = e.process({press(Source::PadButton, pad::DpadDown, true)}, 10.0);
    expect(first.size() == 1 && first[0].command == "NEXT", "a repeat row runs on the press");
    expect(e.tick(10.2).empty(), "and not again before 0.4 s");
    expect(e.tick(10.45).size() == 1, "then again at 0.4 s");
    expect(e.tick(10.50).empty() && e.tick(10.58).size() == 1, "and every 0.12 s after");
    auto letGo = e.process({press(Source::PadButton, pad::DpadDown, false)}, 10.6);
    expect(letGo.empty() || letGo[0].command.empty(), "the release runs nothing");
    expect(e.tick(11.5).empty(), "and no repeat after the release");

    // A controller's release of a press row runs nothing; a hold row waits.
    Row go;
    go.source = Source::JoyButton;
    go.number = 0;
    go.command = "GO";
    e.setRows({}, {}, {go});
    expect(!e.process({press(Source::JoyButton, 0, true, "Stick")}, 1.0).empty(), "a stick's button press runs");
    auto up = e.process({press(Source::JoyButton, 0, false, "Stick")}, 1.1);
    expect(up.empty() || up[0].command.empty(), "and its release does not");

    // An axis is a fader, 0-16383 as the pitch wheel.
    Row fader;
    fader.source = Source::JoyAxis;
    fader.number = 3;
    fader.read = Read::Knob;
    fader.command = "MASTERVOL {value}";
    fader.from = 0.0;
    fader.to = 100.0;
    fader.decimals = 0;
    e.setRows({}, {}, {fader});
    Message axis;
    axis.source = Source::JoyAxis;
    axis.number = 3;
    axis.value = 16383;
    auto full = e.process({axis}, 2.0);
    expect(full.size() == 1 && full[0].command == "MASTERVOL 100", "an axis all the way: " +
           (full.empty() ? std::string("nothing") : full[0].command));

    // The gamepad map: GO on the pad's own confirm button.
    auto nintendo = gamepadMapRows("Pro Controller", true);
    auto xbox = gamepadMapRows("Xbox", false);
    auto goOn = [](const std::vector<Row>& rows) {
      for (const Row& row : rows) {
        if (row.command == "GO") return row.number;
      }
      return -1;
    };
    expect(goOn(nintendo) == pad::East && goOn(xbox) == pad::South,
           "GO is A: on the right on a Nintendo pad, at the bottom on an Xbox pad");

    // Each flight map is found, by its USB id or by its name, saves and comes
    // back the same, and has no two rows answering one control.
    struct Stick {
      const char* label;
      std::string name;
      unsigned vendor, product;
    };
    const Stick sticks[] = {
      {"Extreme 3D Pro", "Logitech Extreme 3D", 0x046d, 0xc215},
      {"X56 stick", "Saitek Pro Flight X-56 Rhino Stick", 0x0738, 0x2221},
      {"X56 throttle", "Saitek Pro Flight X-56 Rhino Throttle", 0x0738, 0xa221},
      {"X56 stick by name", "Logitech X56 H.O.T.A.S. Stick", 0x046d, 0x9999},
      {"X52", "Saitek X52 Flight Control System", 0x06a3, 0x0255},
      {"X52 Pro", "Saitek X52 Pro Flight Control System", 0x06a3, 0x0762},
      {"T.16000M", "T.16000M", 0x044f, 0xb10a},
    };
    for (const Stick& s : sticks) {
      const auto rows = joystickMapRows(s.name, s.vendor, s.product);
      bool saved = true;
      int clashes = 0;
      for (std::size_t i = 0; i < rows.size(); ++i) {
        auto back = rowFromLine(rowToLine(rows[i]));
        if (!back || rowToLine(*back) != rowToLine(rows[i])) saved = false;
        for (std::size_t j = i + 1; j < rows.size(); ++j) {
          if (overlaps(rows[i], rows[j])) ++clashes;
        }
      }
      expect(!rows.empty() && saved && clashes == 0,
             std::string(s.label) + ": " + std::to_string(rows.size()) + " rows, " + std::to_string(clashes) +
               " clashes");
    }
    expect(joystickMapRows("Some Wheel", 0x1234, 0x5678).empty(), "an unknown stick has no ready-made rows");
  }

  std::printf("midi_map: %d failure%s\n", failures, failures == 1 ? "" : "s");
  return failures == 0 ? 0 : 1;
}
