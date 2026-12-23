#!/usr/bin/env python3
"""Deckboy's little companion, your way (Settings > System > FACE).

WHY THIS EXISTS. The roadmap: "Give Deckboy's little companion your personal
touch ... Start with the familiar face and change as much or as little as you
like. Face settings stay separate from playback, routing and outputs." This
drives the real app and looks at the face it draws in the empty programme
monitor:

  * a fresh desk has the familiar face, and FACE STATUS says so
  * every setting answers, and a wrong value is refused with the choices
  * a colour you pick is the face's ink: red pixels appear only with red
  * a bigger face draws more ink than a smaller one, and no stars draw less
  * your lines are kept, listed, and cleared
  * the face is a desk setting: in the desk's settings file, not the show
  * START AGAIN (RESET) gives the familiar face back

    python3 tools/check_face.py --exe build/linux/Deckboy
"""
import argparse
import warnings
import os
import socket
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import deckboy_testroot  # noqa: E402
from check_info_panel import Desk  # noqa: E402
from check_loop_seam import send  # noqa: E402

RED = (206, 38, 52)
warnings.filterwarnings("ignore", category=DeprecationWarning)
fails = []


def note(name, ok, detail=""):
    print("  %-62s %s" % (name, "ok" if ok else "FAIL  %s" % (detail,)), flush=True)
    if not ok:
        fails.append(name)


def free_port():
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def count(img, colour):
    """Pixels of the face's red, blended or not (the stars are drawn see-through)."""
    n = 0
    for p in img.convert("RGB").getdata():
        if p[0] > 110 and p[0] > p[1] + 60 and p[0] > p[2] + 50:
            n += 1
    return n


def ink(desk, name, frames=3):
    """Red ink in the snapshot, the largest of a few frames (it blinks and drifts)."""
    best = 0
    for i in range(frames):
        best = max(best, count(desk.ui("%s-%d" % (name, i)), RED))
        time.sleep(0.4)
    return best


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--exe", default=os.path.join(HERE, "..", "build", "linux", "Deckboy"))
    ap.add_argument("--keep", help="a folder to keep the snapshots in")
    args = ap.parse_args()
    root = tempfile.mkdtemp(prefix="deckboy-face-")
    deckboy_testroot.populate(root)
    show = os.path.join(root, "data", "default.deckboy")
    open(show, "w").write("update_check\t0\n")
    state = os.path.join(root, "state")
    port = free_port()
    desk = Desk(os.path.abspath(args.exe), root, port, show, {"DECKBOY_STATE_DIR": state})
    try:
        print("check: Deckboy's little companion, your way\n")
        status = desk.cmd("FACE")
        note("a fresh desk has the familiar face", "familiar" in status, status)
        before = ink(desk, "familiar")
        note("the familiar face draws no red", before == 0, before)

        reply = send(port, "FACE EYES SQUARE")
        note("a style it does not have is refused, with the choices", reply.startswith("ERR") and "SLEEPY" in reply,
             reply)
        for line, want in (("FACE EYES DOTS", "eyes=dots"), ("FACE MOUTH GRIN", "mouth=grin"),
                           ("FACE MOVEMENT STILL", "movement=still"), ("FACE MOODS OFF", "moods=off"),
                           ("FACE POKES OFF", "pokes=off"), ("FACE TALK YOURS", "talk=yours"),
                           ("FACE COLOUR red", "colour=red")):
            reply = desk.cmd(line)
            note(line + " answers " + want, want in reply and "yours" in reply.split()[2], reply)

        desk.cmd("FACE SIZE 60")
        small = ink(desk, "small")
        note("a red face draws red", small > 0, small)
        desk.cmd("FACE SIZE 150")
        big = ink(desk, "big")
        note("a bigger face draws more of it", big > small * 1.5, (small, big))
        desk.cmd("FACE SIZE 100")
        stars = ink(desk, "stars")
        desk.cmd("FACE STARS OFF")
        starless = ink(desk, "nostars")
        note("no stars draws less", starless < stars, (stars, starless))
        desk.cmd("FACE STARS ON")

        desk.cmd("FACE LINE ADD Break a leg, crew.")
        desk.cmd("FACE LINE ADD Doors in ten.")
        lines = desk.cmd("FACE LINES")
        note("your lines are kept, in order", "Break a leg, crew. | Doors in ten." in lines, lines)
        note("a blank line is refused", send(port, "FACE LINE ADD").startswith("ERR"))

        time.sleep(1.5)   # the desk's settings are written within a second of a change
        deskfile = open(os.path.join(state, "desk-settings.deckboy"), encoding="utf-8").read()
        showfile = open(show, encoding="utf-8").read()
        note("the face is the desk's setting", "face\t1\t1\t100\t1\t0\t0\t0\t1\t2" in deskfile and
             "Doors in ten." in deskfile, [l for l in deskfile.splitlines() if l.startswith("face")])
        note("and never the show's", "face\t" not in showfile and "Doors in ten." not in showfile)

        desk.cmd("FACE LINE CLEAR")
        note("LINE CLEAR clears your lines", desk.cmd("FACE LINES").endswith("none"))
        reply = desk.cmd("FACE RESET")
        note("RESET gives the familiar face back", "familiar" in reply, reply)
        after = ink(desk, "reset")
        note("and its own colour", after == 0, after)
        if args.keep:
            os.makedirs(args.keep, exist_ok=True)
            for name in ("familiar-0", "big-0", "nostars-0"):
                src = os.path.join(root, name + ".bmp")
                if os.path.exists(src):
                    from PIL import Image
                    Image.open(src).save(os.path.join(args.keep, name + ".png"))
    finally:
        desk.close()
    print()
    if fails:
        for f in fails:
            print("FAIL:", f)
        return 1
    print("face: all cases pass")
    return 0


if __name__ == "__main__":
    sys.exit(main())
