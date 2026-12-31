#!/usr/bin/env python3
"""An output that opens, moves or closes must never stop a clip, nor the show.

Lil-King-II's first long runs (2026-12-30) stood still for five seconds as an
output opened over a 4K HDR10 clip: shaders of effects nobody used were built on
the main loop. The clip's decoder then looked dead, the clip was stopped, and
the playlist stayed stopped for the rest of the run. This plays a 4K 10-bit
clip and asks for all of it, on any machine:

  1. OUTPUT ON, DISPLAY and OUTPUT OFF during the clip: it plays on, nothing
     stalls, and no pass of the main loop takes long. The show also holds cues
     that need the graphics card's optional code, as the failing show did.
  2. The same with every decoder open slowed by five seconds, longer than the
     watchdog waits. The clip plays on through it with its old decoder, and the
     new one takes over.
  3. A main loop held up for five seconds is not a dead decoder.
  4. A decoder that does die: the clip starts again where it should be; one that
     keeps dying hands over to the next cue, and a loop is tried again.
  5. TAKE while the last clip's decoder is still being opened does not wait.
  6. A cue with the effects whose code is built for it: the build is never on
     the main loop, and the clip and the desk go on meanwhile.
  7. --soak says FAILED, and ends with 1, when the playlist stood still or a
     clip stalled, and COMPLETE with 0 when it did not.

  python tools/check_output_opens_mid_clip.py --exe build/Release/Deckboy.exe
"""
import argparse
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path

from example_show_runtime import Runtime

ap = argparse.ArgumentParser()
ap.add_argument("--exe", required=True)
ap.add_argument("--keep", help="a folder to work in and leave behind")
ap.add_argument("--clip", help="a 4K 10-bit clip of your own, 15 s or longer")
ap.add_argument("--only", default="", help="cases to run, e.g. 1,3")
args = ap.parse_args()
only = {c for c in args.only.split(",") if c}

work = Path(args.keep or tempfile.mkdtemp(prefix="deckboy-output-opens-"))
work.mkdir(parents=True, exist_ok=True)
failures = []


def report(name, ok, detail=""):
    print(f"  {name:<66} {'ok' if ok else 'FAIL  ' + str(detail)}", flush=True)
    if not ok:
        failures.append(name)


def make(path, size, seconds, rate, hdr):
    if path.exists():
        return path
    tags = ["-color_primaries", "bt2020", "-color_trc", "smpte2084", "-colorspace", "bt2020nc"] if hdr else []
    base = ["ffmpeg", "-v", "error", "-y", "-f", "lavfi", "-i", f"testsrc2=s={size}:r={rate}:d={seconds}",
            "-f", "lavfi", "-i", f"sine=440:r=48000:d={seconds}", "-pix_fmt", "yuv420p10le", *tags]
    for codec in (["-c:v", "libx265", "-preset", "ultrafast", "-x265-params", "log-level=error:keyint=48"],
                  ["-c:v", "libx264", "-preset", "ultrafast", "-g", "48"]):
        if subprocess.run([*base, *codec, "-c:a", "aac", "-shortest", str(path)]).returncode == 0:
            return path
    raise RuntimeError("ffmpeg could not make " + str(path))


def show(path, *lines):
    path.write_text("\n".join(["update_check\t0", "ui_sounds\t0", *lines]) + "\n", encoding="utf8")
    return path


def deck(db):
    line = next(l for l in db.send("STATUS").splitlines() if l.startswith("DECK 1"))

    def get(key):
        found = re.search(r"\s" + key + r'=("[^"]*"|\S*)', line)
        return found[1].strip('"') if found else ""
    minutes, seconds = get("pos").split(":")
    return get("status"), int(minutes) * 60 + float(seconds), get("cue")


def log(db):
    return (db.work / "app.log").read_text(encoding="utf8", errors="replace")


