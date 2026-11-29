#!/usr/bin/env python3
"""Separators and waits in the running order (competitor gap #8).

A SEPARATOR is a heading row ("ACT 2") that nothing plays: GO steps over
it, and TAKE with it selected takes the first real cue after it. A WAIT
keeps the picture that is on air and takes the next cue by itself after its
seconds. Both are Memo cues (Cue::separator for the heading). Cases:

  - SEPARATOR BELOW / ABOVE put the heading where they say;
  - the next TAKE after the cue before it takes the cue after it;
  - TAKE with the separator selected takes the cue after it;
  - WAIT AFTER 2: a TAKE of it keeps the cue on air, and 2 s later (judged by
    the clock here, +/- 0.4 s) the cue after it is on air;
  - bad WAIT values are refused;
  - the heading is still a heading after a restart (saved in the show).

    py -3 tools/check_separators.py [--exe build/windows/Release/Deckboy.exe]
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


def check(ok, name, detail=""):
    global failures
    print("  %-66s %s" % (name, "ok" if ok else "FAIL  %s" % (detail,)), flush=True)
    if not ok:
        failures += 1


def deck_field(port, key):
    line = next((l for l in send(port, "STATUS").splitlines() if l.startswith("DECK 1 ")), "")
    m = re.search(r"\b%s=(\S+)" % key, line)
    return m.group(1) if m else None


def name_of(port, which):
    m = re.search(r'%s_name="([^"]*)"' % which, send(port, "STATUS CUES"))
    return m.group(1) if m else None


def selected_name(port, number):
    send(port, "SELECT %d" % number)
    time.sleep(0.15)
    return name_of(port, "selected")


class Desk:
    def __init__(self, exe, root, port, clips):
        env = dict(os.environ, DECKBOY_ROOT=root, DECKBOY_COMPANION_PORT=str(port), DECKBOY_HIDE_WINDOWS="1",
                   DECKBOY_SURF_MOON_AGE="14.77")
        argv = [exe]
        for c in clips:
            argv += ["--import", c]
        self.out = open(os.path.join(root, "log-%d.txt" % int(time.time() * 1000)), "w")
        self.proc = subprocess.Popen(argv, env=env, cwd=os.path.dirname(exe), stdout=self.out, stderr=subprocess.STDOUT)
        for _ in range(120):
            try:
                send(port, "HELP", timeout=1.0)
                break
            except OSError:
                time.sleep(0.5)
        time.sleep(2.0)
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
    ap.add_argument("--port", type=int, default=5664)
    args = ap.parse_args()
    exe = os.path.abspath(args.exe)
    print("check: separators and waits\n")

    root = tempfile.mkdtemp(prefix="deckboy-separators-")
    os.makedirs(os.path.join(root, "data"), exist_ok=True)
    deckboy_testroot.populate(root)
    clips = []
    for name in ("alpha.mkv", "bravo.mkv", "charlie.mkv"):
        path = os.path.join(root, name)
        build_clip(path, "30", 30.0)
        clips.append(path)
    port = args.port

    desk = Desk(exe, root, port, clips)
    try:
        send(port, "TRANSITION CUT")
        # 1. Where they go: 1 alpha, 2 ACT 2, 3 bravo, 4 charlie, then an INTRO heading on top.
        send(port, "SELECT 1")
        reply = send(port, "SEPARATOR BELOW act 2")
        check(reply.startswith("OK") and "at 2" in reply, "SEPARATOR BELOW: the heading goes after the cue", reply)
        send(port, "SELECT 1")
        reply = send(port, "SEPARATOR ABOVE intro")
        check(reply.startswith("OK") and "at 1" in reply, "SEPARATOR ABOVE: before it", reply)
        names = [selected_name(port, n) for n in range(1, 6)]
        check(names == ["intro", "alpha", "act 2", "bravo", "charlie"], "the running order", names)

        # 2. The next TAKE after alpha (TAKE selects the next cue) steps over ACT 2.
        send(port, "SELECT 2")
        send(port, "TAKE")
        time.sleep(0.6)
        check(name_of(port, "active") == "alpha", "alpha on air", name_of(port, "active"))
        send(port, "SKIP")   # the >| button: the natural next cue
        time.sleep(0.6)
        check(name_of(port, "active") == "bravo", "SKIP (the next cue) steps over the heading to bravo", name_of(port, "active"))

        # 3. TAKE with a heading selected takes the cue after it.
        send(port, "SELECT 1")
        send(port, "TAKE")
        time.sleep(0.6)
        check(name_of(port, "active") == "alpha", "TAKE on the INTRO heading takes alpha", name_of(port, "active"))

        # 4. A wait keeps the picture, then the next cue by itself.
        send(port, "SELECT 4")   # bravo
        reply = send(port, "WAIT AFTER 2")
        check(reply.startswith("OK") and "at 5" in reply, "WAIT AFTER 2: after bravo", reply)
        check(selected_name(port, 5) == "WAIT 2 s", "named WAIT 2 s", selected_name(port, 5))
        send(port, "SELECT 4")
        send(port, "TAKE")
        time.sleep(0.6)
        send(port, "SKIP")          # the natural next cue: the wait
        start = time.time()
        time.sleep(0.5)
        check(name_of(port, "active") == "bravo", "during the wait bravo stays on air", name_of(port, "active"))
        end = start + 5.0
        while time.time() < end and name_of(port, "active") != "charlie":
            time.sleep(0.05)
        waited = time.time() - start
        check(name_of(port, "active") == "charlie" and abs(waited - 2.0) <= 0.4,
              "then charlie, 2 s later (%.2f s)" % waited, name_of(port, "active"))

        # 5. Refused.
        for bad in ("WAIT", "WAIT 0", "WAIT -3", "WAIT AFTER soon"):
            reply = send(port, bad)
            check(reply.startswith("ERR"), "refused: " + bad, reply)
        time.sleep(0.8)   # the autosave
    finally:
        desk.close()

    # 6. After a restart the heading is still one: GO still steps over it.
    desk = Desk(exe, root, port + 1, [])
    try:
        port = port + 1
        names = [selected_name(port, n) for n in range(1, 7)]
        check(names[:4] == ["intro", "alpha", "act 2", "bravo"], "after a restart: the same running order", names)
        send(port, "TRANSITION CUT")
        send(port, "SELECT 2")
        send(port, "TAKE")
        time.sleep(0.6)
        send(port, "SKIP")
        time.sleep(0.6)
        check(name_of(port, "active") == "bravo", "and SKIP still steps over the heading", name_of(port, "active"))
    finally:
        desk.close()

    print()
    if failures:
        print("separators: %d FAILED (run folder kept: %s)" % (failures, root))
        return 1
    print("separators: all cases pass")
    return 0


if __name__ == "__main__":
    sys.exit(main())
