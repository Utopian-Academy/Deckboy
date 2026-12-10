#!/usr/bin/env python3
"""Subtitles' look (CAPTIONS > LOOK): size, place, style, colour, on the picture.

A flat grey clip with a sidecar .srt, on a 1280x720 output, read back with
OUTSNAP. White words, a black box and the grey are easy to tell apart, so each
case is a count of pixels. Cases:

  - the look every cue had: words near the bottom, on a dark box;
  - SIZE 9 (from 4.5): the words twice as tall;
  - PLACE TOP: the words in the top half;
  - STYLE OUTLINE: no box (few dark pixels), the words still there;
  - COLOUR yellow: yellow words, no white ones;
  - STUCK TO THE PICTURE: the cue at half size, the words inside its picture
    and half as tall;
  - the MONITOR with no output on shows them (UISNAP differs with them off);
  - after a restart: the look is kept with the show.

    py -3 tools/check_subtitle_look.py [--exe build/windows/Release/Deckboy.exe]
"""
import argparse
import os
import re
import subprocess
import sys
import tempfile
import time

from PIL import Image, ImageChops

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import deckboy_testroot  # noqa: E402
from check_loop_seam import send  # noqa: E402

failures = 0
W, H = 1280, 720


def check(ok, name, detail=""):
    global failures
    print("  %-60s %s" % (name, "ok" if ok else "FAIL  %s" % (detail,)), flush=True)
    if not ok:
        failures += 1


class Desk:
    def __init__(self, exe, root, port, show):
        env = dict(os.environ, DECKBOY_ROOT=root, DECKBOY_COMPANION_PORT=str(port), DECKBOY_HIDE_WINDOWS="1",
                   DECKBOY_SURF_MOON_AGE="14.77", SDL_AUDIODRIVER="dummy")
        self.port = port
        self.root = root
        self.out = open(os.path.join(root, "log-%d.txt" % int(time.time() * 1000)), "w")
        self.proc = subprocess.Popen([exe, show], env=env, cwd=os.path.dirname(exe), stdout=self.out,
                                     stderr=subprocess.STDOUT)
        for _ in range(120):
            try:
                send(port, "HELP", timeout=1.0)
                break
            except OSError:
                time.sleep(0.5)
        time.sleep(1.5)
        send(port, "MASTERVOL 0")

    def cmd(self, c):
        reply = send(self.port, c)
        if not reply.startswith("OK"):
            raise RuntimeError(c + ": " + reply)
        return reply

    def snap(self, verb, name):
        path = os.path.join(self.root, name + ".bmp")
        if os.path.exists(path):
            os.remove(path)
        self.cmd("%s %s" % (verb, path))
        end = time.time() + 10
        while time.time() < end:
            if os.path.exists(path):
                try:
                    with Image.open(path) as im:
                        return im.convert("RGB").copy()
                except OSError:
                    pass
            time.sleep(0.05)
        raise RuntimeError("no snapshot " + name)

    def close(self):
        self.proc.terminate()
        try:
            self.proc.wait(timeout=15)
        except subprocess.TimeoutExpired:
            self.proc.kill()
        self.out.close()


def changed_yellow(on, off):
    """Pixels that differ between two snapshots and are yellowish in the first."""
    if on.size != off.size:
        return 0
    a, b = on.load(), off.load()
    w, h = on.size
    n = 0
    for y in range(h):
        for x in range(w):
            r, g, bl = a[x, y]
            r2, g2, b2 = b[x, y]
            if abs(r - r2) + abs(g - g2) + abs(bl - b2) > 90 and r > 140 and g > 120 and bl < 120 and r - bl > 70:
                n += 1
    return n


