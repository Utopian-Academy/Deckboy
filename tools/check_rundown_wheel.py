#!/usr/bin/env python3
"""The Rundown layout's list scrolls with the mouse wheel.

It follows the live cue (two rows above it) and used to ignore the wheel, so a
long rundown could not be read (James 2026-12-02). Cases:
  - the wheel moves the list down and back up, a row a notch;
  - it stops at the ends (the top, and the last row in view);
  - the picture of the list changes when it moves;
  - the next TAKE brings it back to following the live cue.

    py -3 tools/check_rundown_wheel.py [--exe build/windows/Release/Deckboy.exe]
"""
import argparse
import os
import re
import subprocess
import sys
import tempfile
import time

from PIL import Image, ImageChops

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import deckboy_testroot  # noqa: E402
from check_loop_seam import send  # noqa: E402

failures = 0


def check(ok, name, detail=""):
    global failures
    print("  %-56s %s" % (name, "ok" if ok else "FAIL  %s" % (detail,)), flush=True)
    if not ok:
        failures += 1


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--exe", default=os.path.join(HERE, "..", "build", "windows", "Release", "Deckboy.exe"))
    ap.add_argument("--port", type=int, default=5795)
    args = ap.parse_args()
    exe = os.path.abspath(args.exe)
    port = args.port
    print("check: the Rundown list and the mouse wheel\n")

    root = tempfile.mkdtemp(prefix="deckboy-rundown-")
    os.makedirs(os.path.join(root, "data"), exist_ok=True)
    deckboy_testroot.populate(root)
    show = os.path.join(root, "rundown.deckboy")
    with open(show, "w", encoding="utf-8") as f:
        f.write("title\tRundown\nupdate_check\t0\n")
    env = dict(os.environ, DECKBOY_ROOT=root, DECKBOY_COMPANION_PORT=str(port), DECKBOY_HIDE_WINDOWS="1",
               DECKBOY_SURF_MOON_AGE="14.77", SDL_AUDIODRIVER="dummy")
    proc = subprocess.Popen([exe, show, "--ui-size", "2400", "1350"], env=env, cwd=os.path.dirname(exe),
                            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)

    def cmd(c):
        reply = send(port, c)
        if not reply.startswith("OK"):
            raise RuntimeError(c + ": " + reply)
        return reply

    fit = [None]   # rows the list shows: the desk's own count, which the screen decides

    def rows(notches):
        reply = cmd("WHEEL RUNDOWN %d" % notches)
        time.sleep(0.35)   # drawn once, which holds it at the ends
        reply = cmd("WHEEL RUNDOWN 0")
        m = re.search(r"rundown_rows=(-?\d+)", reply)
        f = re.search(r"rundown_fit=(\d+)", reply)
        if f:
            fit[0] = int(f.group(1))
        return int(m.group(1)) if m else None

    def snap(name):
        path = os.path.join(root, name + ".bmp")
        cmd("UISNAP " + path)
        end = time.time() + 10
        while time.time() < end:
            if os.path.exists(path):
                try:
                    with Image.open(path) as im:
                        return im.convert("RGB").copy()
                except OSError:
                    pass
            time.sleep(0.05)
        raise RuntimeError("no snapshot")

    try:
        for _ in range(120):
            try:
                send(port, "HELP", timeout=1.0)
                break
            except OSError:
                time.sleep(0.5)
        time.sleep(1.5)
        cmd("MASTERVOL 0")
        for n in range(40):
            cmd("PATTERN ADD full-%s" % ("red", "green", "blue", "white")[n % 4])
        cmd("LAYOUT rundown")
        cmd("SELECT 1")
        cmd("TAKE")
        time.sleep(1.0)
        before = snap("before")
        check(rows(-5) == 5, "five notches down: five rows down")
        moved = snap("moved")
        check(ImageChops.difference(before, moved).getbbox() is not None, "the list on screen moved")
        check(rows(3) == 2, "three notches up: back up three rows")
        check(rows(50) == 0, "no further than the top", rows(0))
        far = rows(-500)
        # 40 cues, the live one first: the list stops where the last row
        # comes into view, however many rows this screen fits (16 on the
        # Linux runner, 9 here) -- not a fixed range, which only held for one.
        want = None if fit[0] is None else max(0, 40 - fit[0])
        check(far is not None and far == want,
              "no further than the last rows (%s, %s fit: stops at %s)" % (far, fit[0], want))
        cmd("SELECT 2")
        cmd("TAKE")
        time.sleep(0.6)
        check(rows(0) == 0, "the next TAKE follows the live cue again")
    finally:
        proc.terminate()
        try:
            proc.wait(timeout=15)
        except subprocess.TimeoutExpired:
            proc.kill()

    print()
    if failures:
        print("rundown wheel: %d FAILED (run folder kept: %s)" % (failures, root))
        return 1
    print("rundown wheel: all cases pass")
    return 0


if __name__ == "__main__":
    sys.exit(main())
