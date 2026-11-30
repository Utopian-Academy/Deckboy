#!/usr/bin/env python3
"""Game controllers: the ready-made maps, through SDL's own virtual controllers.

A virtual controller sends the same SDL events a real one does, so this runs
with no controller in the room (CI included). Cases:

  GAMEPAD (a standard pad: A at the bottom)
  - it is listed, its map ready-made;
  - A (confirm) is GO: the selected cue goes on air;
  - D-pad down is NEXT, and held it repeats;
  - the right stick pushed up nudges the master level up;
  - Back tapped does nothing; held one second, BLACKOUT;
  - MAP OFF: the D-pad does nothing; MAP OWN: its rows are in the computer's
    map and the D-pad works again.
  FLIGHT STICK (Logitech Extreme 3D Pro, 046d:c215)
  - the trigger is GO; the hat up is PREV;
  - button 12 is FLY: the stick moves the picture on air, and FLY off puts it
    back where it was.
  AFTER A RESTART: the map's mode and rumble are kept (desk settings).

    py -3 tools/check_controllers.py [--exe build/windows/Release/Deckboy.exe]
"""
import argparse
import os
import re
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import deckboy_testroot  # noqa: E402
from check_loop_seam import send  # noqa: E402

failures = 0

# SDL3's gamepad numbers (core/midi_map.hpp pad::)
SOUTH, EAST, BACK = 0, 1, 4
DPAD_DOWN = 12
RIGHT_Y = 3


def check(ok, name, detail=""):
    global failures
    print("  %-66s %s" % (name, "ok" if ok else "FAIL  %s" % (detail,)), flush=True)
    if not ok:
        failures += 1


def field(port, key, line_prefix="DECK 1 "):
    text = send(port, "STATUS")
    line = next((l for l in text.splitlines() if l.startswith(line_prefix)), text)
    m = re.search(r'\b%s="?([^"\s]*)"?' % key, line)
    if not m:
        m = re.search(r'\b%s="?([^"\s]*)"?' % key, text)
    return m.group(1) if m else None


def wait_for(fn, want, seconds=3.0):
    end = time.time() + seconds
    got = fn()
    while time.time() < end and got != want:
        time.sleep(0.1)
        got = fn()
    return got


def tap(port, kind, index, down=1, up=0, hold=0.08):
    send(port, "CONTROLLERS VIRTUAL %s %d %d" % (kind, index, down))
    time.sleep(hold)
    send(port, "CONTROLLERS VIRTUAL %s %d %d" % (kind, index, up))
    time.sleep(0.25)


class Desk:
    def __init__(self, exe, root, port, show):
        env = dict(os.environ, DECKBOY_ROOT=root, DECKBOY_COMPANION_PORT=str(port), DECKBOY_HIDE_WINDOWS="1",
                   DECKBOY_SURF_MOON_AGE="14.77")
        self.out = open(os.path.join(root, "log-%d.txt" % int(time.time() * 1000)), "w")
        self.proc = subprocess.Popen([exe, show], env=env, cwd=os.path.dirname(exe), stdout=self.out,
                                     stderr=subprocess.STDOUT)
        for _ in range(120):
            try:
                send(port, "HELP", timeout=1.0)
                break
            except OSError:
                time.sleep(0.5)
        time.sleep(1.5)
        send(port, "MASTERVOL 0")

    def close(self):
        self.proc.terminate()
        try:
            self.proc.wait(timeout=15)
        except subprocess.TimeoutExpired:
            self.proc.kill()
        self.out.close()


