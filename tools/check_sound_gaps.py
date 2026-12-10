#!/usr/bin/env python3
"""Gaps in the sound: counted when they happen, and only then.

A playlist's engine counts each time its sound device asks for audio and
there is not enough queued (MediaEngine::audioUnderruns): the device plays
silence for the rest, which a room hears as a dropout. STATUS gives each
playlist's total (underruns=), and INFO's sound line turns amber with the last
minute's count. This plays a clip on SDL's stand-in device (silent), then:

  - plays it with nothing in the way: no gaps (on CI, where the runners' own
    stand-in device does run dry now and then, this is reported, not judged:
    --report-idle-gaps);
  - starves the device on purpose (TESTAUDIOSTALL 400, a test aid that makes
    the next write wait 0.4 s): a gap is counted, and INFO says so;
  - pauses it: nothing counted while paused;
  - lets it run out: the end is not a gap.

    python tools/check_sound_gaps.py [--exe build/windows/Release/Deckboy.exe]
"""
import argparse
import os
import re
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)
import deckboy_testroot  # noqa: E402
from check_cue_output import Desk, send  # noqa: E402

failures = 0


def check(ok, name, detail=""):
    global failures
    print("  %-62s %s%s" % (name, "ok" if ok else "FAIL", "" if ok else "  " + str(detail)))
    if not ok:
        failures += 1


def gaps(port):
    m = re.search(r"DECK 1 [^\n]*underruns=(\d+)", send(port, "STATUS"))
    return int(m.group(1)) if m else None


def sound_line(port):
    for line in send(port, "INFO").splitlines():
        if "Sound, playlist 1" in line:
            return line.strip()
    return ""


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--exe", default=os.path.join(ROOT, "build", "windows", "Release", "Deckboy.exe"))
    ap.add_argument("--port", type=int, default=5721)
    ap.add_argument("--report-idle-gaps", action="store_true",
                    help="report gaps during plain playback instead of failing on them (CI's stand-in device)")
    args = ap.parse_args()
    os.environ.setdefault("SDL_AUDIO_DRIVER", "dummy")
    os.environ.setdefault("SDL_AUDIODRIVER", "dummy")
    root = tempfile.mkdtemp(prefix="deckboy-sound-gaps-")
    os.makedirs(os.path.join(root, "data"), exist_ok=True)
    deckboy_testroot.populate(root)
    clip = os.path.join(ROOT, "data", "demos", "starter-pack", "media", "tears-of-steel-street.mp4")
    port = args.port
    desk = Desk(os.path.abspath(args.exe), root, port, [clip])
    try:
        send(port, "MASTERVOL 10")   # the stand-in device is silent; a level keeps the buffers non-zero
        send(port, "SELECT 1")
        send(port, "TAKE")
        time.sleep(4.0)
        before = gaps(port)
        check(before is not None, "STATUS has underruns= for the playlist", before)
        if before is None:
            return 1
        if args.report_idle_gaps and before:
            print("  %-62s REPORTED (%d on this runner's stand-in device)" % ("plain playback: no gaps", before))
        else:
            check(before == 0, "plain playback: no gaps", before)
        line = sound_line(port)
        check("gap" not in line, "INFO's sound line says nothing of gaps", line)

        send(port, "TESTAUDIOSTALL 400")
        time.sleep(1.5)
        after = gaps(port)
        check(after is not None and after >= before + 1, "a 0.4 s stall in the feed is counted as a gap",
              (before, after))
        line = sound_line(port)
        check("gap in the sound in the last minute" in line or "gaps in the sound in the last minute" in line,
              "INFO's sound line names it", line)

        send(port, "PAUSE")
        time.sleep(0.5)
        paused = gaps(port)
        time.sleep(2.0)
        check(gaps(port) == paused, "paused: nothing counted", (paused, gaps(port)))
        send(port, "PLAY")

        time.sleep(1.0)
        running = gaps(port)
        # the clip is 10 s; let it run out and drain
        time.sleep(9.0)
        ended = gaps(port)
        if args.report_idle_gaps and ended != running:
            print("  %-62s REPORTED (%s -> %s)" % ("the end of the clip is not a gap", running, ended))
        else:
            check(ended == running, "the end of the clip is not a gap", (running, ended))
    finally:
        desk.close()
    print()
    print("sound gaps: %s" % ("all cases pass" if failures == 0 else "%d FAILED" % failures))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
