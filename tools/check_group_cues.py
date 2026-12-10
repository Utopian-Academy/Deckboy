#!/usr/bin/env python3
"""Group cues, stage 1 (competitor gap #1): SEQUENCE and MULTI-OUT.

A Group cue plays the cues under it from one GO. The list: 1 WHITE, then
2 RED, 3 GREEN, 4 BLUE (1.2 s each), 5 WHITE; CUEGROUP MAKE 2 4 puts a group
row at 2 with those three under it (3, 4, 5), and WHITE moves to 6. Two
outputs, each read with OUTPROBE at its centre. Cases:

  - MAKE: the group and its cues, in order; UNDO takes the group away again;
  - the running order steps the group, never a child: NEXT from 1 is 2, then 6;
  - SEQUENCE: TAKE the group: red, then green, then blue, each 1.2 s apart
    (by the clock here, +/- 0.5 s);
  - MULTI-OUT: TAKE the group: red on output 1, green on output 2, at once
    (lanes "1:3,2:4"); three cues on two outputs: the third is not shown;
  - FOLD / OPEN; UNGROUP leaves the cues as ordinary ones;
  - a group and its mode come back after a restart.

    py -3 tools/check_group_cues.py [--exe build/windows/Release/Deckboy.exe]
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
from check_cue_output import colour, settle, deck_field  # noqa: E402
from check_loop_seam import send  # noqa: E402

failures = 0


def check(ok, name, detail=""):
    global failures
    print("  %-66s %s" % (name, "ok" if ok else "FAIL  %s" % (detail,)), flush=True)
    if not ok:
        failures += 1


def group_status(port):
    reply = send(port, "CUEGROUP")
    m = re.search(r"group (\d+) mode=(\w+) cues=([\d,]*) folded=(\d)", reply)
    return (int(m.group(1)), m.group(2), m.group(3), m.group(4)) if m else reply


def count_cues(port):
    n = 0
    while True:
        reply = send(port, "SELECT %d" % (n + 1))
        if not reply.startswith("OK"):
            return n
        n += 1
        if n > 50:
            return n


class Desk:
    def __init__(self, exe, root, port, show=None):
        env = dict(os.environ, DECKBOY_ROOT=root, DECKBOY_COMPANION_PORT=str(port), DECKBOY_HIDE_WINDOWS="1",
                   DECKBOY_SURF_MOON_AGE="14.77")
        self.out = open(os.path.join(root, "log-%d.txt" % int(time.time() * 1000)), "w")
        argv = [exe] + ([show] if show else [])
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


def rgb_at(port, x, y, output=1):
    reply = send(port, "OUTPROBE %d %.3f %.3f" % (output, x, y))
    m = re.search(r"r=([\d.]+) g=([\d.]+) b=([\d.]+)", reply)
    return tuple(round(float(v), 2) for v in m.groups()) if m else reply


def name_of(rgb):
    if not isinstance(rgb, tuple):
        return rgb
    r, g, b = rgb
    hi = lambda v: v > 0.75  # noqa: E731
    lo = lambda v: v < 0.2  # noqa: E731
    for name, want in (("red", (1, 0, 0)), ("green", (0, 1, 0)), ("blue", (0, 0, 1)), ("white", (1, 1, 1)),
                       ("black", (0, 0, 0))):
        if all(hi(v) if w else lo(v) for v, w in zip(rgb, want)):
            return name
    return "mix"


def settle_at(port, x, y, want, timeout=4.0):
    end = time.time() + timeout
    got = name_of(rgb_at(port, x, y))
    while time.time() < end and got != want:
        time.sleep(0.1)
        got = name_of(rgb_at(port, x, y))
    return got


def stage2(exe, root, port):
    """LAYERS and MOSAIC: the cues together on one output, dissolving in and
    out, and the group's own end action when they have all ended."""
    print("\n  -- stage 2: LAYERS and MOSAIC --")
    show = os.path.join(root, "groups2.deckboy")
    with open(show, "w", encoding="utf-8") as f:
        f.write("title\tGroups 2\nupdate_check\t0\n")
    desk = Desk(exe, root, port, show)
    try:
        for cmd in ("PATTERN ADD full-white", "PATTERN ADD full-red", "PATTERN ADD full-green",
                    "PATTERN ADD full-blue", "PATTERN ADD full-white", "TRANSITION CUT",
                    "OUTPUT SELECT 1", "OUTPUT ON"):
            send(port, cmd)
        for n in (2, 3, 4):
            send(port, "SELECT %d" % n)
            send(port, "DURATION 30")
        send(port, "CUEGROUP MAKE 2 4")   # group 2: red 3, green 4, blue 5; white 6

        # LAYERS: all three over the whole picture, the first on top.
        send(port, "SELECT 2")
        reply = send(port, "CUEGROUP MODE LAYERS")
        check("mode=layers" in reply, "CUEGROUP MODE LAYERS", reply)
        send(port, "TAKE")
        check(settle_at(port, 0.5, 0.5, "red") == "red", "LAYERS: the first cue (red) is on top",
              rgb_at(port, 0.5, 0.5))
        reply = send(port, "CUEGROUP")
        check("layers=1:3,2:4,3:5" in reply, "layers 1:3,2:4,3:5", reply)

        # MOSAIC, GRID: three cues in a 2x2 grid, the fourth place black.
        send(port, "CUEGROUP MODE MOSAIC")
        send(port, "TAKE")
        places = {(0.25, 0.25): "red", (0.75, 0.25): "green", (0.25, 0.75): "blue", (0.75, 0.75): "black"}
        got = {p: settle_at(port, p[0], p[1], want) for p, want in places.items()}
        check(got == places, "MOSAIC GRID: red, green / blue, black", got)
        # The desk's program monitor shows it too. During a MOSAIC the playlist
        # has no cue of its own on air (its cues play in lanes), and the monitor
        # went black (2026-12-10). The desk's chrome has no pure red or blue,
        # so the grid's red and blue places are the monitor's picture.
        snap = os.path.join(root, "mosaic-desk.bmp")
        send(port, "UISNAP " + snap)
        deadline = time.time() + 5
        while time.time() < deadline and not (os.path.exists(snap) and os.path.getsize(snap) > 0):
            time.sleep(0.1)
        time.sleep(0.3)
        reds = blues = 0
        try:
            from PIL import Image
            im = Image.open(snap).convert("RGB").resize((480, 270))
            for r_, g_, b_ in im.getdata():
                reds += r_ > 200 and g_ < 60 and b_ < 60
                blues += b_ > 200 and r_ < 60 and g_ < 60
        except Exception as e:  # noqa: BLE001
            reds = blues = -1
            print("    (no snapshot: %s)" % e)
        check(reds > 50 and blues > 50, "the desk's monitor shows the MOSAIC (red and blue on the desk)",
              (reds, blues))

        # MOSAIC, 2-UP: two places; the third cue is not shown.
        reply = send(port, "CUEGROUP LAYOUT 2UP")
        check("layout=2up" in reply, "CUEGROUP LAYOUT 2UP", reply)
        send(port, "TAKE")
        a, b = settle_at(port, 0.25, 0.5, "red"), settle_at(port, 0.75, 0.5, "green")
        check((a, b) == ("red", "green"), "2-UP: red left, green right", (a, b))
        check("layers=1:3,2:4 " in send(port, "CUEGROUP"), "2-UP plays two", send(port, "CUEGROUP"))
        send(port, "CUEGROUP LAYOUT GRID")

        # A DISSOLVE IN: white on air, then the group with a 2 s dissolve.
        send(port, "SELECT 1")
        send(port, "TAKE")
        settle_at(port, 0.75, 0.75, "white")
        send(port, "TRANSITION 2")
        send(port, "TRANSITION DISSOLVE")
        send(port, "SELECT 2")
        send(port, "TAKE")
        time.sleep(1.0)
        empty, red = rgb_at(port, 0.75, 0.75), rgb_at(port, 0.25, 0.25)
        check(isinstance(empty, tuple) and 0.2 < empty[0] < 0.8, "1 s in: white fading off the empty place", empty)
        check(isinstance(red, tuple) and red[0] > 0.9 and 0.2 < red[1] < 0.8,
              "1 s in: red showing through the white", red)
        check(settle_at(port, 0.75, 0.75, "black", 3.0) == "black", "after: the empty place is black",
              rgb_at(port, 0.75, 0.75))
        time.sleep(0.3)
        check(deck_field(port, "active") in ("0", "none", "-", "", None), "after: the white cue is off air",
              deck_field(port, "active"))

        # A DISSOLVE OUT: the white cue after the group, the same 2 s.
        send(port, "SELECT 6")
        send(port, "TAKE")
        time.sleep(1.0)
        red = rgb_at(port, 0.25, 0.25)
        check(isinstance(red, tuple) and red[0] > 0.9 and 0.2 < red[1] < 0.8,
              "1 s out: red fading off the white", red)
        check(settle_at(port, 0.25, 0.25, "white", 3.0) == "white", "after: all white", rgb_at(port, 0.25, 0.25))
        time.sleep(0.3)
        send(port, "SELECT 2")
        reply = send(port, "CUEGROUP")
        check("layers= " in reply and "leaving=0" in reply, "after: no layers left", reply)

        # THE GROUP'S END: 1.2 s cues, the group set to FOLLOW: white comes next.
        send(port, "TRANSITION CUT")
        for n in (3, 4, 5):
            send(port, "SELECT %d" % n)
            send(port, "DURATION 1.2")
        send(port, "SELECT 1")
        send(port, "TAKE")
        settle_at(port, 0.75, 0.75, "white")
        send(port, "SELECT 2")
        reply = send(port, "CONTINUE FOLLOW")
        check(reply.startswith("OK"), "CONTINUE FOLLOW on the group", reply)
        send(port, "TAKE")
        check(settle_at(port, 0.75, 0.75, "black", 2.0) == "black", "the group is on (the empty place black)")
        check(settle_at(port, 0.75, 0.75, "white", 4.0) == "white", "when its cues end, the next cue (white)",
              rgb_at(port, 0.75, 0.75))

        # A group NOT set to go on holds its cues' last frames after they end.
        send(port, "SELECT 2")
        send(port, "CONTINUE OFF")
        send(port, "TAKE")
        settle_at(port, 0.25, 0.25, "red")
        time.sleep(2.5)
        held = {p: name_of(rgb_at(port, p[0], p[1])) for p in ((0.25, 0.25), (0.75, 0.25), (0.25, 0.75))}
        check(list(held.values()) == ["red", "green", "blue"], "held: after their end, still red, green, blue", held)
        check(deck_field(port, "active") in ("0", None), "held: nothing new taken", deck_field(port, "active"))

        # A SEQUENCE follows the GROUP's continue after its last cue (not the
        # last cue's own): FOLLOW on the group, white after blue.
        send(port, "SELECT 1")
        send(port, "TAKE")
        settle_at(port, 0.5, 0.5, "white")
        send(port, "SELECT 2")
        send(port, "CUEGROUP MODE SEQUENCE")
        send(port, "CONTINUE FOLLOW")
        send(port, "TAKE")
        check(settle_at(port, 0.5, 0.5, "blue", 4.0) == "blue", "SEQUENCE + FOLLOW: reaches blue")
        check(settle_at(port, 0.5, 0.5, "white", 3.0) == "white", "then the cue after the group (white)",
              rgb_at(port, 0.5, 0.5))
        send(port, "SELECT 2")
        send(port, "CUEGROUP MODE MOSAIC")
        time.sleep(1.0)   # the autosave
    finally:
        desk.close()

    desk = Desk(exe, root, port + 1, show)
    try:
        send(port + 1, "SELECT 2")
        reply = send(port + 1, "CUEGROUP")
        check("mode=mosaic" in reply and "layout=grid" in reply, "after a restart: MOSAIC, GRID", reply)
    finally:
        desk.close()


