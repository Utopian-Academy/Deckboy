"""Every output its own programme: one TAKE, each output with its own transition.

Two outputs show one playlist, whose transition is a 2 s dissolve. The take
goes from a red Colour cue to a blue one, and each output's own picture is
read with OUTSNAP part-way through:

  - Output 2 set to CUT: it is blue at once while Output 1, PLAYLIST'S, is
    still part red, part blue;
  - Output 2 back to PLAYLIST'S: both are mid-dissolve;
  - Output 2 its own 0.4 s dissolve: at 1 s it has finished, Output 1 has not;
  - OUTPUT MONITOR picks the output the desk's monitor shows, and PLAYLIST
    gives it back;
  - the first cue sent to Output 2 alone dissolves in over the playlist's
    picture, and a PLAYLIST'S take over it fades it out (it used to jump
    back to the playlist's old picture first);
  - a MULTI-OUT group dissolves in on each output (it used to cut);
  - a moving pattern keeps moving after its dissolve, on one output's own
    cue, in a MULTI-OUT group and in a MOSAIC (it froze: lanes never
    animated their patterns, 0.99.432).

Usage: python tools/check_output_transitions.py [--exe build/windows/Release/Deckboy.exe]
"""

import argparse
import os
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import deckboy_testroot  # noqa: E402
from check_desk_name import Desk, free_port  # noqa: E402
from check_loop_seam import send  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
failures = 0


def check(ok, name, detail=""):
    global failures
    print("  %-66s %s%s" % (name, "ok" if ok else "FAIL", ("  " + str(detail)) if detail else ""), flush=True)
    failures += not ok


