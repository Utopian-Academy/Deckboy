#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""The test card on two outputs: every switch lands, and ALL turns cards OFF first.

Two window outputs show a full-red cue; each output's picture is read with
OUTPROBE (red = programme, anything else = the card).

  - TESTCARD ALL ON / OFF, six times: both screens follow within 2 s;
  - one output's card on and off, each output in turn: the other keeps red;
  - ALL toggled with ONE card up turns that card OFF (it used to put the
    other's up too, James 12-09: "sticky"), the next press puts both up;
  - the reply to ALL names every output, not the focused one;
  - seven quick switches ending ON, then OFF: both screens follow.

    python tools/check_test_card_toggle.py [--exe build/windows/Release/Deckboy.exe]
"""

import argparse
import os
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import deckboy_testroot  # noqa: E402
from check_cue_output import Desk, colour, send  # noqa: E402

failures = 0


def check(ok, name, detail=""):
    global failures
    print("  %-66s %s" % (name, "ok" if ok else "FAIL  %s" % (detail,)), flush=True)
    if not ok:
        failures += 1


def follows(port, output, want_card, timeout=2.0):
    end = time.time() + timeout
    got = colour(port, output)
    while time.time() < end and (got != "red") == want_card:
        time.sleep(0.05)
        got = colour(port, output)
    return (got != "red") == want_card, got


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--exe", default=os.path.join(HERE, "..", "build", "windows", "Release", "Deckboy.exe"))
    ap.add_argument("--port", type=int, default=5679)
    args = ap.parse_args()
    print("check: the test card on two outputs\n")
    root = tempfile.mkdtemp(prefix="deckboy-test-card-")
    os.makedirs(os.path.join(root, "data"), exist_ok=True)
    deckboy_testroot.populate(root)
    port = args.port
    desk = Desk(os.path.abspath(args.exe), root, port, [])
    try:
        for cmd in ("PATTERN ADD full-red", "TRANSITION CUT", "OUTPUT SELECT 1", "OUTPUT ON",
                    "OUTPUT ADD 1", "OUTPUT ON", "OUTPUT SELECT 1", "SELECT 1", "TAKE"):
            reply = send(port, cmd)
            check(reply.startswith("OK"), "set up: " + cmd, reply)
        ok1, ok2 = follows(port, 1, False, 4.0), follows(port, 2, False, 4.0)
        check(ok1[0] and ok2[0], "both outputs show the red cue", (ok1, ok2))

        for i in range(6):
            send(port, "OUTPUT TESTCARD ALL ON")
            a, b = follows(port, 1, True), follows(port, 2, True)
            send(port, "OUTPUT TESTCARD ALL OFF")
            c, d = follows(port, 1, False), follows(port, 2, False)
            check(a[0] and b[0] and c[0] and d[0], "ALL ON then OFF, round %d: both follow" % (i + 1), (a, b, c, d))

        for n in (1, 2):
            send(port, "OUTPUT SELECT %d" % n)
            send(port, "OUTPUT TESTCARD ON")
            on, other = follows(port, n, True), colour(port, 3 - n)
            send(port, "OUTPUT TESTCARD OFF")
            off = follows(port, n, False)
            check(on[0] and off[0] and other == "red", "output %d's own card, the other keeps red" % n, (on, off, other))

        send(port, "OUTPUT SELECT 1")
        send(port, "OUTPUT TESTCARD ON")
        reply = send(port, "OUTPUT TESTCARD ALL")
        a, b = follows(port, 1, False), follows(port, 2, False)
        check(a[0] and b[0], "ALL with one card up turns it OFF", (reply, a, b))
        check("every output" in reply, "the reply names every output", reply)
        send(port, "OUTPUT TESTCARD ALL")
        a, b = follows(port, 1, True), follows(port, 2, True)
        check(a[0] and b[0], "the next ALL puts both up", (a, b))
        send(port, "OUTPUT TESTCARD ALL")

        for i in range(7):
            send(port, "OUTPUT TESTCARD ALL ON" if i % 2 == 0 else "OUTPUT TESTCARD ALL OFF")
        a, b = follows(port, 1, True), follows(port, 2, True)
        check(a[0] and b[0], "seven quick switches ending ON: both up", (a, b))
        send(port, "OUTPUT TESTCARD ALL OFF")
        a, b = follows(port, 1, False), follows(port, 2, False)
        check(a[0] and b[0], "then OFF: both down", (a, b))
    finally:
        desk.close()
    print("\ntest card toggle: %s" % ("all cases pass" if not failures else "%d FAILED" % failures))
    return 1 if failures else 0


if __name__ == "__main__":
    raise SystemExit(main())
