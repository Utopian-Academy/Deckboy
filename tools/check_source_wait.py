#!/usr/bin/env python3
"""A camera or window cue taken on air waits for its first frame the way a
video cue does: the output keeps the outgoing picture, and Deckboy's own card
comes up only to say that no picture came (Discussion #15).

In 0.99.435 the waiting card -- green stripes -- went on air at the take,
before the capture had even started, and stayed until the source's first
frame. A person saw "green lines" on the output and the preview at every
switch to a camera, window or browser-window cue.

One output, two cues: 1 a solid RED pattern, 2 a camera that does not exist
(its capture starts and sends nothing). Read with OUTPROBE at the centre.

  - straight after taking the camera, the output still shows red (the hold),
    never the card;
  - within a few seconds the card says there is no picture (not red any more);
  - the camera's row picture is not the red it held (no snapshot taken from
    the outgoing cue).

    py -3 tools/check_source_wait.py [--exe build/windows/Release/Deckboy.exe]
"""
import argparse
import os
import re
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import deckboy_testroot  # noqa: E402
from check_loop_seam import send  # noqa: E402
from check_cue_output import Desk, colour, settle  # noqa: E402

failures = 0


def check(ok, name, detail=""):
    global failures
    print("  %-66s %s" % (name, "ok" if ok else "FAIL  %s" % (detail,)), flush=True)
    if not ok:
        failures += 1


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--exe", default=os.path.join(HERE, "..", "build", "windows", "Release", "Deckboy.exe"))
    ap.add_argument("--port", type=int, default=5674)
    args = ap.parse_args()
    exe = os.path.abspath(args.exe)
    print("check: a source taken on air waits without a card\n")

    root = tempfile.mkdtemp(prefix="deckboy-source-wait-")
    os.makedirs(os.path.join(root, "data"), exist_ok=True)
    deckboy_testroot.populate(root)
    port = args.port

    desk = Desk(exe, root, port)
    try:
        for cmd in ("PATTERN ADD full-red", "CAMERACUE No Such Camera For The Wait Check",
                    "TRANSITION CUT", "OUTPUT SELECT 1", "OUTPUT ON"):
            reply = send(port, cmd)
            check(not reply.startswith("ERR"), cmd, reply)

        send(port, "SELECT 1")
        send(port, "TAKE")
        got = settle(port, 1, "red")
        check(got == "red", "the red pattern is on the output", got)

        send(port, "SELECT 2")
        # With a look of its own, which must not go on the picture it waits
        # under (found 2026-12-31: the red went out inverted).
        reply = send(port, "FX ADD invert 1")
        check(not reply.startswith("ERR"), "the camera's cue has an invert on it", reply)
        send(port, "TAKE")
        # The hold lasts until the camera's first frame or its no-picture card
        # (since 12-17; before, the transition and a second more, then black
        # until the card). This camera does not exist, so its capture stops at
        # about a second and the card comes then: the first 0.6 s is what this
        # can check. The longer hold, for a camera that exists and sends
        # nothing, was measured with NDI Webcam on Windy: no black frame, the
        # held picture until the card at 5 s. A CI runner has no such camera.
        seen = []
        end = time.monotonic() + 0.6
        while time.monotonic() < end:
            seen.append(colour(port, 1))
            time.sleep(0.05)
        not_red = [c for c in seen if c != "red"]
        check(seen and not not_red, "while the camera starts, the output keeps the last picture",
              "%d of %d probes were not red: %s" % (len(not_red), len(seen), not_red[:3]))

        # And then it says so: the card is up, the red is gone.
        end = time.monotonic() + 8.0
        got = colour(port, 1)
        while time.monotonic() < end and got == "red":
            time.sleep(0.2)
            got = colour(port, 1)
        check(got != "red", "a camera that sends nothing gets the no-picture card", got)

        send(port, "SELECT 2")
        reply = send(port, "CUEPICTURE")
        m = re.search(r"picture=(\w+) ready=(\d)", reply)
        check(m is not None and m.group(1) == "snapshot" and m.group(2) == "0",
              "the camera's row picture was not taken from the red it held", reply)
    finally:
        desk.close()

    print("\n%s" % ("all ok" if failures == 0 else "%d FAILED" % failures))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
