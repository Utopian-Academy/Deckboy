#!/usr/bin/env python3
"""The DJ decks' tempo, in the real app (app_dj_tempo.ipp).

In a throwaway folder (DECKBOY_ROOT), with the starter pack's 120 BPM song
dropped in as a cue:
  - TEMPO STATUS starts unknown;
  - TEMPO DETECT finds 120 BPM (within 0.1) and a first beat;
  - SYNC to a VJ tempo of 128 sets the speed to 128/120, and the reply says so;
  - HALF and DOUBLE halve and double it;
  - SET takes a typed tempo and refuses one out of range;
  - the tempo is written into the show file (autosave), and comes back and comes back when it is opened again;
  - a quantised take in VJ mode starts the track on one of its own beats;
  - TEMPO on a cue with no sound (a pattern) is refused.

    python3 tools/check_dj_tempo.py [--exe build/linux/Deckboy]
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
    m = re.search(r"\b%s=([0-9.]+|unknown)" % key, reply)
    return m.group(1) if m else None


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--exe", default=os.path.join(HERE, "..", "build", "linux", "Deckboy"))
    args = ap.parse_args()
    exe = os.path.abspath(args.exe)
    root = tempfile.mkdtemp(prefix="deckboy-dj-tempo-")
    deckboy_testroot.populate(root)
    song = os.path.join(root, "soft-circuit.wav")
    shutil.copy(os.path.join(HERE, "..", "data", "demos", "starter-pack", "media", "soft-circuit.wav"), song)
    listing = os.path.join(root, "drop.txt")
    with open(listing, "w") as f:
        f.write(song + "\n")
    show = ""
    port = random.randrange(42000, 46000)
    env = {"SDL_VIDEO_DRIVER": os.environ.get("SDL_VIDEO_DRIVER", "offscreen")}
    desk = Desk(exe, root, port, "", env)
    try:
        desk.cmd("STARTUP DISMISS")
        desk.cmd("DROPTEST " + listing)
        end = time.time() + 30
        while time.time() < end and "cues=1" not in send(port, "DROPTEST"):
            time.sleep(0.3)
        desk.cmd("SELECT 1")
        reply = send(port, "TEMPO")
        check(reply.startswith("OK") and field(reply, "bpm") == "unknown", "TEMPO starts unknown", reply)

        desk.cmd("TEMPO DETECT")
        bpm = None
        end = time.time() + 60
        while time.time() < end:
            reply = send(port, "TEMPO")
            got = field(reply, "bpm")
            if got and got != "unknown":
                bpm = float(got)
                break
            time.sleep(0.5)
        check(bpm is not None and abs(bpm - 120.0) <= 0.1, "DETECT finds the song's 120 BPM", reply)
        check(field(reply, "first_beat") is not None, "and where its first beat falls", reply)

        desk.cmd("VJ BPM 128")
        reply = send(port, "TEMPO SYNC")
        speed = field(reply, "speed")
        check(speed is not None and abs(float(speed) - 128.0 / 120.0) < 0.002,
              "SYNC to 128 plays it at 128/120 speed", reply)

        reply = send(port, "TEMPO HALF")
        half = field(reply, "bpm")
        check(half not in (None, "unknown") and abs(float(half) - bpm / 2) < 0.006, "HALF halves it", reply)
        reply = send(port, "TEMPO DOUBLE")
        back = field(reply, "bpm")
        check(back not in (None, "unknown") and abs(float(back) - bpm) < 0.011, "DOUBLE brings it back", reply)
        reply = send(port, "TEMPO SET 93.5")
        check(field(reply, "bpm") == "93.5", "SET 93.5 takes a typed tempo", reply)
        reply = send(port, "TEMPO SET 900")
        check(not reply.startswith("OK"), "SET 900 is refused", reply)
        desk.cmd("TEMPO SET 120")

        # The show saves itself to its file (autosave) within a moment.
        end = time.time() + 15
        saved = ""
        while time.time() < end:
            # The scratch show the desk opened with, in its data folder.
            show = os.path.join(root, "data", "default.deckboy")
            if os.path.exists(show):
                saved = open(show, encoding="utf-8", errors="replace").read()
                if "\t120.000000|" in saved:
                    break
            time.sleep(0.3)
        check("\t120.000000|" in saved, "the tempo is written into the show file")
    finally:
        # A clean quit, so the next start finds no crash marker to recover from.
        desk.close()

    try:
        desk = Desk(exe, root, port + 1, show, env)
    except OSError:
        # Say why the second start never answered, from its own log.
        logs = sorted(f for f in os.listdir(root) if f.startswith("log-"))
        if logs:
            print(open(os.path.join(root, logs[-1]), errors="replace").read()[-3000:])
        raise
    try:
        time.sleep(1.0)
        send(port + 1, "STARTUP DISMISS")
        send(port + 1, "SELECT 1")
        reply = send(port + 1, "TEMPO")
        check(field(reply, "bpm") == "120", "the tempo comes back with the show", reply)
        sp = field(reply, "speed")
        check(sp is not None and abs(float(sp) - 128.0 / 120.0) < 0.002, "and so does the synced speed", reply)
        first = float(field(reply, "first_beat") or 0.0)

        # A quantised take in VJ mode starts the track on its matching beat.
        desk.cmd("VJ ON")
        desk.cmd("DECK 1")
        desk.cmd("SELECT 1")
        desk.cmd("VJ QUANTISE beat")
        desk.cmd("TAKE")
        time.sleep(1.2)   # held to the next beat at 128, under half a second
        reply = send(port + 1, "TEMPO")
        start = field(reply, "beat_start")
        beats = (float(start) - first) / 0.5 if start is not None else -1.0
        # Up to a frame late, so within a tenth of a beat of a whole one.
        check(start is not None and beats >= -0.01 and abs(beats - round(beats)) < 0.1,
              "a quantised take starts it on one of its own beats", reply)
        pos = field(send(port + 1, "PROPLAYER PROGRAM STATUS"), "position")
        check(start is not None and pos is not None and float(pos) >= float(start) - 0.01,
              "and the deck plays from there", pos)
        desk.cmd("PATTERN ADD fireside")
        reply = send(port + 1, "TEMPO")
        check(not reply.startswith("OK"), "TEMPO on a pattern, which has no sound, is refused", reply)
    finally:
        desk.close()
    print("all DJ tempo checks pass" if failures == 0 else "%d FAILED" % failures)
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
