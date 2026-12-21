#!/usr/bin/env python3
"""A still of a video's frame: the frame it is on becomes a PNG and an image cue.

STILL (and the cue's right-click "still of this frame") writes the frame the
selected video cue is on to Stills/ beside the show and puts an image cue of it
straight after the video. The clip here carries its frame number in bars across
the top of every frame (check_loop_seam.build_clip), so each case reads the
number back out of the PNG and compares it with the frame that was asked for:

  - not playing: the frame a TAKE opens on (the in point);
  - taken, paused and sought: the frame on the playhead;
  - the image cue lands after the video, is selected, and a second still of the
    same frame does not write over the first;
  - a cue that is not a video is refused with a reason.

    py -3 tools/check_still_frame.py [--exe build/windows/Release/Deckboy.exe]
"""
import argparse
import glob
import json
import os
import re
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import deckboy_testroot  # noqa: E402
from check_loop_seam import build_clip, frame_numbers, send  # noqa: E402

RATE = 30
SECONDS = 4.0

failures = 0


def check(ok, name, detail=""):
    global failures
    print("  %-66s %s" % (name, "ok" if ok else "FAIL  %s" % (detail,)), flush=True)
    if not ok:
        failures += 1


def deck_line(port):
    status = send(port, "STATUS")
    return next((line for line in status.splitlines() if line.startswith("DECK 1 ")), "")


def field(line, name):
    match = re.search(r'\b%s=("([^"]*)"|\S+)' % name, line)
    if not match:
        return None
    return match.group(2) if match.group(2) is not None else match.group(1)


def stills(root):
    return sorted(glob.glob(os.path.join(root, "**", "Stills", "*.png"), recursive=True), key=os.path.getmtime)


def wait_for_still(root, count, timeout=20.0):
    end = time.time() + timeout
    while time.time() < end:
        found = stills(root)
        if len(found) >= count:
            time.sleep(0.5)            # the cue goes in on the next tick
            return found
        time.sleep(0.2)
    return stills(root)


