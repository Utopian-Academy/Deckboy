#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Deckboy Contributors
# This file is part of Deckboy, a cue deck for live events.
# See LICENSE for details.
"""Build "Deckboy Collage", a music tracker song made only of real footage and
its own recorded sound: data/demos/tracker-collage.poop.

WHY THIS EXISTS. James, 2026-12-21, on the first takes of a Books-style demo:
"I wish these were real clips with real sounds, not manufactured graphics";
then, on a black-and-white version: "I like neither the black and white
footage, nor the sounds you've chosen it sounds a right mess ... And I love
avant garde experimental music". So this is musique concrete in colour: one
idea at a time, with room around each sound.

THE PIECE, 145 BPM, A minor, about 40 seconds: the Deckboy theme, note for
note, as the site loop's lead plays it (James, 2026-12-22: "how is this the
deckboy theme?", then "Feels weird and sloppy, not clean ... No talking"). It
is played by the two steadiest pitches in the footage: a ship's horn (the
tune, and slowed down the bass: F, G, A minor, E) and a farm bell. The beat is
the cleanest hits: a smith's hammer, a bucket of water, a typewriter key and a
pool break. Every note is cut at its length, and every window is brought to
one level for its part, so nothing smears or jumps out. Rain opens it and an
RS-25 engine test is the top; no voices.

THE FOOTAGE (22 excerpts, cut by Windy from Wikimedia Commons, the Prelinger
Archives, NASA and DVIDS; public domain, CC0, CC BY 3.0 and CC BY 4.0) is
credited in data/demos/collage-colour/CREDITS.txt, which goes into the song
file too; cuts.txt says where each came from. The cut clips themselves are
on the branch claude/collage-footage (data/demos/collage-colour/media), kept
out of main for their size: pass that folder as --media. Each clip is
trimmed to the part the song plays, scaled to 432 lines and brought to one
loudness before it goes into the .poop.

    python tools/build_tracker_collage.py --media <folder of c01-...mp4 files>
"""
import argparse
import shutil
import subprocess
import tempfile
import zipfile
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parent.parent
SRC = ROOT / "data" / "demos" / "collage-colour"
OUT = ROOT / "data" / "demos" / "tracker-collage.poop"
NOTES = ["C-", "C#", "D-", "D#", "E-", "F-", "F#", "G-", "G#", "A-", "A#", "B-"]

# Where in each picture the tile looks (x, y, 0-1): the bell, the hands, the ship.
FOCUS = {
    "horn": (0.55, 0.40),
    "glass": (0.55, 0.62),
    "bell": (0.19, 0.14),
    "loco": (0.45, 0.55),
    "door": (0.72, 0.50),
    "furnace": (0.80, 0.45),
    "press": (0.40, 0.50),
    "traction": (0.35, 0.62),
    "hammer": (0.42, 0.45),
    "typewriter": (0.42, 0.45),
    "pool": (0.55, 0.62),
    "splash": (0.60, 0.60),
    "sauna": (0.42, 0.55),
    "rain": (0.55, 0.60),
    "falls": (0.40, 0.72),
    "fire": (0.50, 0.62),
    "market": (0.50, 0.55),
    "steam": (0.30, 0.60),
    "valve": (0.75, 0.45),
    "voice1": (0.55, 0.45),
    "voice2": (0.55, 0.50),
    "engine": (0.75, 0.50),
}

CLIPS = {
    "bell": "c01-farm-bell.mp4", "hammer": "c02-smithy-hammer.mp4", "pool": "c03-pool-break.mp4",
    "rain": "c04-rain-on-pond.mp4", "furnace": "c05-glass-furnace.mp4", "voice1": "c06-voice-discovery.mp4",
    "voice2": "c07-voice-relax.mp4", "glass": "c08-glass-harp.mp4", "engine": "c09-rs25-engine.mp4",
    "horn": "c10-ship-horn.mp4", "door": "c11-mine-door.mp4", "fire": "c12-fireplace.mp4",
    "falls": "c13-waterfall.mp4", "market": "c14-market-murmur.mp4", "sauna": "c15-sauna-splash.mp4",
    "typewriter": "c16-typewriter.mp4", "press": "c17-printing-press.mp4", "steam": "c18-steam-locomotives.mp4",
    "traction": "c19-traction-engine.mp4", "valve": "c20-air-valve.mp4", "splash": "c21-engine-room-splash.mp4",
    "loco": "c22-locomotive-horn.mp4",
}


def midi(name):
    return NOTES.index(name[:2]) + 12 * (int(name[2]) + 1)