def show_log(db):
    file = db.work / "state" / "deckboy-show.log"
    return file.read_text(encoding="utf8", errors="replace") if file.exists() else ""


def longest(db):
    return max([int(m) for m in re.findall(r"stall: a frame took (\d+) ms", log(db))] or [0])


def on_main(db):
    """Direct3D 11's compiles in the wrong place; the app names each (CompileTimer)."""
    return [l for l in log(db).splitlines() if "compiled on the main loop" in l]


def wait_playing(db, past=0.3, seconds=30):
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        state, at, _ = deck(db)
        if state == "Playing" and at >= past:
            return at
        time.sleep(0.1)
    raise RuntimeError("the clip never played: " + db.send("STATUS")[:400] + "\n" + log(db)[-1500:])


def watch(db, seconds, answers=None):
    """How the clip moves over `seconds`: (always playing, seconds it moved, slowest answer)."""
    began = time.monotonic()
    _, first, _ = deck(db)
    playing, slowest, last = True, 0.0, first
    while time.monotonic() - began < seconds:
        asked = time.monotonic()
        state, last, _ = deck(db)
        slowest = max(slowest, time.monotonic() - asked)
        playing = playing and state == "Playing"
        time.sleep(0.15)
    return playing, last - first, slowest


uhd = Path(args.clip) if args.clip else make(work / "uhd-hdr10.mp4", "3840x2160", 16, 24, True)
small = make(work / "small-10bit.mp4", "960x540", 24, 25, False)
small2 = make(work / "next.mp4", "640x360", 8, 25, False)


def run(name, clips, *lines, env=None, extra=(), take=True):
    file = show(work / f"{name}.deckboy", *lines)
    root = work / name
    shutil.rmtree(root, ignore_errors=True)
    imports = []
    for clip in clips:
        imports += ["--import", str(clip)]
    env = dict(env or {})
    if os.name == "nt":
        # Direct3D 11 is where the show stood still. The CI step around this
        # leaves its outputs on the software renderer, which has no shaders.
        env.update(DECKBOY_OUTPUT_RENDERER=None, DECKBOY_EGRESS_READBACK=None)
    return Runtime(args.exe, root, file, env=env, extra=(*imports, *extra))


def clips_in(db, count):
    """Every clip in the list: the last one can be picked only then."""
    end = time.monotonic() + 60
    while True:
        try:
            return db.send(f"SELECT {count}")
        except RuntimeError:
            if time.monotonic() > end:
                raise
        time.sleep(0.2)


def begin(db, count):
    """Every clip read, then the first one on air."""
    clips_in(db, count)
    time.sleep(1.0)
    db.send("SELECT 1")
    db.send("TAKE")


# A machine with no graphics card draws and decodes 4K in software: a pass of
# half a second there is the picture's own cost. Nothing the outputs do may add
# seconds to it.
LIMIT_MS = 2500

if not only or "1" in only:
    print("check: an output opens, moves and closes over a 4K 10-bit clip")
    with run("one", [uhd, small2]) as db:
        clips_in(db, 2)   # or a pattern added first is cue 1
        for pattern in ("lumia", "neondrift", "optical-lab"):
            try:
                db.send("PATTERN " + pattern)
            except RuntimeError:
                pass
        begin(db, 2)
        db.send("ENDACTION LOOP")
        wait_playing(db, 1.0)
        for step in ("OUTPUT ON", "DISPLAY 1", "OUTPUT OFF", "OUTPUT ON"):
            asked = time.monotonic()
            db.send(step)
            took = time.monotonic() - asked
            playing, _, slowest = watch(db, 2.5)
            report(f"{step}: the clip plays on", playing, deck(db))
            report("...and the desk answers meanwhile", max(took, slowest) < LIMIT_MS / 1000 + 0.5,
                   f"{max(took, slowest):.1f} s")
        report("no decoder was taken for dead", "DECODE-STALL" not in show_log(db), show_log(db)[-400:])
        report("no pass of the main loop stood still", longest(db) < LIMIT_MS, f"{longest(db)} ms")
        report("no shader was compiled on the main loop", not on_main(db), on_main(db)[:3])
        print("\n".join("  " + l for l in log(db).splitlines() if l.startswith("gpu-effects: ") and " ms" in l))

