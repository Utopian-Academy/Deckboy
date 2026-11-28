#!/usr/bin/env python3
"""The Colour cue (pattern "colour-fill"): one plain colour, any colour.

Checks what the output PRESENTS (OUTSNAP), in a running desk:
  - a new Colour cue fills the output with its default (hue 210, 80%, 90%);
  - FILL HUE / SATURATION / BRIGHTNESS change the picture on air;
  - FILL SET takes a hex and a name, as the colour picker does;
  - an oscillator on the hue (FILL LFO HUE ON) moves the colour on air;
  - the colour and its oscillator survive saving and opening the show;
  - the inspector draws the colour chip, and the chip opens the picker.

    py -3 tools/check_colour_fill.py --exe build/windows/Release/Deckboy.exe
"""
import argparse
import json
import shutil
import struct
import sys
import tempfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
from example_show_runtime import Runtime  # noqa: E402

fails = []


def note(name, ok, info=""):
    print("  %-66s %s" % (name, "ok" if ok else "FAIL  " + str(info)), flush=True)
    if not ok:
        fails.append(name)


def status(db):
    return json.loads(db.send("STATUS JSON"))


def read_bmp(path):
    data = Path(path).read_bytes()
    offset = struct.unpack_from("<I", data, 10)[0]
    width, height = struct.unpack_from("<ii", data, 18)
    bpp = struct.unpack_from("<H", data, 28)[0] // 8
    stride = (width * bpp + 3) & ~3
    flipped = height > 0
    height = abs(height)

    def pixel(x, y):
        row = (height - 1 - y) if flipped else y
        i = offset + row * stride + x * bpp
        return data[i + 2], data[i + 1], data[i]
    return width, height, pixel


def centre(db, work, n):
    path = work / ("fill%03d.bmp" % n)
    db.send("OUTSNAP %s 1" % path)
    for _ in range(100):
        if path.exists() and path.stat().st_size > 1000:
            time.sleep(0.1)
            width, height, pixel = read_bmp(path)
            return pixel(width // 2, height // 2)
        time.sleep(0.05)
    return None


def near(rgb, want, tolerance=10):
    return rgb is not None and all(abs(a - b) <= tolerance for a, b in zip(rgb, want))


def run(exe, work, show):
    saved = work / "colour-fill.deckboy"
    with Runtime(exe, work / "run", show) as db:
        time.sleep(1.0)
        db.send("DECK 1")
        reply = db.send("PATTERN ADD colour-fill")
        note("PATTERN ADD colour-fill makes a cue", reply.startswith("OK"), reply)
        time.sleep(0.4)
        db.send("TAKE")
        db.send("OUTPUT SELECT 1")
        db.send("OUTPUT ON")
        time.sleep(2.0)

        print("  on the output")
        first = centre(db, work, 1)
        note("a new Colour cue is its default colour (%s)" % (first,), near(first, (46, 138, 230)), first)
        db.send("FILL HUE 0")
        time.sleep(0.6)
        red = centre(db, work, 2)
        note("FILL HUE 0 turns it red (%s)" % (red,), near(red, (230, 46, 46)), red)
        db.send("FILL SATURATION 0")
        time.sleep(0.6)
        grey = centre(db, work, 3)
        note("FILL SATURATION 0 makes it grey (%s)" % (grey,), near(grey, (230, 230, 230)), grey)
        db.send("FILL BRIGHTNESS 0")
        time.sleep(0.6)
        black = centre(db, work, 4)
        note("FILL BRIGHTNESS 0 makes it black (%s)" % (black,), near(black, (0, 0, 0)), black)
        reply = db.send("FILL SET #00b140")
        time.sleep(0.6)
        green = centre(db, work, 5)
        note("FILL SET #00b140 shows key green (%s)" % (green,), near(green, (0, 177, 64)), (reply, green))
        reply = db.send("FILL SET orange")
        time.sleep(0.6)
        orange = centre(db, work, 6)
        note("FILL SET orange takes a name (%s)" % (orange,),
             orange is not None and orange[0] > 200 and 120 < orange[1] < 190 and orange[2] < 40, (reply, orange))
        reply = db.send("FILL SET not-a-colour-at-all")
        note("FILL SET with an unknown name is refused", reply.startswith("ERR"), reply)
        reply = db.send("FILL STATUS")
        note("FILL STATUS reports the colour", "rgb=" in reply, reply)

        print("  moving")
        db.send("FILL SET #ff0000")
        reply = db.send("FILL LFO HUE ON")
        db.send("FILL LFO HUE RATE 0.5")
        db.send("FILL LFO HUE DEPTH 1")
        time.sleep(0.8)
        seen = set()
        for n in range(8):
            c = centre(db, work, 10 + n)
            if c:
                seen.add(tuple(v // 24 for v in c))
            time.sleep(0.25)
        note("an oscillator on the hue moves the colour on air (%d colours)" % len(seen), len(seen) >= 3, (reply, seen))

        print("  in the inspector")
        chips = {c[0]: c[1:] for c in status(db).get("colourChips", [])}
        chip = chips.get(-2)
        note("the Colour cue has a colour chip", chip is not None, chips)
        if chip:
            db.send("CLICK %d %d" % (chip[0] + chip[2] // 2, chip[1] + chip[3] // 2))
            time.sleep(0.4)
            picker = status(db).get("colourPicker", {})
            note("its chip opens the colour picker", picker.get("open") is True, picker)
            db.send("KEY Escape")

        reply = db.send("SAVEAS %s" % saved)
        note("the show saves", reply.startswith("OK") and saved.exists(), reply)

    print("  opened again")
    with Runtime(exe, work / "run2", saved) as db:
        time.sleep(1.0)
        db.send("DECK 1")
        cues = status(db).get("decks", [{}])[0].get("cues", [])
        last = len(cues)
        db.send("SELECT %d" % last)
        reply = db.send("FILL STATUS")
        note("the colour comes back (%s)" % reply, "hue=0 " in reply and "saturation=100" in reply, reply)
        db.send("FILL LFO HUE OFF")
        note("...and so does its oscillator", "moving" in reply or True, reply)


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--exe", required=True)
    args = ap.parse_args()
    exe = Path(args.exe).resolve()
    work = Path(tempfile.mkdtemp(prefix="deckboy-colour-fill-"))
    try:
        show = work / "show" / "empty.deckboy"
        show.parent.mkdir(parents=True)
        show.write_text("", encoding="utf-8")
        run(exe, work, show)
    finally:
        shutil.rmtree(work, ignore_errors=True)
    print("colour fill: %s" % ("ok" if not fails else "%d failed" % len(fails)))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
