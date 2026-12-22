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

THE PIECE, 145 BPM, A minor, about 45 seconds: the Deckboy theme, note for
note, as the site loop's lead plays it (James, 2026-12-22: "how is this the
deckboy theme?"). A farm bell plays it first, alone, over rain; then a glass
harp plays it with a ship's horn as the bass (F, G, A minor, E) and a
printing press and a smith's hammer as the beat; two voices from 1950s films
answer its first half; the ship's horn sings it; and at an RS-25 engine test
a locomotive's horn and the bell play it together, before the glass harp and
the bell bring it home over a waterfall and a fire.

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


def build():
    song = Song("Deckboy Collage (the Deckboy theme, in found sound)", 145,
                [("Bass", 0x78), ("Tune", 0x88), ("Bell", 0x68), ("Pulse", 0x90), ("Hits", 0x70), ("World", 0x80)])
    I = {}
    # TONES, each measured and played at its own pitch (fine is 1/128 semitone).
    I["horn"] = song.inst("Ship horn", "horn", 0.20, 3.50, 0.20, base="F-4", fine=31, vol=0x34, rel="3t")
    I["glass"] = song.inst("Glass harp", "glass", 0.38, 1.50, 0.40, base="A-3", fine=20, vol=0x40, rev=0x10, rel="3t")
    I["bell"] = song.inst("Farm bell", "bell", 0.30, 1.40, 0.34, base="G-5", fine=35, vol=0x3c, rev=0x14, rel="4t")
    I["loco"] = song.inst("Locomotive horn", "loco", 0.40, 3.00, 0.45, base="D#4", vol=0x34, rev=0x10, rel="3t")
    I["furnace"] = song.inst("Glass furnace", "furnace", 0.50, 5.50, 0.50, base="E-2", vol=0x28, a="3t", rel="8t")
    # THE BEAT.
    I["press"] = song.inst("Printing press", "press", 1.97, 2.30, 2.01, vol=0x3c, rel="1t")
    I["hammer"] = song.inst("Hammer", "hammer", 0.88, 1.30, 0.92, vol=0x3c, rel="2t")
    I["slam"] = song.inst("Mine door", "door", 3.40, 4.00, 3.47, vol=0x40, rev=0x10, rel="3t")
    I["tw1"] = song.inst("Typewriter", "typewriter", 1.28, 1.55, 1.31, vol=0x2c, rel="1t")
    I["tw2"] = song.inst("Typewriter 2", "typewriter", 1.57, 1.90, 1.60, vol=0x2c, rel="1t")
    I["pool"] = song.inst("Pool break", "pool", 2.28, 3.40, 2.33, vol=0x3c, rev=0x10, rel="3t")
    I["splash"] = song.inst("Splash", "splash", 1.90, 2.70, 1.96, vol=0x38, rev=0x10, rel="3t")
    I["sauna"] = song.inst("Bucket", "sauna", 0.98, 2.00, 1.03, vol=0x34, rel="3t")
    # THE WORLD.
    I["rain"] = song.inst("Rain", "rain", 0.00, 5.00, vol=0x24, a="4t", rel="8t")
    I["falls"] = song.inst("Waterfall", "falls", 0.00, 6.00, vol=0x22, a="4t", rel="8t")
    I["fire"] = song.inst("Fire", "fire", 0.00, 6.00, vol=0x24, a="4t", rel="8t")
    I["valve"] = song.inst("Air valve", "valve", 3.80, 5.00, 4.17, vol=0x2c, rel="4t")
    I["voice1"] = song.inst("Discovery", "voice1", 0.00, 4.40, vol=0x3c, rev=0x10, rel="4t")
    I["voice2"] = song.inst("Relax", "voice2", 1.10, 2.37, 1.20, vol=0x3c, rev=0x18, rel="4t")
    I["engine"] = song.inst("RS-25", "engine", 0.00, 6.00, vol=0x40, rel="8t")
    BASS, TUNE, BELL, PULSE, HITS, WORLD = range(6)

    def hook(rows, ch, inst, octave=0, vol=0x3c, first_half=False):
        """The theme, note for note, each note cut at its length."""
        for at, n, ln in HOOK:
            if first_half and at >= 32:
                break
            rows[at][ch] = cell(transpose(n, octave), inst, vol)
            if at + ln < 64 and rows[at + ln][ch].startswith("..."):
                rows[at + ln][ch] = OFF

    def bass(rows, octave=3, pumping=False, vol=0x34):
        for bar, root in enumerate(ROOTS):
            b = bar * 16
            rows[b][BASS] = cell(root + str(octave), I["horn"], vol)
            if pumping:
                rows[b + 6][BASS] = cell(root + str(octave), I["horn"], vol - 8)
                rows[b + 10][BASS] = cell(root + str(octave + 1), I["horn"], vol - 8)
                rows[b + 14][BASS] = OFF

    def beat(rows, busy=False):
        for bar in range(4):
            b = bar * 16
            for q in (0, 8):
                rows[b + q][PULSE] = cell("C-4", I["press"], 0x3c)
            if busy:
                for q in (4, 12):
                    rows[b + q][PULSE] = cell("G-3", I["press"], 0x2c)
            rows[b + 4][HITS] = cell("C-4", I["hammer"], 0x3c)
            rows[b + 12][HITS] = cell("C-4", I["hammer"], 0x3c)
            if busy:
                rows[b + 14][HITS] = cell("C-4", I["tw1"], 0x28)
                rows[b + 15][HITS] = cell("C-4", I["tw2"], 0x24)

    pats = []
    # 00 THE TUNE ALONE: the bell plays the theme over rain.
    r = blank(6)
    r[0][WORLD] = cell("C-4", I["rain"], 0x24)
    hook(r, BELL, I["bell"], 0, 0x3c)
    pats.append(r)
    # 01 THE BAND COMES IN: the glass harp has the tune, the horn the bass, the press the beat.
    r = blank(6)
    hook(r, TUNE, I["glass"], -12)
    bass(r)
    beat(r)
    r[0][WORLD] = cell("C-4", I["slam"], 0x3c, "S30")
    pats.append(r)
    # 02 AGAIN, WITH THE BELL ON TOP.
    r = blank(6)
    hook(r, TUNE, I["glass"], -12)
    hook(r, BELL, I["bell"], 0, 0x30)
    bass(r, pumping=True)
    beat(r, busy=True)
    r[0][WORLD] = cell("C-4", I["pool"], 0x3c, "G40")
    pats.append(r)
    # 03 VOICES: the first half of the tune answered by two voices from 1950s films.
    r = blank(6)
    hook(r, BELL, I["bell"], 0, 0x34, first_half=True)
    r[32][WORLD] = cell("C-4", I["voice1"], 0x3c)
    r[48][TUNE] = cell("C-4", I["voice2"], 0x3c, "S30")
    bass(r)
    for bar in range(4):
        r[bar * 16][PULSE] = cell("C-4", I["press"], 0x34)
    pats.append(r)
    # 04 THE SHIP SINGS IT: the ship's horn plays the tune; splashes on the beat.
    r = blank(6)
    hook(r, TUNE, I["horn"], -12, 0x3c)
    r[0][BASS] = cell("F-2", I["furnace"], 0x2c)
    beat(r)
    for row in (16, 48):
        r[row][WORLD] = cell("C-4", I["splash" if row == 16 else "sauna"], 0x34)
    r[32][BELL] = cell("A-4", I["bell"], 0x30)
    pats.append(r)
    # 05 IGNITION: the engine test, the tune on the locomotive's horn and the bell together.
    r = blank(6)
    r[0][WORLD] = cell("C-4", I["engine"], 0x40, "G40")
    hook(r, TUNE, I["loco"], -12, 0x38)
    hook(r, BELL, I["bell"], 0, 0x34)
    bass(r, pumping=True)
    beat(r, busy=True)
    r[56][WORLD] = cell("C-4", I["valve"], 0x30, "S30")
    pats.append(r)
    # 06 HOME: the glass harp and the bell once more, the beat thins, the waterfall and the fire.
    r = blank(6)
    hook(r, TUNE, I["glass"], -12, 0x38)
    hook(r, BELL, I["bell"], 0, 0x2c)
    r[0][WORLD] = cell("C-4", I["falls"], 0x24)
    r[32][WORLD] = cell("C-4", I["fire"], 0x24)
    bass(r)
    for bar in range(2):
        for q in (0, 8):
            r[bar * 16 + q][PULSE] = cell("C-4", I["press"], 0x30)
    r[59][BELL] = cell("A-4", I["bell"], 0x3c)
    r[59][BASS] = cell("A-2", I["horn"], 0x34)
    r[59][HITS] = cell("C-4", I["slam"], 0x3c)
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