if not only or "2" in only:
    print("check: the same with every decoder open five seconds slower")
    env = {"DECKBOY_TEST_INPROC_OPEN_DELAY_MS": "5000", "DECKBOY_TEST_DECODE_HANDOVER": "1"}
    with run("two", [small], env=env) as db:
        begin(db, 1)
        asked = time.monotonic()
        wait_playing(db, 0.5)
        report("a five second open is not a dead decoder", "DECODE-STALL" not in show_log(db), show_log(db)[-300:])
        db.send("OUTPUT ON")
        playing, moved, slowest = watch(db, 9.0)
        report("OUTPUT ON: the clip plays on with its old decoder", playing and 7.5 < moved < 10.5, (playing, moved))
        report("...and the new one took over", "decoder moved to the output's device" in log(db), log(db)[-600:])
        frames = re.findall(r"decoder moved to .* frame (\d+) after (\d+)", log(db))
        report("...at the very next frame", bool(frames) and all(int(a) == int(b) + 1 for a, b in frames), frames)
        report("...with no stall", "DECODE-STALL" not in show_log(db) and longest(db) < LIMIT_MS, longest(db))
        # Again while the next decoder is still being opened.
        db.send("OUTPUT OFF")
        db.send("OUTPUT ON")
        playing, moved, slowest = watch(db, 3.0)
        report("off and on again at once: it plays on", playing and moved > 2.0, (playing, moved))
        report("...and nothing waited for an open", slowest < 1.5, f"{slowest:.1f} s")

if not only or "3" in only:
    print("check: a main loop held up is not a dead decoder")
    with run("three", [small], env={"DECKBOY_TEST_LOOP_HOLD": "9:5500"}) as db:
        begin(db, 1)
        db.send("ENDACTION LOOP")
        end = time.monotonic() + 40
        while "stands still" not in log(db) and time.monotonic() < end:
            time.sleep(0.2)
        time.sleep(6.5)
        report("the loop was held up while the clip played", "stands still" in log(db))
        playing, moved, _ = watch(db, 3.0)
        report("the clip plays on afterwards", playing and moved != 0, (playing, moved))
        report("no decoder was taken for dead", "DECODE-STALL" not in show_log(db), show_log(db)[-400:])

if not only or "4" in only:
    print("check: a decoder that does die")
    with run("four", [small, small2], env={"DECKBOY_TEST_DECODE_WEDGE": "40:1"}) as db:
        begin(db, 2)
        wait_playing(db, 1.0)
        end = time.monotonic() + 15
        while "DECODE-STALL" not in show_log(db) and time.monotonic() < end:
            time.sleep(0.2)
        report("the watchdog says so", "DECODE-STALL" in show_log(db))
        time.sleep(1.5)
        playing, moved, _ = watch(db, 3.0)
        _, at, cue = deck(db)
        report("the clip starts again where it should be", playing and moved > 2.0 and at > 6.0 and "small" in cue,
               (playing, moved, at, cue))
    with run("four-next", [small, small2], env={"DECKBOY_TEST_DECODE_WEDGE": "40:3"}) as db:
        begin(db, 2)
        db.send("ENDACTION NEXT")
        wait_playing(db, 1.0)
        end = time.monotonic() + 35
        while "next" not in deck(db)[2] and time.monotonic() < end:
            time.sleep(0.3)
        state, _, cue = deck(db)
        report("one that keeps dying: on to the next cue", state == "Playing" and "next" in cue,
               (state, cue, show_log(db)[-600:]))
    with run("four-loop", [small], env={"DECKBOY_TEST_DECODE_WEDGE": "40:3"}) as db:
        begin(db, 1)
        db.send("ENDACTION LOOP")
        wait_playing(db, 1.0)
        end = time.monotonic() + 45
        while "taking the loop again" not in show_log(db) and time.monotonic() < end:
            time.sleep(0.3)
        time.sleep(3)
        playing, moved, _ = watch(db, 2.0)
        report("a loop is taken again, and plays", playing and moved > 1.0, (playing, moved, show_log(db)[-600:]))

