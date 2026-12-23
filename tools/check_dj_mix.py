#!/usr/bin/env python3
"""The DJ decks' crossfader on sound and each deck's EQ, in the real app
(app_dj_mix.ipp).

In a throwaway folder (DECKBOY_ROOT), two playlists, each with the starter
pack's song, both playing, in VJ mode:
  - VJ SOUND starts off, and both decks' engines get full gain;
  - SMOOTH at the middle gives each deck about 0.707 (even loudness), and the
    engines are told so, not just the show;
  - SMOOTH at the ends gives the far deck nothing;
  - CUT keeps both at full until the last tenth of the fader;
  - DECKEQ sets a band in dB and KILL, the engine is told, FLAT puts it back;
  - a level out of range is refused;
  - the law and the EQ are written into the show file (autosave) and come
    back when it is opened again.

The sound itself (the curves, the kills, flat staying flat) is measured in
tools/dj_mix_check.cpp; this checks the app gives the audio threads the right
numbers.

    python3 tools/check_dj_mix.py [--exe build/linux/Deckboy]
"""
import argparse
import os
import random
import re
import shutil
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import deckboy_testroot  # noqa: E402
from check_loop_seam import send  # noqa: E402
from check_info_panel import Desk  # noqa: E402

failures = 0


def check(ok, name, detail=""):
    global failures
    print("  %-62s %s" % (name, "ok" if ok else "FAIL  %s" % (detail,)), flush=True)
    if not ok:
        failures += 1


def field(reply, key):
    m = re.search(r"\b%s=([-+0-9.,]+|KILL|unknown|[a-z]+)" % key, reply)
    return m.group(1) if m else None


def num(reply, key):
    v = field(reply, key)
    try:
        return float(v)
    except (TypeError, ValueError):
        return None