def measure(im, colour="white"):
    """The words' bounding box and pixel count, and how many pixels are dark (a box)."""
    px = im.load()
    w, h = im.size
    xs, ys, words, dark = [], [], 0, 0
    for y in range(0, h, 2):
        for x in range(0, w, 2):
            r, g, b = px[x, y]
            if colour == "white" and r > 200 and g > 200 and b > 200:
                hit = True
            elif colour == "yellow" and r > 200 and g > 170 and b < 140:
                hit = True
            else:
                hit = False
            if hit:
                xs.append(x)
                ys.append(y)
                words += 1
            elif r < 35 and g < 35 and b < 35:
                dark += 1
    box = (min(xs), min(ys), max(xs), max(ys)) if xs else None
    return box, words, dark


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--exe", default=os.path.join(HERE, "..", "build", "windows", "Release", "Deckboy.exe"))
    ap.add_argument("--port", type=int, default=5780)
    args = ap.parse_args()
    exe = os.path.abspath(args.exe)
    print("check: the subtitles' look\n")

    root = tempfile.mkdtemp(prefix="deckboy-sublook-")
    os.makedirs(os.path.join(root, "data"), exist_ok=True)
    deckboy_testroot.populate(root)
    show = os.path.join(root, "subs.deckboy")
    with open(show, "w", encoding="utf-8") as f:
        f.write("title\tSubs\nupdate_check\t0\n")
    # The subtitles INSIDE the file (mov_text): the desk finds a file's own
    # track by itself when the cue is taken.
    clip = os.path.join(root, "grey.mp4")
    srt = os.path.join(root, "grey.srt")
    with open(srt, "w", encoding="utf-8") as f:
        f.write("1\n00:00:00,000 --> 00:00:30,000\nHello from the subtitles\n\n")
    subprocess.run(["ffmpeg", "-y", "-v", "error", "-f", "lavfi", "-i", "color=c=0x404040:s=1280x720:r=25:d=30",
                    "-i", srt, "-map", "0:v", "-map", "1:s", "-c:v", "libx264", "-pix_fmt", "yuv420p",
                    "-c:s", "mov_text", clip], capture_output=True, check=True)
    listing = os.path.join(root, "drop.txt")
    with open(listing, "w", encoding="utf-8") as f:
        f.write(clip + "\n")

    d = Desk(exe, root, args.port, show)
    try:
        for c in ("VIDEO 1280x720", "DROPTEST " + listing):
            d.cmd(c)
        time.sleep(2.0)
        d.cmd("SELECT 1")
        look = d.cmd("SUBTITLE LOOK")
        check("size=4.5" in look and "place=bottom" in look and "style=box" in look and "#FFFFFF" in look,
              "a new cue has the look every cue had", look)

        # The monitor with no output on: yellow words on it. Another cue is
        # selected (so the inspector says nothing of these), and the toasts
        # have gone before each snapshot.
        d.cmd("SUBTITLE LOOK COLOUR yellow")
        d.cmd("TAKE")
        d.cmd("PAUSE")
        d.cmd("SEEK 2")
        d.cmd("PATTERN ADD full-blue")
        d.cmd("SELECT 2")
        time.sleep(6.0)
        ui_on = d.snap("UISNAP", "ui_on")
        d.cmd("SUBTITLE OFF")
        time.sleep(6.0)
        ui_off = d.snap("UISNAP", "ui_off")
        d.cmd("SUBTITLE ON")
        # What CHANGED between the two, and is yellowish with them on. A
        # strict "yellow" count found 59 px on a 1080p desk and 3 on the
        # Linux runner's 1280x992 one, where the monitor is small and the
        # words anti-aliased (they were there: 12-09); a loose one finds the
        # yellow-green theme everywhere. The difference is neither.
        on_monitor = changed_yellow(ui_on, ui_off)
        check(on_monitor > 20, "the monitor shows them with no output on (%d yellow px that are not there with them off)"
              % on_monitor)
        d.cmd("SELECT 1")
        d.cmd("SUBTITLE LOOK COLOUR white")

        d.cmd("OUTPUT ON")
        time.sleep(1.0)
        d.cmd("SEEK 2")
        time.sleep(0.6)

        box, words, dark = measure(d.snap("OUTSNAP", "default"))
        check(box is not None and box[1] > H * 0.75 and dark > 2000,
              "default: words near the bottom, on a dark box", (box, dark))
        h0 = box[3] - box[1] if box else 0

        d.cmd("SUBTITLE LOOK SIZE 9")
        time.sleep(0.4)
        box2, _, _ = measure(d.snap("OUTSNAP", "size9"))
        h2 = box2[3] - box2[1] if box2 else 0
        check(box2 is not None and 1.6 < h2 / max(1, h0) < 2.4, "SIZE 9: the words twice as tall (%d -> %d px)" % (h0, h2))
        d.cmd("SUBTITLE LOOK SIZE 4.5")

        d.cmd("SUBTITLE LOOK PLACE TOP")
        time.sleep(0.4)
        box3, _, _ = measure(d.snap("OUTSNAP", "top"))
        check(box3 is not None and box3[3] < H * 0.25, "PLACE TOP: the words at the top", box3)
        d.cmd("SUBTITLE LOOK PLACE BOTTOM")

        d.cmd("SUBTITLE LOOK STYLE OUTLINE")
        time.sleep(0.4)
        box4, words4, dark4 = measure(d.snap("OUTSNAP", "outline"))
        check(box4 is not None and words4 > 0 and dark4 < dark * 0.6,
              "STYLE OUTLINE: no box (%d dark px, the box had %d)" % (dark4, dark))

        d.cmd("SUBTITLE LOOK STYLE SHADOW")
        d.cmd("SUBTITLE LOOK COLOUR yellow")
        time.sleep(0.4)
        im = d.snap("OUTSNAP", "yellow")
        _, yellow, _ = measure(im, "yellow")
        _, white, _ = measure(im, "white")
        check(yellow > 50 and white < 5, "COLOUR yellow: yellow words, no white (%d / %d)" % (yellow, white))
        d.cmd("SUBTITLE LOOK COLOUR white")
        d.cmd("SUBTITLE LOOK STYLE BOX")

        # Stuck to the picture: half size, centred.
        d.cmd("SCALE 0.5")
        time.sleep(0.6)
        box5, _, _ = measure(d.snap("OUTSNAP", "half"))
        h5 = box5[3] - box5[1] if box5 else 0
        inside = box5 is not None and box5[0] >= W * 0.25 - 2 and box5[2] <= W * 0.75 + 2 and \
            box5[1] >= H * 0.25 - 2 and box5[3] <= H * 0.75 + 2
        check(inside and 0.35 < h5 / max(1, h0) < 0.65,
              "the cue at half size: the words inside its picture, half as tall", (box5, h0, h5))
        d.cmd("SCALE 1")
        d.cmd("SUBTITLE LOOK SIZE 6")
        d.cmd("SUBTITLE LOOK PLACE TOP")
        time.sleep(1.5)   # the autosave
    finally:
        d.close()

    d = Desk(exe, root, args.port + 1, show)
    try:
        d.cmd("SELECT 1")
        look = d.cmd("SUBTITLE LOOK")
        check("size=6" in look and "place=top" in look, "after a restart: the look is kept with the show", look)
    finally:
        d.close()

    print()
    if failures:
        print("subtitle look: %d FAILED (run folder kept: %s)" % (failures, root))
        return 1
    print("subtitle look: all cases pass")
    return 0


if __name__ == "__main__":
    sys.exit(main())