def nn(m):
    return NOTES[m % 12] + str(m // 12 - 1)


def transpose(name, semis):
    return nn(midi(name) + semis)


class Song:
    def __init__(self, title, bpm, channels):
        self.title, self.bpm, self.channels = title, bpm, channels
        self.instruments = []
        self.order = []

    def inst(self, name, clip, start, end, hit=None, base="C-4", fine=0, vol=0x40, rev=0, a="0t", rel="3t"):
        """A window of a clip (seconds into the cut), played at `base` as recorded."""
        hit = start if hit is None else hit
        self.instruments.append(dict(name=name, clip=clip, start=start, end=end, hit=hit, base=base, fine=fine,
                                     vol=vol, rev=rev, a=a, rel=rel))
        return len(self.instruments)

    def text(self, offsets):
        lines = ["POOPTRACKER SONG 1", "title=" + self.title, "bpm=%d" % self.bpm, "speed=6", "rowsPerBeat=4",
                 "channels=%d" % len(self.channels), "order=" + " ".join("%02X" % o for o in self.order), "",
                 "=== CHANNELS ==="]
        for i, (name, pan) in enumerate(self.channels):
            lines.append("%d;name=%s;pan=%02X" % (i + 1, name, pan))
        for i, I in enumerate(self.instruments):
            o = offsets[I["clip"]]
            s, e, h = I["start"] - o, I["end"] - o, I["hit"] - o
            lines += ["", "=== INSTRUMENT %02X ===" % (i + 1),
                      "TURD1;name=%s;video=videos/%s;start=%.3f;end=%.3f;hit=%.3f;base=%s;%svol=%02X;rev=%02X;"
                      "a=%s;d=0t;s=40;r=%s;loop=none;ls=%.3f;le=%.3f;av=0;focus=%.3f:%.2f,%.2f;src=%s"
                      % (I["name"], CLIPS[I["clip"]], s, e, h, I["base"], ("fine=%d;" % I["fine"]) if I["fine"] else "",
                         I["vol"], I["rev"], I["a"], I["rel"], s, e, s, FOCUS[I["clip"]][0], FOCUS[I["clip"]][1],
                         "see CREDITS.txt")]
        return "\n".join(lines) + "\n"


def blank(n):
    return [["... .. .. ..."] * n for _ in range(64)]


def cell(note, inst, vol, fx="..."):
    return "%s %02X %02X %s" % (note, inst, vol, fx)


OFF = "=== .. .. ..."

# The Deckboy theme as the site loop's lead plays it (docs/video/deckboy-theme.mp3,
# 145 BPM): (sixteenth, note, length) over four bars, and the bass's roots,
# one a bar: F, G, A minor, E.
HOOK = [(0, "A-4", 3), (3, "E-5", 3), (6, "D-5", 3), (9, "C-5", 2), (11, "A-4", 4), (15, "B-4", 2),
        (17, "D-5", 2), (19, "F-5", 3), (22, "E-5", 3), (25, "D-5", 2), (27, "B-4", 5),
        (32, "D-5", 1), (33, "F-5", 2), (35, "A-5", 3), (38, "G-5", 3), (41, "F-5", 2), (43, "D-5", 6),
        (49, "G#5", 2), (51, "A-5", 8), (59, "B-5", 5)]
ROOTS = ["F-", "G-", "A-", "E-"]


# Each instrument's role sets how loud its window is made (dB, RMS), so the
# mix stays even whatever the films' own levels were.
LEVEL = {"lead": -17.0, "bass": -19.0, "bell": -20.0, "kick": -15.0, "snare": -19.0, "hat": -27.0,
         "air": -32.0, "engine": -24.0, "accent": -20.0}


def build():
    song = Song("Deckboy Collage (the Deckboy theme, in found sound)", 145,
                [("Bass", 0x78), ("Tune", 0x88), ("Bell", 0x68), ("Beat", 0x80), ("Hat", 0x98), ("Air", 0x70)])
    I = {}
    # THE TUNE AND THE BASS: the ship's horn, the steadiest pitch of all the
    # films (F4 and a quarter, never more than a tenth of a semitone off), and
    # the farm bell's hum (G5 and a quarter). The glass harp and the
    # locomotive's horn drift too far to play a tune in tune, so they are out.
    I["horn"] = song.inst("Ship horn", "horn", 0.20, 3.50, 0.20, base="F-4", fine=31, a="1t", rel="1t")
    I["hornbass"] = song.inst("Ship horn (bass)", "horn", 0.20, 3.50, 0.20, base="F-4", fine=31, a="1t", rel="2t")
    I["bell"] = song.inst("Farm bell", "bell", 0.33, 1.40, 0.34, base="G-5", fine=35, rev=0x10, rel="3t")
    # THE BEAT: the cleanest hits in the footage, each a few frames.
    I["kick"] = song.inst("Hammer (low)", "hammer", 2.21, 2.50, 2.22, rel="1t")
    I["snare"] = song.inst("Bucket splash", "sauna", 1.04, 1.30, 1.05, rel="1t")
    I["hat"] = song.inst("Typewriter", "typewriter", 1.27, 1.36, 1.28, rel="1t")
    I["break"] = song.inst("Pool break", "pool", 2.35, 2.90, 2.36, rev=0x10, rel="2t")
    # THE AIR: rain at the start, the engine test at the top.
    I["rain"] = song.inst("Rain", "rain", 0.00, 5.00, a="4t", rel="6t")
    I["engine"] = song.inst("RS-25", "engine", 0.00, 6.00, a="2t", rel="6t")
    ROLE = {"horn": "lead", "hornbass": "bass", "bell": "bell", "kick": "kick", "snare": "snare", "hat": "hat",
            "break": "accent", "rain": "air", "engine": "engine"}
    for key, n in I.items():
        song.instruments[n - 1]["role"] = ROLE[key]
    BASS, TUNE, BELL, BEAT, HAT, AIR = range(6)

    def hook(rows, ch, inst, octave=0, vol=0x40, first_half=False):
        """The theme, note for note, each note cut at its length."""
        for at, n, ln in HOOK:
            if first_half and at >= 32:
                break
            rows[at][ch] = cell(transpose(n, octave), inst, vol)
            end = at + ln
            if end < 64 and rows[end][ch].startswith("..."):
                rows[end][ch] = OFF

    def bass(rows, octave=2, eighths=False):
        for bar, root in enumerate(ROOTS):
            b = bar * 16
            if eighths:
                for e in range(0, 16, 2):
                    rows[b + e][BASS] = cell(root + str(octave + (1 if e % 4 == 2 else 0)), I["hornbass"], 0x40)
                    rows[b + e + 1][BASS] = OFF
            else:
                rows[b][BASS] = cell(root + str(octave), I["hornbass"], 0x40)
                rows[b + 8][BASS] = cell(root + str(octave), I["hornbass"], 0x38)
                rows[b + 15][BASS] = OFF

    def beat(rows, hats=True, bars=range(4)):
        for bar in bars:
            b = bar * 16
            for q in (0, 8):
                rows[b + q][BEAT] = cell("F-3", I["kick"], 0x40)
            for q in (4, 12):
                rows[b + q][BEAT] = cell("C-4", I["snare"], 0x40)
            rows[b + 10][BEAT] = cell("F-3", I["kick"], 0x30)
            if hats:
                for q in range(2, 16, 4):
                    rows[b + q][HAT] = cell("C-4", I["hat"], 0x40)

    pats = []
    # 00 THE TUNE ALONE: the bell plays the theme over a little rain.
    r = blank(6)
    r[0][AIR] = cell("C-4", I["rain"], 0x40)
    hook(r, BELL, I["bell"])
    pats.append(r)
    # 01 THE BAND: the ship's horn has the tune, its slowed twin the bass, the hits the beat.
    r = blank(6)
    hook(r, TUNE, I["horn"], -12)
    bass(r)
    beat(r, hats=False)
    r[0][AIR] = cell("C-4", I["break"], 0x40)
    pats.append(r)
    # 02 AGAIN, FULLER: the bell doubles the tune an octave up; the bass moves in eighths.
    r = blank(6)
    hook(r, TUNE, I["horn"], -12)
    hook(r, BELL, I["bell"], 0, 0x30)
    bass(r, eighths=True)
    beat(r)
    pats.append(r)
    # 03 THE BREAK: the bell and the bass alone, the kick on each bar.
    r = blank(6)
    hook(r, BELL, I["bell"])
    bass(r)
    for bar in range(4):
        r[bar * 16][BEAT] = cell("F-3", I["kick"], 0x40)
    pats.append(r)
    # 04 THE TOP: the engine test under the full band.
    r = blank(6)
    hook(r, TUNE, I["horn"], -12)
    hook(r, BELL, I["bell"], 0, 0x30)
    bass(r, eighths=True)
    beat(r, hats=False)
    for bar in range(4):
        for q in range(2, 16, 2):
            r[bar * 16 + q][HAT] = cell("C-4", I["hat"], 0x38 if q % 4 == 2 else 0x28)
    r[0][AIR] = cell("C-4", I["engine"], 0x40, "G40")
    pats.append(r)
    # 05 HOME: the tune once more, the beat drops away, and it ends on A.
    r = blank(6)
    hook(r, TUNE, I["horn"], -12)
    bass(r)
    beat(r, hats=False, bars=range(2))
    for row in range(56, 64):
        r[row][TUNE] = "... .. .. ..."
        r[row][BELL] = "... .. .. ..."
        r[row][BASS] = "... .. .. ..."
    r[56][TUNE] = cell("A-3", I["horn"], 0x40)
    r[56][BELL] = cell("A-4", I["bell"], 0x40)
    r[56][BASS] = cell("A-2", I["hornbass"], 0x40)
    r[56][BEAT] = cell("F-3", I["kick"], 0x40)
    r[56][AIR] = cell("C-4", I["break"], 0x40)
    pats.append(r)
    song.order = list(range(len(pats)))
    return song, pats


def pattern_text(rows):
    return "".join("%02X | %s\n" % (r, " | ".join(cells)) for r, cells in enumerate(rows))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--media", required=True, help="the folder of cut clips (c01-farm-bell.mp4 ...)")
    ap.add_argument("--out", default=str(OUT))
    ap.add_argument("--ffmpeg", default=shutil.which("ffmpeg") or "ffmpeg")
    args = ap.parse_args()
    song, pats = build()
    # Each clip is trimmed to the span its instruments use (a little either side).
    span = {}
    for I in song.instruments:
        lo, hi = span.get(I["clip"], (1e9, 0.0))
        span[I["clip"]] = (min(lo, I["start"]), max(hi, I["end"]))
    offsets = {k: max(0.0, lo - 0.05) for k, (lo, hi) in span.items()}
    entries = [("song.txt", song.text(offsets).encode())]
    for i, rows in enumerate(pats):
        entries.append(("patterns/%02X.txt" % i, pattern_text(rows).encode()))
    entries.append(("CREDITS.txt", (SRC / "CREDITS.txt").read_bytes()))
    levels = {}
    with tempfile.TemporaryDirectory(prefix="tracker-collage-") as tmp:
        for clip, (lo, hi) in sorted(span.items()):
            name = CLIPS[clip]
            cut = Path(tmp) / name
            start = offsets[clip]
            subprocess.run([args.ffmpeg, "-nostdin", "-loglevel", "error", "-y", "-ss", "%.3f" % start, "-t",
                            "%.3f" % (hi - start + 0.05), "-i", str(Path(args.media) / name),
                            "-map", "0:v:0", "-map", "0:a:0", "-vf", "scale=-2:432,fps=30",
                            "-c:v", "libx264", "-preset", "slow", "-crf", "29", "-pix_fmt", "yuv420p", "-g", "15",
                            "-af", "loudnorm=I=-14:TP=-1.5:LRA=11", "-ar", "48000", "-ac", "2", "-c:a", "aac",
                            "-b:a", "128k", "-movflags", "+faststart", str(cut)], check=True)
            entries.append(("videos/" + name, cut.read_bytes()))
            # The instrument's own level: its window's RMS, brought to its role's level.
            pcm = subprocess.run([args.ffmpeg, "-nostdin", "-loglevel", "error", "-i", str(cut), "-ac", "1",
                                  "-ar", "48000", "-f", "f32le", "-"], capture_output=True, check=True).stdout
            levels[clip] = (np.frombuffer(pcm, dtype=np.float32), start)
        for I in song.instruments:
            x, start = levels[I["clip"]]
            win = x[int((I["start"] - start) * 48000):int((I["end"] - start) * 48000)]
            rms = 20 * np.log10(np.sqrt(np.mean(win.astype(float) ** 2)) + 1e-9)
            I["vol"] = int(max(4, min(64, round(64 * 10 ** ((LEVEL[I["role"]] - rms) / 20)))))
        entries[0] = ("song.txt", song.text(offsets).encode())
        out = Path(args.out)
        out.parent.mkdir(parents=True, exist_ok=True)
        # STORED, not deflated: PoopTracker writes and reads .poop files so.
        with zipfile.ZipFile(out, "w", compression=zipfile.ZIP_STORED) as z:
            for name, data in entries:
                info = zipfile.ZipInfo(name, date_time=(2026, 12, 22, 0, 0, 0))
                info.compress_type = zipfile.ZIP_STORED
                z.writestr(info, data)
    print("wrote %s (%d KB, %d instruments, %d clips)" % (out, out.stat().st_size // 1024, len(song.instruments),
                                                          len(span)))


if __name__ == "__main__":
    main()
