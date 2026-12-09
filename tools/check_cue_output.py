#!/usr/bin/env python3
"""One output per cue (competitor gap #2): a cue set to one output plays
there only, in a lane of its own, while the other outputs keep what they had.

Two outputs fed by one playlist: 1 a 2 s CLIP, then solid colours 2 RED,
3 GREEN (set to output 2), 4 BLUE, 5 WHITE. Each output's picture is read with OUTPROBE at
its centre. Cases (the rules James set, 2026-11-28):

  - a cue for ALL is on both outputs;
  - a cue for output 2 changes output 2 only; output 1 keeps red;
    STATUS says lanes="2:2";
  - the running order goes on from the last cue taken: SKIP after the lane
    take takes cue 4, not cue 3 again;
  - a cue for ALL takes output 2 back (the lane ends);
  - STOP ends the lane too;
  - a PLAYING clip in a lane: on output 2 while it plays, and when it ends
    (end action STOP) output 2 goes black while output 1 keeps red;
  - CUEOUTPUT refuses a bad output; the setting survives a restart;
  - the desk's frame time with a lane is no worse than without (measured).

    py -3 tools/check_cue_output.py [--exe build/windows/Release/Deckboy.exe]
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
from check_loop_seam import build_clip, send  # noqa: E402

failures = 0


def quick_actions():
    """QuickAction names to the numbers QUICK takes, read from the enum."""
    src = open(os.path.join(HERE, "..", "native", "core", "types.hpp"), encoding="utf-8").read()
    body = src[src.index("enum class QuickAction"):]
    body = body[body.index("{") + 1:body.index("};")]
    body = re.sub(r"//[^\n]*", "", body)
    body = re.sub(r"/\*.*?\*/", "", body, flags=re.S)
    value, ids = -1, {}
    for entry in [e.strip() for e in body.split(",") if e.strip()]:
        if "=" in entry:
            name, num = [x.strip() for x in entry.split("=", 1)]
            value = int(num, 0)
        else:
            name = entry
            value += 1
        ids[name] = value
    return ids


def check(ok, name, detail=""):
    global failures
    print("  %-66s %s" % (name, "ok" if ok else "FAIL  %s" % (detail,)), flush=True)
    if not ok:
        failures += 1


def colour(port, output):
    """The colour at the centre of an output's picture: red/green/blue/white/black/other."""
    reply = send(port, "OUTPROBE %d 0.5 0.5" % output)
    m = re.search(r"r=([\d.]+) g=([\d.]+) b=([\d.]+)", reply)
    if not m:
        return reply
    r, g, b = (float(v) for v in m.groups())
    hi = lambda v: v > 0.6  # noqa: E731
    lo = lambda v: v < 0.25  # noqa: E731
    if hi(r) and lo(g) and lo(b):
        return "red"
    if lo(r) and hi(g) and lo(b):
        return "green"
    if lo(r) and lo(g) and hi(b):
        return "blue"
    if hi(r) and hi(g) and hi(b):
        return "white"
    if lo(r) and lo(g) and lo(b):
        return "black"
    return "other %.2f %.2f %.2f" % (r, g, b)


def settle(port, output, want, timeout=4.0):
    end = time.time() + timeout
    got = colour(port, output)
    while time.time() < end and got != want:
        time.sleep(0.1)
        got = colour(port, output)
    return got


def deck_field(port, key):
    line = next((l for l in send(port, "STATUS").splitlines() if l.startswith("DECK 1 ")), "")
    m = re.search(r'\b%s="?([^"\s]*)"?' % key, line)
    return m.group(1) if m else None


def frame_ms(port, seconds=6.0):
    def read():
        text = send(port, "STATUS 1")
        m = re.search(r"desk_presents=(\d+)", text)
        return int(m.group(1)) if m else 0
    a, t0 = read(), time.monotonic()
    time.sleep(seconds)
    b, t1 = read(), time.monotonic()
    return (t1 - t0) * 1000.0 / (b - a) if b > a else None