def listed(port, name):
    reply = send(port, "CONTROLLERS")
    m = re.search(r"\| (\d+) %s \(([^)]*)\)" % re.escape(name), reply)
    return (m.group(1), m.group(2)) if m else (None, reply)


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--exe", default=os.path.join(HERE, "..", "build", "windows", "Release", "Deckboy.exe"))
    ap.add_argument("--port", type=int, default=5730)
    args = ap.parse_args()
    exe = os.path.abspath(args.exe)
    print("check: game controllers\n")

    root = tempfile.mkdtemp(prefix="deckboy-controllers-")
    os.makedirs(os.path.join(root, "data"), exist_ok=True)
    deckboy_testroot.populate(root)
    show = os.path.join(root, "pads.deckboy")
    with open(show, "w", encoding="utf-8") as f:
        f.write("title\tPads\nupdate_check\t0\n")
    port = args.port

    desk = Desk(exe, root, port, show)
    try:
        for c in ("PATTERN ADD full-red", "PATTERN ADD full-green", "PATTERN ADD full-blue",
                  "PATTERN ADD full-white", "TRANSITION CUT", "MASTERVOL 50"):
            send(port, c)
        send(port, "SELECT 1")

        # ── A gamepad ──
        reply = send(port, "CONTROLLERS VIRTUAL ADD 0 0 0 0 0 GAMEPAD")
        check(reply.startswith("OK"), "a virtual gamepad", reply)
        time.sleep(0.6)
        n, info = listed(port, "Deckboy test gamepad")
        check(n is not None and "gamepad" in info and "map ready" in info and "A bottom" in info,
              "listed, its map ready-made, A at the bottom", info)

        tap(port, "BUTTON", SOUTH)
        check(wait_for(lambda: field(port, "active"), "1") == "1", "A (confirm) is GO: cue 1 on air",
              field(port, "active"))

        send(port, "SELECT 1")
        tap(port, "BUTTON", DPAD_DOWN)
        check(wait_for(lambda: field(port, "selected"), "2") == "2", "D-pad down is NEXT", field(port, "selected"))
        send(port, "CONTROLLERS VIRTUAL BUTTON %d 1" % DPAD_DOWN)
        time.sleep(0.75)   # the first press, then a repeat after 0.4 s and every 0.12 s
        send(port, "CONTROLLERS VIRTUAL BUTTON %d 0" % DPAD_DOWN)
        time.sleep(0.2)
        check(field(port, "selected") == "4", "held, it repeats (to cue 4)", field(port, "selected"))

        before = int(field(port, "master_vol") or 0)
        send(port, "CONTROLLERS VIRTUAL AXIS %d -32768" % RIGHT_Y)
        time.sleep(0.3)
        send(port, "CONTROLLERS VIRTUAL AXIS %d 0" % RIGHT_Y)
        time.sleep(0.2)
        after = int(field(port, "master_vol") or 0)
        check(after > before, "right stick up nudges the master level up (%d -> %d %%)" % (before, after))

        tap(port, "BUTTON", BACK, hold=0.2)
        check(field(port, "blackout") == "off", "Back tapped: no blackout", field(port, "blackout"))
        tap(port, "BUTTON", BACK, hold=1.3)
        check(wait_for(lambda: field(port, "blackout"), "on") == "on", "Back held one second: BLACKOUT",
              field(port, "blackout"))
        send(port, "BLACKOUT OFF")

        reply = send(port, "CONTROLLERS MAP %s OFF" % n)
        check(reply.startswith("OK"), "MAP OFF", reply)
        send(port, "SELECT 1")
        tap(port, "BUTTON", DPAD_DOWN)
        time.sleep(0.3)
        check(field(port, "selected") == "1", "with its map off, the D-pad does nothing", field(port, "selected"))
        rows_before = send(port, "MIDIMAP LIST").count('"map"')
        reply = send(port, "CONTROLLERS MAP %s OWN" % n)
        rows_after = send(port, "MIDIMAP LIST").count('"map"')
        check(reply.startswith("OK") and rows_after >= rows_before + 18,
              "MAP OWN: its rows are in the computer's map (%d -> %d)" % (rows_before, rows_after), reply)
        tap(port, "BUTTON", DPAD_DOWN)
        check(wait_for(lambda: field(port, "selected"), "2") == "2", "and the D-pad works again, from them",
              field(port, "selected"))
        send(port, "CONTROLLERS RUMBLE OFF")

        # ── A flight stick: Logitech Extreme 3D Pro ──
        reply = send(port, "CONTROLLERS VIRTUAL ADD 046d c215 12 4 1")
        check(reply.startswith("OK"), "a virtual Extreme 3D Pro", reply)
        time.sleep(0.6)
        n2, info = listed(port, "Deckboy test stick")
        check(n2 is not None and "joystick" in info and "046d:c215" in info and "map ready" in info,
              "listed as a joystick, its map ready-made", info)
        send(port, "SELECT 1")
        tap(port, "BUTTON", 0)
        check(wait_for(lambda: field(port, "active"), "1") == "1", "the trigger is GO", field(port, "active"))
        send(port, "SELECT 3")
        tap(port, "HAT", 0, 1, 0)   # SDL_HAT_UP = 1
        check(wait_for(lambda: field(port, "selected"), "2") == "2", "the hat up is PREV", field(port, "selected"))

        send(port, "SELECT 1")
        home = send(port, "OFFSETX")
        tap(port, "BUTTON", 11)     # button 12: FLY
        check("fly=on" in send(port, "FLY"), "button 12 turns FLY on", send(port, "FLY"))
        send(port, "CONTROLLERS VIRTUAL AXIS 0 32767")
        time.sleep(0.3)
        flown = send(port, "OFFSETX")
        m = re.search(r"(-?[\d.]+)", flown.split(":", 1)[-1])
        check(m is not None and float(m.group(1)) > 100.0, "the stick moves the picture on air", flown)
        send(port, "CONTROLLERS VIRTUAL AXIS 0 0")
        tap(port, "BUTTON", 11)
        time.sleep(0.2)
        check(send(port, "OFFSETX") == home and "fly=off" in send(port, "FLY"),
              "FLY off puts it back", (home, send(port, "OFFSETX")))
        send(port, "CONTROLLERS VIRTUAL REMOVE")
        time.sleep(1.0)   # the autosave
    finally:
        desk.close()

    desk = Desk(exe, root, port + 1, show)
    try:
        reply = send(port + 1, "CONTROLLERS")
        check("rumble=off" in reply, "after a restart: rumble off kept", reply)
        send(port + 1, "CONTROLLERS VIRTUAL ADD 0 0 0 0 0 GAMEPAD")
        time.sleep(0.6)
        n, info = listed(port + 1, "Deckboy test gamepad")
        check("map own" in info, "and the gamepad's map is still its own", info)
        send(port + 1, "CONTROLLERS RUMBLE ON")
        send(port + 1, "CONTROLLERS VIRTUAL REMOVE")
    finally:
        desk.close()

    print()
    if failures:
        print("controllers: %d FAILED (run folder kept: %s)" % (failures, root))
        return 1
    print("controllers: all cases pass")
    return 0


if __name__ == "__main__":
    sys.exit(main())
