#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Deckboy Contributors
# This file is part of Deckboy, a cue deck for live events.
# See LICENSE for details.
"""Build the music tracker's demo song: data/demos/tracker-demo.poop.

WHY THIS EXISTS. James, 2026-12-21, on the tracker's music mode: "Please do a
demo song as well." The song ships with Deckboy and opens from DEMO in the
music tracker (or `MUSIC DEMO`), so a first look at the mode is a song that
plays, not an empty grid.

WHAT IS IN IT, all of it free to ship: a kick, a bass and a lead made here,
each a short clip whose picture is drawn by ffmpeg and whose sound is
synthesised; a snare and hats that are sound alone (the mode is a normal
tracker for sound too); and two moments of Tears of Steel (CC BY 3.0, Blender
Foundation), cut from the clips the example shows already carry. The song is
original: A minor, Am F C G, 125 BPM, four patterns in the order 00 01 01 02.

The .poop is PoopTracker's own format (a stored zip of song.txt, patterns/
and the clips), read by native/core/poop_import.hpp; the CTest
music-tracker checks that this file opens and is a sound song.

    python tools/build_tracker_demo.py [--ffmpeg ffmpeg]
"""
import argparse
import os
import shutil
import subprocess
import tempfile
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "data" / "demos" / "tracker-demo.poop"
FILM = ROOT / "data" / "demos" / "starter-pack" / "media"

W, H = 360, 640          # 9:16, as PoopTracker's tiles
FPS = 30
NOTES = ["C-", "C#", "D-", "D#", "E-", "F-", "F#", "G-", "G#", "A-", "A#", "B-"]


def note(name):
    """'A-2' -> 33 (C-0 is 0), as native/core/music_tracker.hpp counts."""
    return NOTES.index(name[:2]) + 12 * int(name[2])


def run(ffmpeg, *args):
    subprocess.run([ffmpeg, "-nostdin", "-loglevel", "error", "-y", *args], check=True)


def video_args(out):
    return ["-c:v", "libx264", "-preset", "slow", "-crf", "30", "-pix_fmt", "yuv420p", "-g", "15",
            "-c:a", "aac", "-b:a", "96k", "-ar", "48000", "-ac", "2", "-movflags", "+faststart",
            "-shortest", str(out)]


def make_media(ffmpeg, work):
    m = {}
    # KICK: a ring of light that opens as the drum falls in pitch.
    m["kick"] = work / "kick.mp4"
    run(ffmpeg, "-f", "lavfi", "-i",
        f"color=black:s={W}x{H}:r={FPS}:d=0.6,format=rgb24,"
        "geq=r='255*exp(-2.5*T)*lt(abs(hypot(X-W/2,Y-H/2)-(30+420*T)),26)':"
        "g='70*exp(-2.5*T)*lt(abs(hypot(X-W/2,Y-H/2)-(30+420*T)),26)':"
        "b='170*exp(-2.5*T)*lt(abs(hypot(X-W/2,Y-H/2)-(30+420*T)),26)'",
        "-f", "lavfi", "-i",
        "aevalsrc='0.9*sin(2*PI*(48*t+(110/22)*(1-exp(-22*t))))*exp(-6*t)':s=48000:d=0.6",
        *video_args(m["kick"]))
    # BASS: slow colour bands, and a soft saw at C-2.
    m["bass"] = work / "bass.mp4"
    f = 65.406
    saw = "+".join(f"sin(2*PI*{f * k:.3f}*t)/{k}" for k in range(1, 9))
    run(ffmpeg, "-f", "lavfi", "-i",
        f"gradients=s={W}x{H}:r={FPS}:d=1.2:c0=0x0b1a40:c1=0x2f7fff:c2=0x101030:speed=0.05:type=linear",
        "-f", "lavfi", "-i", f"aevalsrc='0.45*({saw})*min(1,t*80)*exp(-1.2*t)':s=48000:d=1.2",
        *video_args(m["bass"]))
    # LEAD: a dive into the Mandelbrot set, and a square-ish C-5 with a shimmer.
    m["lead"] = work / "lead.mp4"
    f = 523.25
    sq = "+".join(f"sin(2*PI*{f * k:.2f}*t*(1+0.004*sin(2*PI*5.5*t)))/{k}" for k in (1, 3, 5, 7))
    run(ffmpeg, "-f", "lavfi", "-i", f"mandelbrot=s={W}x{H}:rate={FPS}:start_scale=1.2:end_scale=0.4:end_pts=60,trim=duration=1.2",
        "-f", "lavfi", "-i", f"aevalsrc='0.35*({sq})*min(1,t*120)*exp(-1.6*t)':s=48000:d=1.2",
        *video_args(m["lead"]))
    # SNARE and HATS: sound alone.
    m["snare"] = work / "snare.wav"
    run(ffmpeg, "-f", "lavfi", "-i",
        "aevalsrc='(0.55*(random(0)*2-1)*exp(-16*t)+0.5*sin(2*PI*190*t)*exp(-24*t))':s=48000:d=0.35",
        "-af", "highpass=f=140", "-ac", "2", str(m["snare"]))
    m["hats"] = work / "hats.wav"
    run(ffmpeg, "-f", "lavfi", "-i", "aevalsrc='0.6*(random(0)*2-1)*exp(-45*t)':s=48000:d=0.15",
        "-af", "highpass=f=7000", "-ac", "2", str(m["hats"]))
    # THE FILM: a walk down the street and the workshop, each cut to 9:16.
    m["street"] = work / "street.mp4"
    run(ffmpeg, "-ss", "3.0", "-t", "1.5", "-i", str(FILM / "tears-of-steel-street.mp4"),
        "-vf", f"crop=300:534:390:0,scale={W}:{H},fps={FPS}", "-af", "afade=t=out:st=1.2:d=0.3",
        *video_args(m["street"]))
    m["workshop"] = work / "workshop.mp4"
    run(ffmpeg, "-ss", "1.0", "-t", "1.5", "-i", str(FILM / "tears-of-steel-workshop.mp4"),
        "-vf", f"crop=300:534:110:0,scale={W}:{H},fps={FPS}", "-af", "afade=t=out:st=1.2:d=0.3",
        *video_args(m["workshop"]))
    return m


