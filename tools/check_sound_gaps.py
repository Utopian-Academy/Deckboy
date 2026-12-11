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
  - lets it run out: the end is not a gap;
  - takes the playlist out of the room (MONITOR ROOM 1 OFF): nothing reaches
    the device (read from the output bus's own capture), and taken back in
    mid-clip, its sound does. (The gap counter's first version let a muted
    playlist through; and before 2026-12-10 a playlist back in the room
    stayed silent: out of it, its decoders had raced to the file's end.)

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


def peak_since(path, offset):
    """The loudest sample the output bus gave the device after `offset` bytes of
    its capture (raw float frames after a 12-byte header)."""
    import struct
    if not os.path.exists(path):
        return None
    data = open(path, "rb").read()
    body = data[max(12, offset):]
    body = body[: len(body) // 4 * 4]
    if not body:
        return 0.0
    values = struct.unpack("<%df" % (len(body) // 4), body)
    return max(abs(v) for v in values)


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
    capture = os.path.join(root, "bus.raw")
    os.environ["DECKBOY_LIMITER_CAPTURE"] = capture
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
        # INFO must AGREE with the counter: quiet with no gaps, naming them when
        # there were some. CI on 22ebbe3c counted one real gap in plain
        # playback (a two-core runner's stand-in device ran dry once; 0 on
        # every other run) and INFO rightly said so -- the old case demanded
        # silence regardless and failed INFO for being correct.
        line = sound_line(port)
        if before:
            check("gap" in line, "INFO's sound line names the gap plain playback had", line)
        else:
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

        # A cue on one output plays in a lane, with an engine of its own: a gap
        # there is the playlist's too (Codex's review: the first version read
        # only the playlist's own engine).
        send(port, "OUTPUT SELECT 1")
        send(port, "OUTPUT ON")
        send(port, "SELECT 1")
        send(port, "CUEOUTPUT 1")
        send(port, "TAKE")
        time.sleep(2.5)
        lanes = re.search(r'DECK 1 [^\n]*lanes="([^"]*)"', send(port, "STATUS"))
        check(lanes is not None and lanes.group(1) != "", "the cue plays in a lane (STATUS lanes=)",
              lanes.group(1) if lanes else None)
        lane_before = gaps(port)
        send(port, "TESTAUDIOSTALL 400")
        time.sleep(1.5)
        lane_after = gaps(port)
        check(lane_before is not None and lane_after is not None and lane_after >= lane_before + 1,
              "a gap in a lane (a cue on one output) is counted", (lane_before, lane_after))
        send(port, "CUEOUTPUT PLAYLIST'S")
        send(port, "OUTPUT OFF")

        # Out of the room: the device must get nothing from this playlist.
        send(port, "OUTPUTFX ADD hpf")        # puts the device on the output bus, whose capture we read
        time.sleep(1.5)
        send(port, "MONITOR ROOM 1 OFF")
        send(port, "SELECT 1")
        send(port, "TAKE")
        time.sleep(1.0)
        start = os.path.getsize(capture) if os.path.exists(capture) else 0
        time.sleep(2.5)
        muted = peak_since(capture, start)
        check(muted is not None and muted < 1e-4, "out of the room: nothing reaches the device", muted)
        send(port, "MONITOR ROOM 1 ON")
        time.sleep(1.0)
        start = os.path.getsize(capture)
        time.sleep(2.0)
        back = peak_since(capture, start)
        check(back is not None and back > 1e-3, "back in the room: the sound reaches it", back)
    finally:
        desk.close()
    print()
    print("sound gaps: %s" % ("all cases pass" if failures == 0 else "%d FAILED" % failures))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
