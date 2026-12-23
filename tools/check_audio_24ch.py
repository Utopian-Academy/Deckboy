#!/usr/bin/env python3
"""A file of 24 mono tracks plays as 24 sources, and the matrix reaches each.

A clip with 24 mono tracks, each a tone of its own (source n at 200 + 200n Hz,
-20 dBFS), is imported and set to play its tracks as one source (AUDIOTRACK
ALL). Its playlist sends to one named pair, and the cue's matrix puts source
24 on the pair's left and source 13 on its right, nothing else. What the
playlist hands the interface is recorded by the engine (DECKBOY_PATCH_CAPTURE,
as in check_audio_patch.py), and taken apart by tone:

  - the cue says it brings in 24 channels;
  - source 24 is on the left and source 13 on the right, at their level;
  - no other source reaches either side (sources 1, 8, 9, 12, 14 and 23 looked
    for: the ends of the old limit of eight, and the neighbours);
  - MATRIX SET refuses a 25th source.

    python3 tools/check_audio_24ch.py --exe build/linux/Deckboy
"""
import argparse
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
from example_show_runtime import Runtime  # noqa: E402
from check_audio_patch import read_capture, channel_samples, tone_db, patch_file  # noqa: E402

fails = []
SOURCES = 24
ABSENT = -50.0


def note(name, ok, info=""):
    print("  %-66s %s" % (name, "ok" if ok else "FAIL  " + str(info)), flush=True)
    if not ok:
        fails.append(name)


def tone(source):
    return 200.0 + 200.0 * source      # source counted from 1


def make_clip(path):
    cmd = ["ffmpeg", "-v", "error", "-y", "-f", "lavfi", "-i", "color=size=32x32:rate=25:duration=8"]
    for s in range(1, SOURCES + 1):
        cmd += ["-f", "lavfi", "-i", "aevalsrc=0.1*sin(2*PI*%g*t):s=48000:d=8:c=mono" % tone(s)]
    cmd += ["-map", "0:v"]
    for s in range(1, SOURCES + 1):
        cmd += ["-map", "%d:a" % s]
    cmd += ["-c:v", "mpeg4", "-c:a", "pcm_s16le", str(path)]
    subprocess.check_call(cmd)


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--exe", default=str(ROOT / "build/linux/Deckboy"))
    args = ap.parse_args()
    exe = Path(args.exe).resolve()
    print("check: 24 mono tracks as 24 sources\n")

    work = Path(tempfile.mkdtemp(prefix="deckboy-24ch-"))
    shutil.copytree(ROOT / "data/demos/starter-pack", work / "show")
    show = work / "show" / "01-picture-on-screen.deckboy"
    clip = work / "tracks24.mov"
    make_clip(clip)
    listing = work / "drop.txt"
    listing.write_text(str(clip) + "\n", encoding="utf-8")
    folder = work / "patch"
    folder.mkdir()
    env = {"DECKBOY_TEST_DEVICE_CHANNELS": "8", "SDL_AUDIO_CHANNELS": "8", "DECKBOY_PATCH_CAPTURE": str(folder)}

    with Runtime(exe, work / "run", show, env=env) as db:
        db.send("MASTERVOL 100%")          # the starter show sits at half
        db.send("DECKADD")
        db.send("DECK 2")
        db.send("DROPTEST " + str(listing))
        end = time.time() + 30
        while time.time() < end and "cues=1" not in db.send("DROPTEST"):
            time.sleep(0.3)
        db.send("SELECT 1")
        reply = db.send("AUDIOTRACK ALL")
        note("the clip plays its 24 tracks as one source", "24 channels" in reply, reply)
        for line in ("OUTPUTS ADD FOH CH 1-2", "PATCH 2 FOH 0"):
            db.send(line)
        db.send("MATRIX SET 24 FOH L 100")
        reply = db.send("MATRIX SET 13 FOH R 100")
        note("the matrix takes source 24 and source 13", reply.startswith("OK"), reply)
        try:
            refused = db.send("MATRIX SET 25 FOH L 100")
        except RuntimeError as error:
            refused = "ERR " + str(error)
        note("and refuses a 25th", not refused.startswith("OK"), refused)
        db.send("TAKE")
        time.sleep(3.0)
        path = patch_file(folder, 2)
        channels, rate, _ = read_capture(path, b"DBPC", 2)
        note("the playlist hands the interface its channels", channels >= 2, channels)
        if channels >= 2:
            _, _, per = channel_samples(path, b"DBPC", 2, 12 + int(1.0 * rate) * 2 * channels, 1.0)
            left, right = per[0], per[1]
            l24, r13 = tone_db(left, rate, tone(24)), tone_db(right, rate, tone(13))
            note("source 24 on the left at -20 dBFS", abs(l24 + 20.0) < 1.0, "%.1f" % l24)
            note("source 13 on the right at -20 dBFS", abs(r13 + 20.0) < 1.0, "%.1f" % r13)
            others = [1, 8, 9, 12, 13, 14, 23]
            stray = [(s, tone_db(left, rate, tone(s))) for s in others if tone_db(left, rate, tone(s)) > ABSENT]
            stray += [(s, tone_db(right, rate, tone(s))) for s in others + [24] if s != 13 and
                      tone_db(right, rate, tone(s)) > ABSENT]
            note("no other source on either side", not stray, stray)
    print()
    print("all 24-channel checks pass" if not fails else "%d FAILED: %s" % (len(fails), ", ".join(fails)))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
