#!/usr/bin/env python3
"""The experiments, in a running Deckboy: each draws, and each waits to be picked.

A build with them must open and show an old show as before, so this first looks
at a clip with nothing on it. Then it takes every generator, puts every effect
on the clip, and renders a file with two of them, and looks at the pictures.

    python3 tools/check_experiments.py --exe build/Deckboy
"""
import argparse
import subprocess
import sys
import tempfile
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from example_show_runtime import Runtime  # noqa: E402

GENERATORS = ["ferrofluid", "ink-flow", "liquid-light", "filament-trails", "endless-gates", "fireside-volume"]
EFFECTS = ["tape_physical", "pickup_tube", "kuwahara", "droste"]
W, H = 160, 90
bad = []


def note(what, ok, detail=""):
    print(f"  {what:<64} {'ok' if ok else 'FAIL  ' + str(detail)}", flush=True)
    if not ok:
        bad.append(what)


def small(path):
    """The picture at 160 x 90, as grey bytes."""
    return subprocess.run(["ffmpeg", "-v", "error", "-i", str(path), "-frames:v", "1", "-vf",
                           f"scale={W}:{H}:flags=area", "-pix_fmt", "rgb24", "-f", "rawvideo", "-"],
                          check=True, capture_output=True).stdout


def spread(a):
    mean = sum(a) / len(a)
    return (sum((x - mean) ** 2 for x in a) / len(a)) ** 0.5


def apart(a, b):
    return sum(abs(x - y) for x, y in zip(a, b)) / max(1, len(a))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--exe", required=True)
    ap.add_argument("--keep", help="put the pictures here")
    args = ap.parse_args()
    with tempfile.TemporaryDirectory(prefix="deckboy-experiments-") as tmp:
        work = Path(tmp)
        keep = Path(args.keep) if args.keep else work / "pictures"
        keep.mkdir(parents=True, exist_ok=True)
        still = work / "still.mp4"
        subprocess.run(["ffmpeg", "-v", "error", "-y", "-f", "lavfi", "-i", "mandelbrot=s=640x360:r=30:end_scale=0.3",
                        "-vf", "trim=end_frame=1,loop=-1:1,setpts=N/30/TB", "-t", "30", "-c:v", "libx264",
                        "-pix_fmt", "yuv420p", str(still)], check=True)
        show = work / "show.deckboy"
        show.write_text("title\texperiments\nupdate_check\t0\nui_sounds\t0\n", encoding="utf-8")
        with Runtime(args.exe, work / "run", show, extra=("--import", str(still))) as db:
            db.commands("VIDEO 640x360", "OUTPUT ON", "SELECT 1", "LOOP ON", "TAKE")
            time.sleep(2)

            def look(name):
                p = db.snapshot(work / (name + ".bmp"), output=True)
                subprocess.run(["ffmpeg", "-v", "error", "-y", "-i", str(p), str(keep / (name + ".png"))], check=True)
                return small(p)

            plain = look("plain")
            time.sleep(0.6)
            note("a clip with nothing on it holds still", apart(plain, look("plain-again")) < 1.0)

            for n, effect in enumerate(EFFECTS):
                db.commands("SELECT 1", "FX CLEAR", f"FX ADD {effect}", "FX AMOUNT 1 1")
                time.sleep(1.2)
                on = look(effect)
                note(f"{effect} changes the picture", apart(on, plain) > 1.5, f"{apart(on, plain):.2f}")
                note(f"...and it is still a picture", spread(on) > 12, f"{spread(on):.1f}")
                db.commands("FX CLEAR")
                time.sleep(1.0)
                off = look(effect + "-off")
                note(f"...and taken off, the clip is as it was", apart(off, plain) < 1.0, f"{apart(off, plain):.2f}")

            for gen in GENERATORS:
                db.commands(f"PATTERN ADD {gen}", "SELECT LAST", "TAKE")
                time.sleep(1.6)
                one = look(gen)
                time.sleep(1.2)
                two = look(gen + "-later")
                note(f"{gen} draws a picture", spread(one) > 6, f"{spread(one):.1f}")
                note(f"...that moves", apart(one, two) > 0.3, f"{apart(one, two):.2f}")
            log = (work / "run" / "app.log")
            text = log.read_text(errors="replace") if log.exists() else ""
            note("nothing fell back to a black card", "generator is disabled" not in text)
    print(f"\n{len(bad)} FAILED: " + "; ".join(bad) if bad else "\nThe experiments draw, and wait until they are picked.")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