def number_in(png):
    seen = frame_numbers(png)
    return seen[0] if seen else None


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--exe", default=os.path.join(HERE, "..", "build", "windows", "Release", "Deckboy.exe"))
    ap.add_argument("--port", type=int, default=5632)
    args = ap.parse_args()
    exe = os.path.abspath(args.exe)
    print("check: a still of a video's frame\n")

    root = tempfile.mkdtemp(prefix="deckboy-still-")
    os.makedirs(os.path.join(root, "data"), exist_ok=True)
    deckboy_testroot.populate(root)
    clip = os.path.join(root, "numbers.mkv")
    build_clip(clip, str(RATE), SECONDS)
    port = args.port
    env = dict(os.environ, DECKBOY_ROOT=root, DECKBOY_COMPANION_PORT=str(port), DECKBOY_HIDE_WINDOWS="1")
    log = open(os.path.join(root, "log.txt"), "w")
    proc = subprocess.Popen([exe, "--import", clip], env=env, cwd=os.path.dirname(exe),
                            stdout=log, stderr=subprocess.STDOUT)
    try:
        for _ in range(120):
            try:
                send(port, "HELP", timeout=1.0)
                break
            except OSError:
                time.sleep(0.5)
        time.sleep(1.5)                    # the probe fills in the clip's rate and length
        send(port, "MASTERVOL 0")
        send(port, "SELECT 1")

        # 1. Not playing, trimmed in to 1 s: the frame a TAKE opens on.
        send(port, "TRIMIN 1.0")
        reply = send(port, "STILL")
        print("    " + reply)
        found = wait_for_still(root, 1)
        check(reply.startswith("OK") and len(found) == 1, "STILL writes a PNG in Stills/", (reply, found))
        got = number_in(found[-1]) if found else None
        check(got == RATE, "not playing: the in point's frame (%d)" % RATE, got)
        line = deck_line(port)
        check(field(line, "selected") == "2", "the image cue is selected, straight after the video",
              field(line, "selected"))
        check((field(line, "cue") or "").startswith("numbers "), "and it is named after the video and the time",
              field(line, "cue"))

        # 2. Taken, paused, sought to 2.5 s: the frame on the playhead.
        send(port, "SELECT 1")
        send(port, "TRIMIN 0")
        send(port, "TAKE")
        time.sleep(1.0)
        send(port, "PAUSE")
        send(port, "SEEK 2.5")
        time.sleep(1.0)
        reply = send(port, "STILL")
        print("    " + reply)
        check("the playhead" in reply, "taken: STILL reads the playhead", reply)
        found = wait_for_still(root, 2)
        got = number_in(found[-1]) if len(found) >= 2 else None
        want = int(2.5 * RATE)
        check(got == want, "taken, paused at 2.5 s: frame %d" % want, got)
        check(field(deck_line(port), "selected") == "2", "the new still goes straight after the video too",
              field(deck_line(port), "selected"))

        # 3. The same frame again is a second file, not the first written over.
        send(port, "SELECT 1")
        send(port, "STILL")
        found = wait_for_still(root, 3)
        check(len(found) == 3 and len(set(found)) == 3, "the same frame twice: two files", found)
        got = number_in(found[-1]) if len(found) >= 3 else None
        check(got == want, "and the second is the same frame", got)

        # 3b. A SIGNED SEEK MOVES FROM THE PLAYHEAD; a bare one is a time from
        # the start (Companion's "Relative" seek sends "SEEK +10", which until
        # 0.99.437 jumped the cue to 0:10). Paused at 2.5 s, so exact.
        def playhead():
            pos = field(deck_line(port), "pos") or ""
            m = re.match(r"(\d+):(\d+(?:\.\d+)?)$", pos)
            return round(int(m.group(1)) * 60 + float(m.group(2)), 1) if m else None
        for line, at in (("SEEK +1", 3.5), ("SEEK -2", 1.5), ("SEEK -9", 0.0), ("SEEK 2.5", 2.5)):
            send(port, line)
            time.sleep(0.3)
            got = playhead()
            check(got == at, "%s: the playhead at %.1f s" % (line, at), got)

        # 4. The same from the cue's right-click menu, as an operator does it.
        send(port, "PRESS OFF")
        send(port, "SELECT 1")
        time.sleep(0.4)
        row = json.loads(send(port, "STATUS JSON")).get("firstCueRow") or [0, 0, 0, 0]
        x, y = row[0] + row[2] // 2, row[1] + row[3] // 2
        send(port, "CLICK %d %d RIGHT" % (x, y))
        time.sleep(0.4)
        pressed = send(port, "PRESS still of this frame")
        send(port, "PRESS OFF")
        where = re.search(r"at (\d+),(\d+) (\d+)x(\d+)", pressed)
        check(where is not None, "a video cue's right-click menu has \"still of this frame\"", pressed)
        if where:
            ix, iy, iw, ih = (int(v) for v in where.groups())
            send(port, "CLICK %d %d" % (ix + iw // 2, iy + ih // 2))
            found = wait_for_still(root, 4)
            got = number_in(found[-1]) if len(found) >= 4 else None
            check(got == want, "and choosing it keeps the playhead's frame", (len(found), got))

        # 5. A reversed cue plays a reversed copy; the still is the frame on
        # screen, so 1 s into the copy of 0..N-1 is frame N-1-30.
        send(port, "SELECT 1")
        send(port, "DIRECTION REVERSE")
        ready = ""
        for _ in range(120):
            ready = send(port, "DIRECTION STATUS")
            if "copy=ready" in ready:
                break
            time.sleep(1.0)
        check("copy=ready" in ready, "reversed: the copy is made", ready)
        send(port, "TAKE")
        time.sleep(1.0)
        send(port, "PAUSE")
        send(port, "SEEK 1.0")
        time.sleep(1.0)
        send(port, "STILL")
        found = wait_for_still(root, 5)
        frames = int(SECONDS * RATE)
        got = number_in(found[-1]) if len(found) >= 5 else None
        check(got == frames - 1 - RATE, "reversed, paused 1 s in: frame %d" % (frames - 1 - RATE), got)

        # 6. An image cue has no frame to keep.
        send(port, "SELECT 2")
        reply = send(port, "STILL")
        print("    " + reply)
        check(reply.startswith("ERR") and "video" in reply, "a cue that is not a video: ERR with the reason", reply)
    finally:
        proc.terminate()
        try:
            proc.wait(timeout=15)
        except subprocess.TimeoutExpired:
            proc.kill()
        log.close()

    print()
    if failures:
        print("still frame: %d FAILED (run folder kept: %s)" % (failures, root))
        return 1
    print("still frame: all cases pass")
    return 0


if __name__ == "__main__":
    sys.exit(main())