class Desk:
    def __init__(self, exe, root, port, imports=()):
        env = dict(os.environ, DECKBOY_ROOT=root, DECKBOY_COMPANION_PORT=str(port), DECKBOY_HIDE_WINDOWS="1",
                   DECKBOY_SURF_MOON_AGE="14.77")
        self.out = open(os.path.join(root, "log-%d.txt" % int(time.time() * 1000)), "w")
        argv = [exe]
        for path in imports:
            argv += ["--import", path]
        self.proc = subprocess.Popen(argv, env=env, cwd=os.path.dirname(exe), stdout=self.out, stderr=subprocess.STDOUT)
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


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--exe", default=os.path.join(HERE, "..", "build", "windows", "Release", "Deckboy.exe"))
    ap.add_argument("--port", type=int, default=5672)
    args = ap.parse_args()
    exe = os.path.abspath(args.exe)
    print("check: one output per cue\n")

    root = tempfile.mkdtemp(prefix="deckboy-cue-output-")
    os.makedirs(os.path.join(root, "data"), exist_ok=True)
    deckboy_testroot.populate(root)
    port = args.port
    clip = os.path.join(root, "clip.mkv")
    build_clip(clip, "30", 2.0)

    desk = Desk(exe, root, port, [clip])
    try:
        for cmd in ("PATTERN ADD full-red", "PATTERN ADD full-green", "PATTERN ADD full-blue",
                    "PATTERN ADD full-white", "TRANSITION CUT",
                    "OUTPUT SELECT 1", "OUTPUT ON", "OUTPUT ADD 1", "OUTPUT ON", "OUTPUT SELECT 1"):
            reply = send(port, cmd)
            check(reply.startswith("OK"), "set up: " + cmd, reply)
        send(port, "SELECT 3")
        reply = send(port, "CUEOUTPUT 2")
        check(reply.startswith("OK") and "output" in reply, "CUEOUTPUT 2 on the green cue", reply)
        check(send(port, "CUEOUTPUT 9").startswith("ERR"), "CUEOUTPUT 9 (no such output) refused")
        where = send(port, "CUEOUTPUT")
        check("Output 2" in where, "CUEOUTPUT says where: Output 2", where)
        time.sleep(1.5)

        # 1. ALL: both outputs.
        send(port, "SELECT 2")
        send(port, "TAKE")
        a, b = settle(port, 1, "red"), settle(port, 2, "red")
        check(a == "red" and b == "red", "a cue for ALL: red on both outputs", (a, b))
        base_ms = frame_ms(port)

        # 2. Output 2 only.
        send(port, "SELECT 3")
        send(port, "TAKE")
        b = settle(port, 2, "green")
        a = colour(port, 1)
        check(b == "green" and a == "red", "a cue for output 2: green there, output 1 keeps red", (a, b))
        check(deck_field(port, "lanes") == "2:3", "STATUS lanes=\"2:3\"", deck_field(port, "lanes"))
        check(deck_field(port, "active") == "2", "the playlist's own cue on air is still red", deck_field(port, "active"))
        lane_ms = frame_ms(port)
        check(base_ms is not None and lane_ms is not None and lane_ms - base_ms <= 1.0,
              "frame time with a lane no worse than 1 ms (%s -> %s ms)" % (
                  "%.2f" % base_ms if base_ms else "?", "%.2f" % lane_ms if lane_ms else "?"))

        # 2b. The lane follows its cue when the list changes under it: a
        # heading inserted above everything moves it to 4; deleting the
        # heading moves it back to 3 (remapped); UNDO of the delete brings the
        # whole earlier list back without a remap, and the lane finds its cue
        # by id at 4 again.
        send(port, "SELECT 1")
        send(port, "SEPARATOR ABOVE top")
        time.sleep(0.3)
        check(deck_field(port, "lanes") == "2:4" and colour(port, 2) == "green",
              "a cue inserted above: the lane's cue is now 4, still green", (deck_field(port, "lanes"), colour(port, 2)))
        send(port, "SELECT 1")
        reply = send(port, "DELETE")
        time.sleep(0.3)
        check(reply.startswith("OK") and deck_field(port, "lanes") == "2:3" and colour(port, 2) == "green",
              "the heading deleted: back to 3, still green", (reply, deck_field(port, "lanes"), colour(port, 2)))
        send(port, "UNDO")
        time.sleep(0.5)
        check(deck_field(port, "lanes") == "2:4" and colour(port, 2) == "green",
              "UNDO of the delete: the lane finds its cue by id at 4", (deck_field(port, "lanes"), colour(port, 2)))
        send(port, "SELECT 1")
        send(port, "DELETE")
        time.sleep(0.3)
        send(port, "SELECT 3")

        # 3. The order goes on from the last cue taken: SKIP takes cue 4.
        send(port, "SKIP")
        a, b = settle(port, 1, "blue"), settle(port, 2, "blue")
        check(a == "blue" and b == "blue", "SKIP after the lane take: blue (cue 4) on both; the lane ended",
              (a, b))
        check(deck_field(port, "lanes") == "", "no lanes after a cue for ALL", deck_field(port, "lanes"))

        # 4. STOP ends a lane too.
        send(port, "SELECT 3")
        send(port, "TAKE")
        settle(port, 2, "green")
        send(port, "STOP")
        time.sleep(0.8)
        check(deck_field(port, "lanes") == "", "STOP ends the lane", deck_field(port, "lanes"))

        # 5. A playing clip in a lane, to its end.
        send(port, "SELECT 2")
        send(port, "TAKE")
        settle(port, 1, "red")
        send(port, "SELECT 1")
        for cmd in ("ENDACTION STOP", "CUEOUTPUT 2"):
            reply = send(port, cmd)
            check(reply.startswith("OK"), "the clip: " + cmd, reply)
        send(port, "TAKE")
        time.sleep(0.8)
        playing = colour(port, 2)
        check(playing not in ("black", "red") and colour(port, 1) == "red",
              "the clip plays on output 2; output 1 keeps red", (playing, colour(port, 1)))
        ended = settle(port, 2, "black", timeout=5.0)
        check(ended == "black" and colour(port, 1) == "red",
              "the clip ends: output 2 black, output 1 still red", (ended, colour(port, 1)))
        time.sleep(1.0)   # the autosave
    finally:
        desk.close()

    # 5. The setting is in the show.
    desk = Desk(exe, root, port + 1)
    try:
        send(port + 1, "SELECT 3")
        reply = send(port + 1, "CUEOUTPUT")
        check("Output 2" in reply, "after a restart, the green cue is still for Output 2",
              reply)
        send(port + 1, "SELECT 2")
        check("PLAYLIST'S" in send(port + 1, "CUEOUTPUT"), "and the red cue for its playlist's outputs", send(port + 1, "CUEOUTPUT"))

        # 6. Only the outputs that show the playlist are offered (James 12-09):
        # a second playlist on its own output 3; stepping the green cue's
        # OUTPUT from Output 2 goes PLAYLIST'S, Output 1, Output 2, never 3.
        ids = quick_actions()
        for cmd in ("DECKADD", "OUTPUT ADD 2", "DECK 1"):
            reply = send(port + 1, cmd)
            check(reply.startswith("OK"), "set up: " + cmd, reply)
        send(port + 1, "SELECT 3")
        seen = []
        for _ in range(4):
            send(port + 1, "QUICK %d" % ids["CueOutputInc"])
            seen.append(send(port + 1, "CUEOUTPUT").replace("OK CUEOUTPUT: output ", ""))
        check(not any("Output 3" in x for x in seen) and any("PLAYLIST'S" in x for x in seen),
              "stepping OUTPUT skips Output 3, which shows only playlist 2", seen)
        reply = send(port + 1, "CUEOUTPUT 3")
        check("plays nowhere" in reply, "CUEOUTPUT 3 says it does not show this playlist", reply)
    finally:
        desk.close()

    print()
    if failures:
        print("cue output: %d FAILED (run folder kept: %s)" % (failures, root))
        return 1
    print("cue output: all cases pass")
    return 0


if __name__ == "__main__":
    sys.exit(main())
