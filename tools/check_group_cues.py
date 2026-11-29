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

    print()
    if failures:
        print("group cues: %d FAILED (run folder kept: %s)" % (failures, root))
        return 1
    print("group cues: all cases pass")
    return 0


if __name__ == "__main__":
    sys.exit(main())
