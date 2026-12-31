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
        # A lit ball that crosses a dark picture, for the camera tube's trail.
        ball = work / "ball.mp4"
        subprocess.run(["ffmpeg", "-v", "error", "-y", "-f", "lavfi", "-i",
                        "color=c=black:s=640x360:r=30:d=6,geq=lum='16+219*lt(hypot(X-60-90*T,Y-180),30)':cb=128:cr=128",
                        "-c:v", "libx264", "-pix_fmt", "yuv420p", str(ball)], check=True)
        show = work / "show.deckboy"
        show.write_text("title\texperiments\nupdate_check\t0\nui_sounds\t0\n", encoding="utf-8")
        with Runtime(args.exe, work / "run", show, extra=("--import", str(still), "--import", str(ball))) as db:
            db.commands("VIDEO 640x360", "OUTPUT ON", "SELECT 1", "LOOP ON", "TAKE")
            time.sleep(2)

            def look(name):
                p = db.snapshot(work / (name + ".bmp"), output=True)
                subprocess.run(["ffmpeg", "-v", "error", "-y", "-i", str(p), str(keep / (name + ".png"))], check=True)
                return small(p)

            plain = look("plain")
            time.sleep(0.6)
            note("a clip with nothing on it holds still", apart(plain, look("plain-again")) < 1.0)

            # The card's programs are built by a worker the first time a show
            # needs them, and the output draws without them until then: the first
            # effect is looked at when they are there.
            db.commands("SELECT 1", "FX CLEAR", f"FX ADD {EFFECTS[0]}", "FX AMOUNT 1 1")
            app_log = work / "run" / "app.log"
            until = time.monotonic() + 90
            while "gpu-effects: " not in app_log.read_text(errors="replace") and time.monotonic() < until:
                time.sleep(0.2)
            note("the card's programs were built while the show went on",
                 "gpu-effects: on" in app_log.read_text(errors="replace"))

            for n, effect in enumerate(EFFECTS):
                db.commands("SELECT 1", "FX CLEAR", f"FX ADD {effect}", "FX AMOUNT 1 1")
                time.sleep(1.2)
                on = look(effect)
                # The tube shows little on a still: its trail is looked at below.
                if effect != "pickup_tube":
                    note(f"{effect} changes the picture", apart(on, plain) > 1.5, f"{apart(on, plain):.2f}")
                note(f"...and it is still a picture", spread(on) > 12, f"{spread(on):.1f}")
                db.commands("FX CLEAR")
                time.sleep(1.0)
                off = look(effect + "-off")
                note(f"...and taken off, the clip is as it was", apart(off, plain) < 1.0, f"{apart(off, plain):.2f}")

            def lit(picture):
                return sum(1 for x in picture[::3] if x > 24)

            db.commands("SELECT 2", "LOOP ON", "TAKE")
            time.sleep(2)
            bare = lit(look("ball"))
            db.commands("FX ADD pickup_tube", "FX AMOUNT 1 1")
            time.sleep(1.5)
            trail = lit(look("ball-tube"))
            note("pickup_tube leaves a trail behind a moving light", trail > bare * 1.5, f"{bare} then {trail} lit")

            # A rendered file is drawn on the processor, from the same effects.
            # The tube's trail builds up, so its file is judged by its last frame.
            def rendered(cue, effects):
                name = "render-%d%s" % (cue, "".join("-" + e for e in effects))
                db.commands(f"SELECT {cue}", "FX CLEAR", *(f"FX ADD {e}" for e in effects), "TRIMOUT 0.8")
                out = work / (name + ".mp4")
                db.send(f"RENDER START CUE 1080P 25 H264 {out}")
                until = time.monotonic() + 60
                while "running" in db.send("RENDER STATUS") and time.monotonic() < until:
                    time.sleep(0.2)
                png = keep / (name + ".png")
                subprocess.run(["ffmpeg", "-v", "error", "-y", "-sseof", "-0.05", "-i", str(out), "-update", "1", str(png)])
                return small(png) if png.exists() else b""

            bare_file = rendered(1, [])
            for e in EFFECTS:
                if e == "pickup_tube":
                    bare, trail = lit(rendered(2, [])), lit(rendered(2, [e]))
                    note(f"RENDER draws {e}, with its trail", trail > bare * 1.5 > 0, f"{bare} then {trail} lit")
                else:
                    got = rendered(1, [e])
                    note(f"RENDER draws {e}", len(got) == len(bare_file) > 0 and apart(got, bare_file) > 1.5,
                         f"{len(got)} bytes, {apart(got, bare_file) if got else 0:.2f} apart")
            db.commands("FX CLEAR")

            for gen in GENERATORS:
                db.commands(f"PATTERN ADD {gen}", "SELECT LAST", "TAKE")
                time.sleep(1.6)
                one = look(gen)
                time.sleep(1.2)
                two = look(gen + "-later")
                note(f"{gen} draws a picture", spread(one) > 6, f"{spread(one):.1f}")
                note(f"...that moves", apart(one, two) > 0.3, f"{apart(one, two):.2f}")
            # Picked, changed and taken off at full HD, over and over, on a
            # picture no screen shows: the GPU may be far slower than the
            # picture, and what it still owes must not pile up.
            db.commands("VIDEO 1920x1080", "SELECT 1", "TAKE")
            died = ""
            for turn in range(3):
                for effect in ("tape_physical", "pickup_tube", "vignette", "kuwahara", "droste"):
                    if died:
                        break
                    try:
                        db.commands("SELECT 1", "FX CLEAR", f"FX ADD {effect}", "FX AMOUNT 1 1")
                        time.sleep(1.0)
                    except Exception as error:   # the app went away
                        died = f"turn {turn + 1}, {effect}: {type(error).__name__}"
            note("fifteen changes of effect at full HD, and it is still running", not died, died)
            log = (work / "run" / "app.log")
            text = log.read_text(errors="replace") if log.exists() else ""
            note("nothing fell back to a black card", "generator is disabled" not in text)
    print(f"\n{len(bad)} FAILED: " + "; ".join(bad) if bad else "\nThe experiments draw, and wait until they are picked.")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