# name, file, end, base note, vol (hex), rev (hex), release
INSTRUMENTS = [
    ("Kick", "kick", 0.6, "C-4", 0x40, 0x00, "4t"),
    ("Snare", "snare", 0.35, "C-4", 0x34, 0x08, "4t"),
    ("Hats", "hats", 0.15, "C-4", 0x22, 0x00, "2t"),
    ("Bass", "bass", 1.2, "C-2", 0x30, 0x00, "3t"),
    ("Lead", "lead", 1.2, "C-5", 0x2a, 0x18, "6t"),
    ("Street", "street", 1.5, "C-4", 0x2c, 0x10, "6t"),
    ("Workshop", "workshop", 1.5, "C-4", 0x2c, 0x10, "6t"),
]
CHANNELS = [("Kick", 0x80), ("Snare", 0x70), ("Hats", 0xa8), ("Bass", 0x80), ("Lead", 0x60), ("Film", 0x90)]
INST = {name: i + 1 for i, (name, *_rest) in enumerate(INSTRUMENTS)}

ROOTS = ["A-2", "F-2", "C-3", "G-2"]                       # Am F C G, one bar each
HOOK = [                                                  # (row in the bar, note)
    [(0, "E-5"), (4, "D-5"), (6, "C-5"), (8, "A-4"), (12, "C-5")],
    [(0, "F-5"), (4, "E-5"), (6, "C-5"), (8, "A-4"), (12, "F-4")],
    [(0, "G-5"), (4, "E-5"), (6, "C-5"), (8, "G-4"), (12, "C-5")],
    [(0, "D-5"), (4, "B-4"), (6, "G-4"), (8, "B-4"), (12, "D-5")],
]