def centre_rgb(path):
    """The mean colour of the middle of a BMP the desk wrote."""
    from PIL import Image
    for _ in range(100):
        try:
            with Image.open(path) as im:
                im = im.convert("RGB")
                w, h = im.size
                box = im.crop((w * 2 // 5, h * 2 // 5, w * 3 // 5, h * 3 // 5)).resize((1, 1))
                return box.getpixel((0, 0))
        except (OSError, ValueError):
            time.sleep(0.05)
    return None


def picture(path):
    """The whole of a BMP the desk wrote, small and grey."""
    from PIL import Image
    for _ in range(100):
        try:
            with Image.open(path) as im:
                return im.convert("L").resize((160, 90))
        except (OSError, ValueError):
            time.sleep(0.05)
    return None


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--exe", default=os.path.join(ROOT, "build", "windows", "Release",
                                                  "Deckboy.exe" if os.name == "nt" else "Deckboy"))
    args = ap.parse_args()
    root = tempfile.mkdtemp(prefix="deckboy-output-transitions-")
    os.makedirs(os.path.join(root, "data"), exist_ok=True)
    deckboy_testroot.populate(root)
    show = os.path.join(root, "show.deckboy")
    with open(show, "w", encoding="utf-8") as out:
        out.write("title\tOutput transitions\nupdate_check\t0\n")
    port = free_port()
    os.environ.setdefault("SDL_AUDIO_DRIVER", "dummy")
    os.environ.setdefault("SDL_AUDIODRIVER", "dummy")
    desk = Desk(os.path.abspath(args.exe), root, show, port)

    def cmd(text):
        reply = send(port, text).strip()
        if not reply.startswith("OK"):
            check(False, text, reply[:160])
        return reply

    def snaps(tag):
        """Each output's own next frame, read as the mean colour of its middle."""
        got = []
        for n in (1, 2):
            path = os.path.join(root, "%s-out%d.bmp" % (tag, n))
            cmd("OUTSNAP %s %d" % (path, n))
            time.sleep(0.12)
            got.append(centre_rgb(path))
        return got

    def red_to_blue(wait):
        cmd("SELECT 1")
        cmd("TAKE")
        time.sleep(3.0)                        # the 2 s dissolve to red is over
        cmd("SELECT 2")
        cmd("TAKE")
        time.sleep(wait)
        return snaps("t%.1f" % wait)

    def mixed(c):
        return c is not None and c[0] > 35 and c[2] > 35

    def blue(c):
        return c is not None and c[0] < 25 and c[2] > 150

    try:
        for text in ("MASTERVOL 0", "TRANSITION 2.0", "TRANSITIONSTYLE CROSSFADE",
                     "PATTERN ADD colour-fill", "SELECT 1", "FILL SET #ff0000",
                     "PATTERN ADD colour-fill", "SELECT 2", "FILL SET #0000ff",
                     "OUTPUT SELECT 1", "OUTPUT ON", "OUTPUT ADD 1", "OUTPUT ON"):
            cmd(text)
            time.sleep(0.3)
        time.sleep(1.0)

        reply = cmd("OUTPUT TRANSITION")
        check("playlist" in reply.lower(), "a new output takes the playlist's transition", reply)

        cmd("OUTPUT TRANSITION CUT")
        o1, o2 = red_to_blue(0.6)
        check(mixed(o1), "Output 1 (PLAYLIST'S) is mid-dissolve 0.6 s into a 2 s take", o1)
        check(blue(o2), "Output 2 (CUT) is already the new cue", o2)

        cmd("OUTPUT TRANSITION PLAYLIST")
        o1, o2 = red_to_blue(0.6)
        check(mixed(o1) and mixed(o2), "both PLAYLIST'S: both mid-dissolve", (o1, o2))

        cmd("OUTPUT TRANSITION CROSSFADE 0.4")
        o1, o2 = red_to_blue(1.0)
        check(mixed(o1), "Output 1 still dissolving at 1 s (2 s, the playlist's)", o1)
        check(blue(o2), "Output 2 done at 1 s (its own 0.4 s dissolve)", o2)

        reply = cmd("OUTPUT MONITOR 2")
        check("output 2" in reply.lower(), "OUTPUT MONITOR 2 puts Output 2 on the desk's monitor", reply)
        reply = cmd("OUTPUT MONITOR PLAYLIST")
        check("playlist" in reply.lower(), "OUTPUT MONITOR PLAYLIST gives the monitor back", reply)
        reply = send(port, "OUTPUT MONITOR 9").strip()
        check(reply.startswith("ERR"), "OUTPUT MONITOR refuses an output that is not there", reply)

        # LANES: back to PLAYLIST'S on Output 2, then a white cue for Output 2 alone.
        cmd("OUTPUT SELECT 2")
        cmd("OUTPUT TRANSITION PLAYLIST")
        cmd("SELECT 1")
        cmd("TAKE")
        time.sleep(3.0)
        cmd("PATTERN ADD colour-fill")
        cmd("SELECT 3")
        cmd("FILL SET #ffffff")
        cmd("CUEOUTPUT 2")
        cmd("TAKE")
        time.sleep(0.6)
        o1, o2 = snaps("lane-in")
        check(o1 is not None and o1[0] > 200 and o1[1] < 30, "Output 1 keeps its picture when a cue goes to Output 2", o1)
        check(o2 is not None and o2[0] > 200 and 60 < o2[1] < 230,
              "the first cue on Output 2 dissolves in (red to white)", o2)
        time.sleep(2.5)
        cmd("SELECT 2")
        cmd("TAKE")
        time.sleep(0.6)
        o1, o2 = snaps("lane-out")
        check(o2 is not None and o2[1] > 60, "a PLAYLIST'S take fades Output 2's own cue out (no jump to the old picture)", o2)
        time.sleep(2.5)
        o1, o2 = snaps("lane-gone")
        check(blue(o1) and blue(o2), "then both outputs show the PLAYLIST'S cue", (o1, o2))

        # MULTI-OUT: red on both, then a group of blue (Output 1) and green (Output 2).
        cmd("PATTERN ADD colour-fill")
        cmd("SELECT 4")
        cmd("FILL SET #0000ff")
        cmd("PATTERN ADD colour-fill")
        cmd("SELECT 5")
        cmd("FILL SET #00ff00")
        cmd("CUEGROUP MAKE 4 5")
        cmd("CUEGROUP MODE MULTIOUT")
        cmd("SELECT 1")
        cmd("TAKE")
        time.sleep(3.0)
        cmd("SELECT 4")
        cmd("TAKE")
        time.sleep(0.6)
        o1, o2 = snaps("multi")
        check(mixed(o1), "MULTI-OUT: Output 1 dissolves (red to blue)", o1)
        check(o2 is not None and o2[0] > 35 and o2[1] > 35, "MULTI-OUT: Output 2 dissolves (red to green)", o2)

        # STILL MOVING: Lumia on one output's own cue, in a MULTI-OUT and in a
        # MOSAIC, read twice 0.8 s apart once the dissolve is over.
        from PIL import ImageChops, ImageStat
        shots = [0]

        def moves(n, name):
            got = []
            for _ in range(2):
                shots[0] += 1
                path = os.path.join(root, "move%d-out%d.bmp" % (shots[0], n))
                cmd("OUTSNAP %s %d" % (path, n))
                time.sleep(0.12)
                got.append(picture(path))
                time.sleep(0.7)
            diff = None if None in got else ImageStat.Stat(ImageChops.difference(got[0], got[1])).mean[0]
            check(diff is not None and diff > 0.5, name, "change %.2f" % diff if diff is not None else "no picture")

        for text in ("PATTERN ADD lumia", "SELECT 7", "CUEOUTPUT 2",
                     "PATTERN ADD lumia", "PATTERN ADD lumia", "CUEGROUP MAKE 8 9", "CUEGROUP MODE MULTIOUT",
                     "PATTERN ADD lumia", "PATTERN ADD lumia", "CUEGROUP MAKE 11 12", "CUEGROUP MODE MOSAIC"):
            cmd(text)
            time.sleep(0.2)
        cmd("SELECT 7")
        cmd("TAKE")
        time.sleep(3.0)
        moves(2, "a pattern on Output 2's own cue keeps moving after its dissolve")
        cmd("SELECT 8")
        cmd("TAKE")
        time.sleep(3.0)
        moves(1, "MULTI-OUT: Output 1's pattern keeps moving after the dissolve")
        moves(2, "MULTI-OUT: Output 2's pattern keeps moving after the dissolve")
        cmd("SELECT 11")
        cmd("TAKE")
        time.sleep(3.0)
        moves(1, "MOSAIC: its patterns keep moving after the dissolve")
    finally:
        desk.close()
    print("\noutput transitions: %s" % ("all cases pass" if not failures else "%d FAILED" % failures))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
