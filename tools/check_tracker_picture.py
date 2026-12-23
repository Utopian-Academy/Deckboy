#!/usr/bin/env python3
"""Picture effects on one channel of the music tracker, seen.

WHY THIS EXISTS. Big Tex asked on 2026-12-22 for each video track of the
tracker to have its own set of effects. An effect that lands on the wrong tile,
on every tile, or on the desk's picture and not on the file answers OK all the
same, so this looks at the pixels of the song rendered to a file:

  1. An effect on channel 1 changes channel 1's tile and leaves channel 2's.
  2. Taken off, bypassed or at nothing, the picture is what it was.
  3. The order of a chain matters, and MOVE changes it.
  4. A knob with an oscillator moves by itself; without one it does not.
  5. Ixx still inverts the tile, before the effects.
  6. The effects come back with a saved show.
  7. The timing command draws every effect in its list on ten channels, and
     the card's picture is the processor's, where this machine has a card.

    python3 tools/check_tracker_picture.py --exe build/Deckboy
"""

import os
import re
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from deckboy_harness import Deckboy, find_ffmpeg, finish, parse_args  # noqa: E402

W, H = 180, 320


def main():
    args = parse_args(__doc__, 5799)
    fails, notes = [], []

    def note(name, ok, info=""):
        print("  %-66s %s" % (name, "ok" if ok else "FAIL  " + str(info)[:300]), flush=True)
        if not ok:
            fails.append("%s -- %s" % (name, str(info)[:300]))

    ffmpeg = find_ffmpeg(args.exe, args.ffmpeg)
    if not ffmpeg:
        print("no ffmpeg: this check needs one to make its clip and read the render back")
        return 1
    os.environ.setdefault("SDL_AUDIO_DRIVER", "dummy")

    def send(app, *words):
        for w in words:
            r = app.send(w)
            if not r.startswith("OK"):
                note("  " + w, False, r)

    def loaded(app):
        deadline = time.monotonic() + 30
        while time.monotonic() < deadline and "loaded=2" not in app.send("MUSIC LOADED"):
            time.sleep(0.25)

    takes = [0]

    def render(app, at=0.5):
        """One moment of the song as RENDER draws it: its RGB, W x H."""
        takes[0] += 1
        out = os.path.join(app.root, "take%d.mp4" % takes[0])
        reply = app.send("MUSIC RENDER %s 1 %dx%d" % (out, W, H))
        if not reply.startswith("OK"):
            return b""
        deadline = time.monotonic() + 60
        while time.monotonic() < deadline:
            time.sleep(0.2)
            if "rendering" not in app.send("MUSIC"):
                break
        return subprocess.run([ffmpeg, "-nostdin", "-v", "error", "-ss", str(at), "-i", out, "-frames:v", "1",
                               "-f", "rawvideo", "-pix_fmt", "rgb24", "-"], capture_output=True).stdout

    def tile(rgb, k):
        """The middle of tile k of two, one over the other, clear of the borders."""
        y0, y1 = k * H // 2 + 16, (k + 1) * H // 2 - 16
        return b"".join(rgb[(y * W + 16) * 3:(y * W + W - 16) * 3] for y in range(y0, y1))

    def apart(a, b):
        """How different two pictures are: the mean over their samples, 0-255."""
        if not a or len(a) != len(b):
            return 255.0
        return sum(abs(x - y) for x, y in zip(a, b)) / len(a)

    with Deckboy(args, prefix="deckboy-tracker-picture-") as app:
        print("check: picture effects on a channel of the music tracker")
        print()
        media = os.path.join(app.root, "media")
        os.makedirs(media, exist_ok=True)
        for name, source in (("one", "testsrc=s=360x640:r=30:d=2"), ("two", "smptebars=s=360x640:r=30:d=2")):
            subprocess.run([ffmpeg, "-nostdin", "-v", "error", "-y", "-f", "lavfi", "-i", source, "-f", "lavfi",
                            "-i", "sine=f=330:d=2:r=48000", "-c:v", "libx264", "-qp", "4", "-pix_fmt", "yuv420p",
                            "-c:a", "aac", "-shortest", os.path.join(media, name + ".mp4")], check=True)
        send(app, "TRACKER MODE MUSIC", "MUSIC NEW", "MUSIC CHANNELS 2", "MUSIC BPM 125",
             "MUSIC INST ADD %s" % os.path.join(media, "one.mp4"), "MUSIC INST ADD %s" % os.path.join(media, "two.mp4"))
        loaded(app)
        # The song starts early enough to run a clip up to its hit. The loudest
        # moment of a steady tone is anyone's guess, and another ffmpeg guesses
        # another one: say where it is, so the rows fall at the same times.
        send(app, "MUSIC INST 1 SET hit=0.000", "MUSIC INST 2 SET hit=0.000")
        send(app, "MUSIC CELL 00 00 1 C-4 01 40 ...", "MUSIC CELL 00 00 2 C-4 02 40 ...")
        plain = render(app)
        same = apart(tile(plain, 0), tile(render(app), 0))
        note("the song renders, the same twice", len(plain) == W * H * 3 and same < 0.5, "%d bytes, %.2f apart" % (len(plain), same))

        send(app, "MUSIC PIC 1 ADD posterise", "MUSIC PIC 1 ADD kaleidoscope")
        both = render(app)
        note("1 effects on channel 1 change its tile", apart(tile(plain, 0), tile(both, 0)) > 8, apart(tile(plain, 0), tile(both, 0)))
        note("1 and leave channel 2's", apart(tile(plain, 1), tile(both, 1)) < 1.5, apart(tile(plain, 1), tile(both, 1)))
        saved = app.saved_show()

        send(app, "MUSIC PIC 1 1 BYPASS ON", "MUSIC PIC 1 2 0")
        off = render(app)
        note("2 bypassed and at nothing, it is what it was", apart(tile(plain, 0), tile(off, 0)) < 0.5, apart(tile(plain, 0), tile(off, 0)))
        send(app, "MUSIC PIC 1 CLEAR")

        send(app, "MUSIC PIC 1 ADD threshold", "MUSIC PIC 1 ADD blur")
        one = render(app)
        send(app, "MUSIC PIC 1 2 MOVE 1")
        other = render(app)
        note("3 the other way round it is another picture", apart(tile(one, 0), tile(other, 0)) > 2, apart(tile(one, 0), tile(other, 0)))
        send(app, "MUSIC PIC 1 CLEAR")

        send(app, "MUSIC PIC 2 ADD threshold")
        still = apart(tile(render(app, 0.2), 1), tile(render(app, 0.7), 1))
        send(app, "MUSIC PIC 2 1 LFO E ON", "MUSIC PIC 2 1 LFO E RATE 1")
        moving = apart(tile(render(app, 0.2), 1), tile(render(app, 0.7), 1))
        note("4 a knob with an oscillator moves by itself", moving > still + 3, "%.2f still, %.2f moving" % (still, moving))
        send(app, "MUSIC PIC 2 CLEAR")

        # Ixx: at the row it lands on, over a colour effect that keeps the shapes.
        send(app, "MUSIC CELL 00 04 2 ... .. .. IFF")
        dark = render(app, 0.63)
        send(app, "MUSIC PIC 2 ADD blur")
        treated = render(app, 0.63)
        note("5 Ixx inverts the tile under an effect too", apart(tile(plain, 1), tile(dark, 1)) > 20 and
             apart(tile(plain, 1), tile(treated, 1)) > 20, "%.1f and %.1f" % (apart(tile(plain, 1), tile(dark, 1)), apart(tile(plain, 1), tile(treated, 1))))

        reply = app.send("MUSIC PIC 1 ADD datamosh")
        note("an effect that needs a whole cue is refused by name", "ERR" in reply and "whole cue" in reply, reply)

        again = Deckboy(args, prefix="deckboy-tracker-picture-back-", extra_args=["--allow-multi-instance"], port=args.port + 1)
        with open(again.show, "w", encoding="utf-8") as f:
            f.write(saved)
        with again as back:
            loaded(back)
            chain = back.send("MUSIC PIC 1")
            note("6 opened again, the chain is there", "1:posterise" in chain and "2:kaleidoscope" in chain, chain)
            shown = render(back)
            note("6 and draws the same picture", apart(tile(both, 0), tile(shown, 0)) < 1.0, apart(tile(both, 0), tile(shown, 0)))
        if fails:
            app.log_excerpt(r"music|tracker|effect", lines=30)

    for chain in ("glow", "colour,mosaic,scanlines", "tape", "feedback"):
        run = subprocess.run([args.exe, "--tracker-picture-bench", chain, "10", "540x960", "20"], capture_output=True, text=True, timeout=300)
        lines = [line.strip() for line in run.stdout.splitlines() if line.strip() and not line.startswith("gpu")]
        near = re.search(r"picture is ([0-9.]+) of 255", run.stdout)
        note("7 ten channels of %s draw" % chain, run.returncode == 0 and "with them" in run.stdout, run.stdout + run.stderr[-200:])
        if near:
            note("7 and the card's picture is the processor's", float(near.group(1)) < 4.0, near.group(0))
        notes.append("; ".join(lines))
    return finish("the tracker's picture effects", fails, notes)


if __name__ == "__main__":
    sys.exit(main())