def stage3(exe, root, port):
    """TIMELINE: each cue at its own start, the first cue on top. The group
    is BLUE (starts at 2 s), GREEN (1 s), RED (0 s), so the centre of the
    output turns red, green, blue as each one starts over the others."""
    print("\n  -- stage 3: TIMELINE --")
    show = os.path.join(root, "groups3.deckboy")
    with open(show, "w", encoding="utf-8") as f:
        f.write("title\tGroups 3\nupdate_check\t0\n")
    desk = Desk(exe, root, port, show)
    try:
        for cmd in ("PATTERN ADD full-white", "PATTERN ADD full-blue", "PATTERN ADD full-green",
                    "PATTERN ADD full-red", "PATTERN ADD full-white", "TRANSITION CUT",
                    "OUTPUT SELECT 1", "OUTPUT ON"):
            send(port, cmd)
        for n in (2, 3, 4):
            send(port, "SELECT %d" % n)
            send(port, "DURATION 30")
        send(port, "CUEGROUP MAKE 2 4")   # group 2: blue 3, green 4, red 5; white 6
        send(port, "SELECT 2")
        reply = send(port, "CUEGROUP MODE TIMELINE")
        check("mode=timeline" in reply, "CUEGROUP MODE TIMELINE", reply)
        send(port, "SELECT 3")
        r1 = send(port, "CUEGROUP START 2")
        send(port, "SELECT 4")
        r2 = send(port, "CUEGROUP START 1")
        check(r1.startswith("OK") and "starts=2,1,0" in r2, "CUEGROUP START: blue 2 s, green 1 s, red 0", (r1, r2))
        send(port, "SELECT 2")
        check(send(port, "CUEGROUP START 1").startswith("ERR"), "START on the group itself is refused")

        # The starts, by the clock here (+/- 0.4 s).
        send(port, "TAKE")
        t0 = time.time()
        seen = []
        while time.time() - t0 < 3.2:
            c = name_of(rgb_at(port, 0.5, 0.5))
            if not seen or seen[-1][0] != c:
                seen.append((c, round(time.time() - t0, 2)))
            time.sleep(0.05)
        order = [c for c, _ in seen if c in ("red", "green", "blue")]
        check(order == ["red", "green", "blue"], "red, then green, then blue on top", seen)
        at = dict(seen)
        if "green" in at and "blue" in at:
            check(abs(at["green"] - 1.0) <= 0.4 and abs(at["blue"] - 2.0) <= 0.4,
                  "green at about 1 s, blue at about 2 s (%.2f, %.2f)" % (at["green"], at["blue"]), seen)

        # PAUSE stops the clock: green waits for PLAY.
        send(port, "TAKE")
        settle_at(port, 0.5, 0.5, "red")
        time.sleep(0.4)
        reply = send(port, "PAUSE")
        time.sleep(1.5)
        check(name_of(rgb_at(port, 0.5, 0.5)) == "red", "paused at 0.4 s: 1.5 s later green has not started", reply)
        reply = send(port, "PLAY")
        check(reply.startswith("OK") and send(port, "CUEGROUP").count("waiting=") == 1, "PLAY", reply)
        check(settle_at(port, 0.5, 0.5, "green", 1.5) == "green", "after PLAY, green starts (0.6 s left)",
              rgb_at(port, 0.5, 0.5))
        check(deck_field(port, "active") == "0", "PLAY took no cue: nothing on the playlist's own engine",
              deck_field(port, "active"))

        # The end: the last start (2 s) plus its 1.2 s, then FOLLOW to white.
        for n in (3, 4, 5):
            send(port, "SELECT %d" % n)
            send(port, "DURATION 1.2")
        send(port, "SELECT 2")
        send(port, "CONTINUE FOLLOW")
        send(port, "TAKE")
        t0 = time.time()
        got = settle_at(port, 0.5, 0.5, "white", 6.0)
        check(got == "white" and 2.8 <= time.time() - t0 <= 4.4,
              "FOLLOW: white after the last cue ends (at %.1f s, about 3.2)" % (time.time() - t0), got)
        time.sleep(1.0)   # the autosave
    finally:
        desk.close()

    desk = Desk(exe, root, port + 1, show)
    try:
        send(port + 1, "SELECT 2")
        reply = send(port + 1, "CUEGROUP")
        check("mode=timeline" in reply and "starts=2,1,0" in reply, "after a restart: TIMELINE, starts 2,1,0", reply)
    finally:
        desk.close()


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--exe", default=os.path.join(HERE, "..", "build", "windows", "Release", "Deckboy.exe"))
    ap.add_argument("--port", type=int, default=5684)
    args = ap.parse_args()
    exe = os.path.abspath(args.exe)
    print("check: group cues (stage 1)\n")

    root = tempfile.mkdtemp(prefix="deckboy-groups-")
    os.makedirs(os.path.join(root, "data"), exist_ok=True)
    deckboy_testroot.populate(root)
    show = os.path.join(root, "groups.deckboy")
    with open(show, "w", encoding="utf-8") as f:
        f.write("title\tGroups\nupdate_check\t0\n")
    port = args.port

    desk = Desk(exe, root, port, show)
    try:
        for cmd in ("PATTERN ADD full-white", "PATTERN ADD full-red", "PATTERN ADD full-green",
                    "PATTERN ADD full-blue", "PATTERN ADD full-white", "TRANSITION CUT",
                    "OUTPUT SELECT 1", "OUTPUT ON", "OUTPUT ADD 1", "OUTPUT ON", "OUTPUT SELECT 1"):
            reply = send(port, cmd)
            check(reply.startswith("OK"), "set up: " + cmd, reply)
        for n in (2, 3, 4):
            send(port, "SELECT %d" % n)
            send(port, "DURATION 1.2")

        # 1. MAKE, and UNDO of it.
        reply = send(port, "CUEGROUP MAKE 2 4")
        check(reply.startswith("OK") and "group at 2" in reply, "CUEGROUP MAKE 2 4: a group at 2", reply)
        check(group_status(port) == (2, "sequence", "3,4,5", "0"), "its cues are 3, 4, 5, in sequence",
              group_status(port))
        check(count_cues(port) == 6, "six rows now", count_cues(port))
        send(port, "UNDO")
        time.sleep(0.4)
        check(count_cues(port) == 5, "UNDO: the group is gone, five cues", count_cues(port))
        send(port, "CUEGROUP MAKE 2 4")
        check(count_cues(port) == 6, "made again", count_cues(port))

        # 2. The order steps the group, never a child.
        send(port, "SELECT 1")
        send(port, "NEXT")
        check(deck_field(port, "selected") == "2", "NEXT from 1: the group (2)", deck_field(port, "selected"))
        send(port, "NEXT")
        check(deck_field(port, "selected") == "6", "NEXT again: 6, past its cues", deck_field(port, "selected"))

        # 3. SEQUENCE.
        send(port, "SELECT 1")
        send(port, "TAKE")
        settle(port, 1, "white")
        send(port, "SELECT 2")
        send(port, "TAKE")
        t0 = time.time()
        seen = []
        while time.time() - t0 < 5.0:
            c = colour(port, 1)
            if not seen or seen[-1][0] != c:
                seen.append((c, round(time.time() - t0, 2)))
            time.sleep(0.05)
        order = [c for c, _ in seen if c in ("red", "green", "blue")]
        check(order[:3] == ["red", "green", "blue"], "SEQUENCE: red, green, blue in turn", seen)
        times = {c: t for c, t in seen}
        if all(k in times for k in ("red", "green", "blue")):
            gaps = (times["green"] - times["red"], times["blue"] - times["green"])
            check(all(abs(g - 1.2) <= 0.5 for g in gaps), "each 1.2 s apart (%.2f, %.2f s)" % gaps, seen)

        # 4. MULTI-OUT.
        send(port, "SELECT 2")
        reply = send(port, "CUEGROUP MODE MULTIOUT")
        check(reply.startswith("OK") and "mode=multiout" in reply, "CUEGROUP MODE MULTIOUT", reply)
        send(port, "SELECT 1")
        send(port, "TAKE")
        settle(port, 1, "white")
        send(port, "SELECT 2")
        send(port, "TAKE")
        a, b = settle(port, 1, "red"), settle(port, 2, "green")
        check(a == "red" and b == "green", "MULTI-OUT: red on output 1, green on output 2", (a, b))
        check(deck_field(port, "lanes") == "1:3,2:4", "lanes 1:3,2:4 (the third cue has no output)",
              deck_field(port, "lanes"))
        send(port, "STOP")
        time.sleep(0.5)

        # 5. FOLD / OPEN, UNGROUP.
        send(port, "SELECT 2")
        reply = send(port, "CUEGROUP FOLD")
        check(reply.startswith("OK") and group_status(port)[3] == "1", "CUEGROUP FOLD: folded", (reply, group_status(port)))
        send(port, "CUEGROUP OPEN")
        check(group_status(port)[3] == "0", "open again", group_status(port))
        time.sleep(1.0)   # the autosave
    finally:
        desk.close()

    # 6. After a restart: the group, its cues and MULTI-OUT.
    desk = Desk(exe, root, port + 1, show)
    try:
        send(port + 1, "SELECT 2")
        check(group_status(port + 1) == (2, "multiout", "3,4,5", "0"), "after a restart: the group, multi-out",
              group_status(port + 1))
        reply = send(port + 1, "CUEGROUP UNGROUP")
        check(reply.startswith("OK") and count_cues(port + 1) == 5, "UNGROUP: five ordinary cues", reply)
        send(port + 1, "SELECT 2")
        check(send(port + 1, "CUEGROUP").startswith("ERR"), "cue 2 is no longer in a group")
    finally:
        desk.close()

    stage2(exe, root, port + 2)
    stage3(exe, root, port + 4)

    print()
    if failures:
        print("group cues: %d FAILED (run folder kept: %s)" % (failures, root))
        return 1
    print("group cues: all cases pass")
    return 0


if __name__ == "__main__":
    sys.exit(main())