def transpose(name, semis):
    n = note(name) + semis
    return NOTES[n % 12] + str(n // 12)


def pattern(kind):
    """64 rows x 6 channels of cell text."""
    rows = [["... .. .. ..."] * len(CHANNELS) for _ in range(64)]

    def put(r, ch, text):
        rows[r][ch] = text

    for bar in range(4):
        b = bar * 16
        root = ROOTS[bar]
        # drums
        if kind in ("main", "intro"):
            for beat in range(4):
                put(b + beat * 4, 0, "C-4 %02X 40 ..." % INST["Kick"])
            for off in range(4):
                put(b + off * 4 + 2, 2, "C-4 %02X %s ..." % (INST["Hats"], "20" if off % 2 else "28"))
        if kind == "main":
            put(b + 4, 1, "C-4 %02X 38 ..." % INST["Snare"])
            put(b + 12, 1, "C-4 %02X 38 ..." % INST["Snare"])
            put(b + 15, 2, "C-4 %02X 18 ..." % INST["Hats"])
        if kind == "outro":
            put(b, 0, "C-4 %02X 40 ..." % INST["Kick"])
            for r in (4, 8, 12, 14):
                put(b + r, 2, "C-4 %02X 18 ..." % INST["Hats"])
        # bass: root, root, the octave, the fifth
        if kind == "outro":
            put(b, 3, "%s %02X 30 ..." % (root, INST["Bass"]))
            put(b + 12, 3, "=== .. .. ...")
        else:
            put(b, 3, "%s %02X 30 ..." % (root, INST["Bass"]))
            put(b + 6, 3, "%s %02X 24 ..." % (root, INST["Bass"]))
            put(b + 8, 3, "%s %02X 30 ..." % (transpose(root, 12), INST["Bass"]))
            put(b + 12, 3, "%s %02X 2C ..." % (transpose(root, 7), INST["Bass"]))
            put(b + 15, 3, "=== .. .. ...")
        # the lead: the hook in the main pattern, long notes with vibrato at the end
        if kind == "main":
            for r, n in HOOK[bar]:
                put(b + r, 4, "%s %02X 2A ..." % (n, INST["Lead"]))
            put(b + 14, 4, "=== .. .. ...")
        elif kind == "outro":
            put(b, 4, "%s %02X 2A 446" % (HOOK[bar][0][1], INST["Lead"]))
            put(b + 8, 4, "%s %02X 22 446" % (HOOK[bar][3][1], INST["Lead"]))
        # the film: a punch on each bar, the workshop inverted on the off-bars
        film = INST["Street"] if bar % 2 == 0 else INST["Workshop"]
        if kind == "intro":
            put(b, 5, "C-4 %02X 30 S30" % film)
        elif kind == "main":
            put(b, 5, "C-4 %02X 30 S40" % film)
            put(b + 10, 5, "G-4 %02X 24 %s" % (film, "I01" if bar % 2 else "S20"))
        else:
            put(b, 5, "C-4 %02X 28 ..." % film)
    if kind == "outro":
        put(56, 4, "=== .. .. ...")
        put(60, 5, "=== .. .. ...")
    return rows


def song_text():
    lines = ["POOPTRACKER SONG 1", "title=Deckboy demo: Steel Circuit", "bpm=125", "speed=6", "rowsPerBeat=4",
             "channels=%d" % len(CHANNELS), "order=00 01 01 02", "", "=== CHANNELS ==="]
    for i, (name, pan) in enumerate(CHANNELS):
        lines.append("%d;name=%s;pan=%02X" % (i + 1, name, pan))
    for i, (name, key, end, base, vol, rev, rel) in enumerate(INSTRUMENTS):
        ext = ".wav" if key in ("snare", "hats") else ".mp4"
        lines += ["", "=== INSTRUMENT %02X ===" % (i + 1),
                  "TURD1;name=%s;video=videos/%s%s;start=0.000;end=%.3f;hit=0.000;base=%s;vol=%02X;rev=%02X;"
                  "a=0t;d=0t;s=40;r=%s;loop=none;ls=0.000;le=%.3f;av=0;src=Deckboy demo"
                  % (name, key, ext, end, base, vol, rev, rel, end)]
    return "\n".join(lines) + "\n"


def pattern_text(rows):
    return "".join("%02X | %s\n" % (r, " | ".join(cells)) for r, cells in enumerate(rows))


CREDITS = """Deckboy demo song: Steel Circuit

The song, the kick, snare, hats, bass and lead: made for Deckboy (GPL-3.0,
like Deckboy), by tools/build_tracker_demo.py.

street.mp4 and workshop.mp4 are moments of Tears of Steel:
  (CC) Blender Foundation | mango.blender.org
  Licensed under Creative Commons Attribution 3.0
  https://creativecommons.org/licenses/by/3.0/
  Cut and re-encoded (9:16) for the Deckboy demo song.
"""


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--ffmpeg", default=shutil.which("ffmpeg") or "ffmpeg")
    args = ap.parse_args()
    with tempfile.TemporaryDirectory(prefix="tracker-demo-") as tmp:
        media = make_media(args.ffmpeg, Path(tmp))
        entries = [("song.txt", song_text().encode()),
                   ("patterns/00.txt", pattern_text(pattern("intro")).encode()),
                   ("patterns/01.txt", pattern_text(pattern("main")).encode()),
                   ("patterns/02.txt", pattern_text(pattern("outro")).encode()),
                   ("CREDITS.txt", CREDITS.encode())]
        for key, path in media.items():
            entries.append(("videos/" + path.name, path.read_bytes()))
        OUT.parent.mkdir(parents=True, exist_ok=True)
        # STORED, not deflated: PoopTracker writes and reads .poop files so.
        with zipfile.ZipFile(OUT, "w", compression=zipfile.ZIP_STORED) as z:
            for name, data in entries:
                info = zipfile.ZipInfo(name, date_time=(2026, 12, 21, 0, 0, 0))
                info.compress_type = zipfile.ZIP_STORED
                z.writestr(info, data)
    print("wrote %s (%d KB)" % (OUT.relative_to(ROOT), OUT.stat().st_size // 1024))


if __name__ == "__main__":
    main()
