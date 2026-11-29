#!/usr/bin/env python3
"""HOLD, RUN and CUT a running transition on the desk (competitor gap #10).

While the focused playlist's transition runs, a strip along the bottom of the
program monitor shows how far through it is, HOLD (RUN when held) and CUT
(James 2026-11-28). The remote verb is Pocket's: TBAR [STATUS] | HOLD | RUN |
CUT, and CUT on its own. Two playing clips and a 4 s crossfade, so the
outgoing clip is a live tail. Cases, read from TBAR STATUS and STATUS JSON:

  - no transition: no strip, and HOLD / RUN / CUT say why not;
  - a transition runs: the strip is drawn;
  - TBAR HOLD stops it where it is: progress does not move for 2 s, past
    the time the transition would have ended;
  - RUN (a click on the strip's button) lets it go on from there;
  - CUT (a click on the strip's CUT) finishes it at once, and the strip goes;
  - CUT over the wire does the same.

The tail's sound (held with the mix, a 30 ms fade on CUT) is not measured
here: the tail does not write to the recording or the deck's tap.

    py -3 tools/check_transition_hold.py [--exe build/windows/Release/Deckboy.exe]
"""
import argparse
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
from check_loop_seam import build_clip, send  # noqa: E402

failures = 0
FADE = 4.0


def check(ok, name, detail=""):
    global failures
    print("  %-66s %s" % (name, "ok" if ok else "FAIL  %s" % (detail,)), flush=True)
    if not ok:
        failures += 1


def tbar(port, sub="STATUS"):
    reply = send(port, "TBAR " + sub)
    out = {"reply": reply}
    for key, value in re.findall(r"(\w+)=([\d.]+)", reply):
        out[key] = float(value)
    return out


def rect(port, name):
    return json.loads(send(port, "STATUS JSON")).get(name) or [0, 0, 0, 0]


def click(port, r):
    send(port, "CLICK %d %d" % (r[0] + r[2] // 2, r[1] + r[3] // 2))


def take_with_fade(port):
    """Clip 1 on air and playing, then a 4 s crossfade to clip 2."""
    send(port, "SELECT 1")
    send(port, "TAKE")
    time.sleep(1.5)
    send(port, "SELECT 2")
    send(port, "TAKE")
    end = time.time() + 5.0
    while time.time() < end and tbar(port).get("active") != 1:
        time.sleep(0.05)


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--exe", default=os.path.join(HERE, "..", "build", "windows", "Release", "Deckboy.exe"))
    ap.add_argument("--port", type=int, default=5658)
    args = ap.parse_args()
    exe = os.path.abspath(args.exe)
    print("check: hold, run and cut a transition\n")

    root = tempfile.mkdtemp(prefix="deckboy-tbar-")
    os.makedirs(os.path.join(root, "data"), exist_ok=True)
    deckboy_testroot.populate(root)
    clips = []
    for name in ("one.mkv", "two.mkv"):
        path = os.path.join(root, name)
        build_clip(path, "30", 20.0)
        clips.append(path)
    port = args.port
    env = dict(os.environ, DECKBOY_ROOT=root, DECKBOY_COMPANION_PORT=str(port), DECKBOY_HIDE_WINDOWS="1",
               DECKBOY_SURF_MOON_AGE="14.77")
    out = open(os.path.join(root, "app.txt"), "w")
    argv = [exe]
    for c in clips:
        argv += ["--import", c]
    proc = subprocess.Popen(argv, env=env, cwd=os.path.dirname(exe), stdout=out, stderr=subprocess.STDOUT)
    try:
        for _ in range(120):
            try:
                send(port, "HELP", timeout=1.0)
                break
            except OSError:
                time.sleep(0.5)
        time.sleep(2.0)
        send(port, "MASTERVOL 0")
        send(port, "OUTPUT ON")
        for cmd in ("TRANSITION STYLE crossfade", "TRANSITION %g" % FADE):
            reply = send(port, cmd)
            check(reply.startswith("OK"), "set up: " + cmd, reply)

        # 1. Nothing running: no strip, and the verbs say why not.
        check(rect(port, "transitionCutRect")[2] == 0, "no transition: no strip")
        for sub in ("HOLD", "RUN", "CUT"):
            reply = send(port, "TBAR " + sub)
            check(reply.startswith("ERR"), "no transition: TBAR %s refused" % sub, reply)

        # 2. A transition runs: the strip is there.
        take_with_fade(port)
        status = tbar(port)
        check(status.get("active") == 1 and 0.0 <= status.get("progress", 1) < 1.0, "a 4 s crossfade is running",
              status["reply"])
        check(rect(port, "transitionCutRect")[2] > 0 and rect(port, "transitionHoldRect")[2] > 0,
              "the strip shows HOLD and CUT", rect(port, "transitionCutRect"))

        # 3. HOLD: it stays where it is, past where it would have ended.
        time.sleep(1.0)
        held = tbar(port, "HOLD")
        check(held.get("held") == 1, "TBAR HOLD holds it", held["reply"])
        time.sleep(FADE)
        later = tbar(port)
        check(later.get("held") == 1 and abs(later.get("progress", -1) - held.get("progress", -2)) < 0.005
              and later.get("active") == 1,
              "held for 4 s: the progress has not moved", (held.get("progress"), later.get("progress")))

        # 4. RUN, from the strip: it goes on from there.
        click(port, rect(port, "transitionHoldRect"))
        time.sleep(0.8)
        ran = tbar(port)
        check(ran.get("held") == 0 and ran.get("progress", 0) > held.get("progress", 1) + 0.1,
              "RUN on the strip: it goes on from where it was", (held.get("progress"), ran["reply"]))
        time.sleep(FADE)
        check(tbar(port).get("active") == 0 and rect(port, "transitionCutRect")[2] == 0,
              "and when it ends, the strip goes", tbar(port)["reply"])

        # 5. CUT on the strip: finished at once.
        send(port, "STOP")
        time.sleep(0.5)
        take_with_fade(port)
        time.sleep(0.5)
        click(port, rect(port, "transitionCutRect"))
        time.sleep(0.2)
        cut = tbar(port)
        check(cut.get("active") == 0 and cut.get("progress") == 1.0, "CUT on the strip finishes it at once",
              cut["reply"])
        time.sleep(0.2)
        check(rect(port, "transitionCutRect")[2] == 0, "and the strip goes")

        # 6. CUT over the wire.
        send(port, "STOP")
        time.sleep(0.5)
        take_with_fade(port)
        time.sleep(0.5)
        reply = send(port, "CUT")
        check(reply.startswith("OK") and "progress=1.000" in reply and "active=0" in reply,
              "CUT over the wire finishes it", reply)
    finally:
        proc.terminate()
        try:
            proc.wait(timeout=15)
        except subprocess.TimeoutExpired:
            proc.kill()
        out.close()

    print()
    if failures:
        print("transition hold: %d FAILED (run folder kept: %s)" % (failures, root))
        return 1
    print("transition hold: all cases pass")
    return 0


if __name__ == "__main__":
    sys.exit(main())