if not only or "5" in only:
    print("check: a TAKE while the last clip is still being opened")
    with run("five", [small, small2], env={"DECKBOY_TEST_INPROC_OPEN_DELAY_MS": "4000"}) as db:
        begin(db, 2)
        time.sleep(0.5)
        slowest = 0.0
        for cue in ("2", "1", "2"):
            db.send("SELECT " + cue)
            asked = time.monotonic()
            db.send("TAKE")
            slowest = max(slowest, time.monotonic() - asked)
            time.sleep(0.4)
        report("three takes, none waited", slowest < 1.0 and longest(db) == 0, (f"{slowest:.1f} s", longest(db)))
        wait_playing(db, 0.3)
        report("...and the last one plays", "next" in deck(db)[2], deck(db))

if not only or "6" in only:
    print("check: effects whose code is built when a show needs it")
    with run("six", [small]) as db:
        begin(db, 1)
        db.send("ENDACTION LOOP")
        wait_playing(db, 0.5)
        for effect in ("flow_mosh", "kuwahara", "droste", "tape_physical", "pickup_tube"):
            try:
                db.commands("FX ADD " + effect, "FX AMOUNT 1 1")
            except RuntimeError as error:   # built without this experiment
                print("  (" + effect + ": " + str(error)[:60] + ")")
                continue
            db.send("OUTPUT ON")
            playing, _, slowest = watch(db, 2.5)
            report(f"{effect}: the clip plays on, the desk answers", playing and slowest < 1.5, (playing, f"{slowest:.1f} s"))
            db.commands("OUTPUT OFF", "FX CLEAR")
        if os.name == "nt":
            report("the output's effects run on Direct3D 11", "gpu-effects: on direct3d11" in log(db), log(db)[:900])
            # Compiled by a worker, then given to the card: they do arrive.
            db.commands("FX ADD kuwahara", "FX AMOUNT 1 1", "OUTPUT ON")
            end = time.monotonic() + 120
            while "gpu-rsmps: D3D11 ready" not in log(db) and time.monotonic() < end:
                time.sleep(0.5)
            report("the effect's code reached the card", "gpu-rsmps: D3D11 ready" in log(db),
                   [l for l in log(db).splitlines() if "gpu-" in l][:12])
        report("no pass of the main loop stood still", longest(db) < 1500, f"{longest(db)} ms")
        report("no shader was compiled on the main loop", not on_main(db), on_main(db)[:3])
        print("\n".join("  " + l for l in log(db).splitlines() if l.startswith("gpu-effects: ") and " ms" in l))

if not only or "7" in only:
    print("check: what --soak says of it")
    for name, env, word, code in (("seven-good", {}, "SOAK COMPLETE", 0),
                                  ("seven-stall", {"DECKBOY_TEST_DECODE_WEDGE": "20:1"}, "SOAK FAILED", 1)):
        with run(name, [small2], env=env, extra=("--soak", "0.4")) as db:
            try:
                db.proc.wait(75)
            except subprocess.TimeoutExpired:
                pass
            ended = db.proc.poll()
            report(f"{name}: {word}, exit {code}", word in log(db) and ended == code, (ended, log(db)[-500:]))

print()
print(f"{len(failures)} FAILED" if failures else "all ok")
if not args.keep and not failures:
    shutil.rmtree(work, ignore_errors=True)
sys.exit(1 if failures else 0)