def settle(port, command, key, want, tol=0.01, seconds=5.0):
    """Ask until the engine's number (published each tick) arrives."""
    end = time.time() + seconds
    reply = ""
    while time.time() < end:
        reply = send(port, command)
        v = num(reply, key)
        if v is not None and abs(v - want) <= tol:
            return True, reply
        time.sleep(0.1)
    return False, reply


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--exe", default=os.path.join(HERE, "..", "build", "linux", "Deckboy"))
    args = ap.parse_args()
    exe = os.path.abspath(args.exe)
    root = tempfile.mkdtemp(prefix="deckboy-dj-mix-")
    deckboy_testroot.populate(root)
    song = os.path.join(root, "soft-circuit.wav")
    shutil.copy(os.path.join(HERE, "..", "data", "demos", "starter-pack", "media", "soft-circuit.wav"), song)
    listing = os.path.join(root, "drop.txt")
    with open(listing, "w") as f:
        f.write(song + "\n")
    port = random.randrange(46000, 50000)
    env = {"SDL_VIDEO_DRIVER": os.environ.get("SDL_VIDEO_DRIVER", "offscreen")}
    show = os.path.join(root, "data", "default.deckboy")
    desk = Desk(exe, root, port, "", env)
    try:
        desk.cmd("STARTUP DISMISS")
        # Full volume, so the engines' gains are the crossfader's alone.
        desk.cmd("MASTERVOL 100%")
        for deck in (1, 2):
            if deck == 2:
                desk.cmd("DECKADD")
            desk.cmd("DECK %d" % deck)
            desk.cmd("DROPTEST " + listing)
            end = time.time() + 30
            while time.time() < end and "cues=1" not in send(port, "DROPTEST"):
                time.sleep(0.3)
            desk.cmd("SELECT 1")
            desk.cmd("PLAY")
        desk.cmd("VJ ON")
        desk.cmd("VJ MIX 0.5")

        reply = desk.cmd("VJ SOUND")
        check(field(reply, "sound") == "off", "the crossfader leaves sound alone at first", reply)
        ok, reply = settle(port, "VJ SOUND", "engine_a", 1.0)
        ok2 = abs((num(reply, "engine_b") or 0) - 1.0) < 0.01
        check(ok and ok2, "and both decks' engines play at full", reply)

        desk.cmd("VJ SOUND SMOOTH")
        ok, reply = settle(port, "VJ SOUND", "engine_a", 0.7071)
        check(ok and abs((num(reply, "engine_b") or 0) - 0.7071) < 0.01,
              "SMOOTH at the middle: both engines at 0.707", reply)

        desk.cmd("VJ MIX 0")
        ok, reply = settle(port, "VJ SOUND", "engine_b", 0.0)
        check(ok and abs((num(reply, "engine_a") or 0) - 1.0) < 0.01,
              "SMOOTH all the way to A: B is silent, A full", reply)

        desk.cmd("VJ SOUND CUT")
        desk.cmd("VJ MIX 0.85")
        ok, reply = settle(port, "VJ SOUND", "engine_b", 1.0)
        check(ok and abs((num(reply, "engine_a") or 0) - 1.0) < 0.01,
              "CUT keeps both at full until the last tenth", reply)
        desk.cmd("VJ MIX 1")
        ok, reply = settle(port, "VJ SOUND", "engine_a", 0.0)
        check(ok, "and cuts A at B's end", reply)

        reply = send(port, "VJ SOUND LOUD")
        check(not reply.startswith("OK"), "an unknown law is refused", reply)

        desk.cmd("DECK 1")
        reply = desk.cmd("DECKEQ")
        check(field(reply, "low") == "0", "a deck's EQ starts flat", reply)
        desk.cmd("DECKEQ LOW KILL")
        desk.cmd("DECKEQ HIGH 3")
        reply = desk.cmd("DECKEQ")
        check(field(reply, "low") == "KILL" and field(reply, "high") == "+3", "LOW KILL and HIGH +3 are kept", reply)
        end = time.time() + 5
        while time.time() < end and field(reply, "engine") != "-40.0,0.0,3.0":
            time.sleep(0.1)
            reply = desk.cmd("DECKEQ")
        check(field(reply, "engine") == "-40.0,0.0,3.0", "and the deck's engine is told", reply)
        reply = send(port, "DECKEQ MID 9")
        check(not reply.startswith("OK"), "a level past +6 dB is refused", reply)

        # The show saves itself to its file (autosave) within a moment.
        end = time.time() + 15
        saved = ""
        while time.time() < end:
            if os.path.exists(show):
                saved = open(show, encoding="utf-8", errors="replace").read()
                if "vj_sound\tcut" in saved and "deck_eq\t" in saved:
                    break
            time.sleep(0.3)
        check("vj_sound\tcut" in saved and "deck_eq\t" in saved, "the law and the EQ are written into the show file")
    finally:
        # A clean quit, so the next start finds no crash marker to recover from.
        desk.close()

    try:
        desk = Desk(exe, root, port + 1, show, env)
    except OSError:
        logs = sorted(f for f in os.listdir(root) if f.startswith("log-"))
        if logs:
            print(open(os.path.join(root, logs[-1]), errors="replace").read()[-3000:])
        raise
    try:
        time.sleep(1.0)
        send(port + 1, "STARTUP DISMISS")
        reply = send(port + 1, "VJ SOUND")
        check(field(reply, "sound") == "cut", "the law comes back with the show", reply)
        send(port + 1, "DECK 1")
        reply = send(port + 1, "DECKEQ")
        check(field(reply, "low") == "KILL" and field(reply, "high") == "+3", "and so does the EQ", reply)
        desk.cmd("DECKEQ FLAT")
        reply = desk.cmd("DECKEQ")
        check(field(reply, "low") == "0" and field(reply, "high") == "0", "FLAT puts every band back to 0 dB", reply)
    finally:
        desk.close()
    print("all DJ mix checks pass" if failures == 0 else "%d FAILED" % failures)
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
