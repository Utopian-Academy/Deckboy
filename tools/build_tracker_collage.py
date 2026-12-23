#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Deckboy Contributors
# This file is part of Deckboy, a cue deck for live events.
# See LICENSE for details.
"""Build "Deckboy Collage", the Deckboy theme played by people on film, every
note a real recording: data/demos/tracker-collage.poop.

WHY THIS EXISTS. James, 2026-12-21 to 22, on the takes before it: "I wish
these were real clips with real sounds, not manufactured graphics"; "how is
this the deckboy theme?"; "Feels weird and sloppy, not clean ... No talking";
"I like neither the bell, nor the ship sound"; "Maybe more/different clips?".
So: the theme note for note, in tune and on the beat, played only by clips
that are one clean note or hit each.

THE PIECE, 145 BPM, A minor, about 40 seconds, as the site loop's lead plays
the theme (docs/video/deckboy-theme.mp3; bass F, G, A minor, E). A concert
marimba plays it first, alone, with a metronome; an ophicleide, a taiko and a
tabor come in; a bombarde takes the tune alone; in the break an Ecuadorian
marimba plays half the tune while a log xylophone rings roots and fifths
above it; the bombarde asks and the concert marimba answers over the full
kit; and the concert marimba brings it home to A. No clip plays on two
channels, so no player is ever on screen twice at once (James, 2026-12-23:
"I don't like seeing the same marimba clip in two places simultaneously"),
and the handpan is gone ("I swear it is not in tune"). Every note is measured and tuned (base and fine), cut
at its length, played from its real first sound so it lands on the beat, and
set to one level for its part.

THE FOOTAGE: one note or hit a clip, cut by Windy from Wikimedia Commons
(and a pool break and a typewriter from the colour set), public domain, CC0,
CC BY 3.0 and CC BY 4.0; the marimba is the Ecuadorian one (James: "except
the shot with the menora. Please remove and replace that one"). Credited in data/demos/collage-clean/CREDITS.txt and
data/demos/collage-colour/CREDITS.txt, which go into the song file too. The
cut clips are on the branch claude/collage-footage, kept out of main for their
size: pass that branch's data/demos as --media. Each clip is cut at the end of its
window with a 30 ms fade (so nothing clicks off the beat), scaled to 432
lines and brought to one loudness before it goes into the .poop.

    python tools/build_tracker_collage.py --media <data/demos of claude/collage-footage>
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

# Each clip: (folder under --media, file, where the tile looks: x, y, 0-1).
CLIPS = {
    "marimba": ("collage-clean", "n03c-marimba.mp4", 0.28, 0.62),
    "concert": ("collage-clean", "m30a-Arp_for_solo_marimba.mp4", 0.42, 0.55),
    "bombarde": ("collage-clean", "n14a-bombarde.mp4", 0.52, 0.45),
    "ophicleide": ("collage-clean", "n12a-ophicleide.mp4", 0.55, 0.45),
    "logxylo": ("collage-clean", "m21b-Entara.webm.mp4", 0.45, 0.65),
    "taiko": ("collage-clean", "m23a-Yose-daiko_2026_Paris_tou.mp4", 0.50, 0.50),
    "tabor": ("collage-clean", "m24a-Danbolina_-_Soinuenea_Fun.mp4", 0.55, 0.72),
    "tabla": ("collage-clean", "m25a-Tabla_drums_demo.webm.mp4", 0.45, 0.65),
    "tabla2": ("collage-clean", "m25c-Tabla_drums_demo.webm.mp4", 0.45, 0.65),
    "metronome": ("collage-clean", "n06c-metronome.mp4", 0.50, 0.50),
    "pool": ("collage-colour", "c03-pool-break.mp4", 0.55, 0.62),
    "typewriter": ("collage-colour", "c16-typewriter.mp4", 0.42, 0.45),
}
CREDIT_FILES = [ROOT / "data" / "demos" / "collage-clean" / "CREDITS.txt",
                ROOT / "data" / "demos" / "collage-colour" / "CREDITS.txt"]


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
                      % (I["name"], CLIPS[I["clip"]][1], s, e, h, I["base"], ("fine=%d;" % I["fine"]) if I["fine"] else "",
                         I["vol"], I["rev"], I["a"], I["rel"], s, e, s, CLIPS[I["clip"]][2], CLIPS[I["clip"]][3],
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


# Each instrument's role sets how loud its window is made (dB, RMS of the
# sound weighted as the ear hears it: K-weighting, as loudness meters use), so
# the mix stays even whatever the recordings' own levels were and a bright reed
# is not louder to the ear than a marimba at the same RMS.
LEVEL = {"lead": -14.0, "lead2": -19.0, "high": -21.0, "bass": -15.0, "arp": -19.0, "kick": -13.0,
         "snare": -16.0, "tick": -24.0, "fill": -19.0, "crash": -17.0}


# A clip's own sound, shaped before it is levelled: the bombarde's reed is
# bright and nasal, so its lowest rumble and its top are taken down a little;
# the tuned percussion loses the room's rumble below its lowest note, which
# only muddied the bass.
TONE = {"bombarde": "highpass=f=180,highshelf=f=3000:g=-4,", "marimba": "highpass=f=90,", "concert": "highpass=f=90,",
        "logxylo": "highpass=f=120,"}


def build():
    song = Song("Deckboy Collage (the Deckboy theme, played by people)", 145,
                [("Tune", 0x88), ("Tune 2", 0x70), ("Bass", 0x80), ("Kick", 0x80), ("Snare", 0x70), ("Tick", 0x98)])
    I = {}
    # TONES: each a single clean note, measured and played at its own pitch
    # (fine is 1/128 semitone). Only notes that hold their pitch made it in.
    # (Each window ends before the player's next stroke: the Ecuadorian marimba
    # strikes again at 0.28 s, the log xylophone at 0.18 s, the tabor at 0.32 s.)
    # The concert marimba (rosewood, soft mallets) plays the tune: one E4 that
    # rings for 0.6 s. The Ecuadorian marimba keeps the break.
    I["concert"] = song.inst("Concert marimba", "concert", 0.00, 0.58, 0.01, base="E-4", fine=7, rel="2t")
    I["marimba"] = song.inst("Marimba", "marimba", 0.00, 0.26, 0.01, base="A-4", fine=32, rel="1t")
    # (The bombarde's clip is a phrase: its first note holds G#4 for 0.37 s,
    # then the player moves to A. Only that first note is used.)
    I["bombarde"] = song.inst("Bombarde", "bombarde", 0.00, 0.36, 0.01, base="G#4", fine=88, a="1t", rel="2t")
    # (The ophicleide's note swells for 0.3 s; its window starts where it speaks.)
    I["ophicleide"] = song.inst("Ophicleide", "ophicleide", 0.24, 2.00, 0.29, base="A-3", fine=96, a="1t", rel="1t")
    I["logxylo"] = song.inst("Log xylophone", "logxylo", 0.00, 0.16, 0.01, base="D#4", fine=-58, rel="1t")
    # THE KIT.
    I["taiko"] = song.inst("Taiko", "taiko", 0.00, 0.35, 0.01, rel="1t")
    I["tabor"] = song.inst("Tabor", "tabor", 0.00, 0.30, 0.01, rel="1t")
    I["tabla"] = song.inst("Tabla", "tabla", 0.00, 0.35, 0.01, rel="1t")
    I["tabla2"] = song.inst("Tabla (low)", "tabla2", 0.00, 0.35, 0.01, rel="1t")
    I["metronome"] = song.inst("Metronome", "metronome", 0.00, 0.25, 0.01, rel="1t")
    I["typewriter"] = song.inst("Typewriter", "typewriter", 0.00, 0.12, 0.01, rel="1t")
    I["pool"] = song.inst("Pool break", "pool", 0.18, 0.70, 0.22, rev=0x10, rel="2t")   # the break itself is at 0.22 s
    ROLE = {"concert": "lead", "marimba": "lead", "bombarde": "lead2", "ophicleide": "bass",
            "logxylo": "arp", "taiko": "kick", "tabor": "snare", "tabla": "fill", "tabla2": "fill",
            "metronome": "tick", "typewriter": "tick", "pool": "crash"}
    for key, n in I.items():
        song.instruments[n - 1]["role"] = ROLE[key]
    TUNE, TUNE2, BASS, KICK, SNARE, TICK = range(6)
    CHORD = {"F-": (0, 4, 7), "G-": (0, 4, 7), "A-": (0, 3, 7), "E-": (0, 4, 7)}

    def hook(rows, ch, inst, octave=0, vol=0x40, first_half=False, second_half=False):
        """The theme, note for note, each note cut at its length."""
        for at, n, ln in HOOK:
            if first_half and at >= 32:
                break
            if second_half and at < 32:
                continue
            rows[at][ch] = cell(transpose(n, octave), inst, vol)
            end = at + ln
            if end < 64 and rows[end][ch].startswith("..."):
                rows[end][ch] = OFF

    def bass(rows, walk=False):
        for bar, root in enumerate(ROOTS):
            b = bar * 16
            if walk:
                for k, (row, s) in enumerate(((0, 0), (4, 0), (6, 7), (8, 12), (12, 7), (14, 0))):
                    rows[b + row][BASS] = cell(transpose(root + "3", s - 12 if s >= 12 else s), I["ophicleide"], 0x40 if k % 2 == 0 else 0x34)
                    end = b + row + (2 if row in (4, 6, 12, 14) else 4) - 1
                    if rows[end][BASS].startswith("..."):
                        rows[end][BASS] = OFF
            else:
                rows[b][BASS] = cell(root + "3", I["ophicleide"], 0x40)
                rows[b + 7][BASS] = OFF
                rows[b + 8][BASS] = cell(root + "3", I["ophicleide"], 0x38)
                rows[b + 15][BASS] = OFF

    def arps(rows, ch, inst, octave=2, soft=False, open_fifths=False):
        for bar, root in enumerate(ROOTS):
            for k, row in enumerate(range(0, 16, 2)):
                iv = CHORD[root][k % 3] + (12 if k >= 3 and k < 6 else 0)
                if open_fifths:   # root and fifth: no third to rub against the tune,
                    iv = (0, 7)[k % 2]   # and no note sped up far past the clip's own pitch
                loud, quiet = (0x34, 0x28) if soft else (0x40, 0x30)
                rows[bar * 16 + row][ch] = cell(transpose(root + str(octave), iv), inst, loud if k % 3 == 0 else quiet)

    def kit(rows, ticks=True, fills=False, bars=range(4)):
        for bar in bars:
            b = bar * 16
            for q in (0, 8):
                rows[b + q][KICK] = cell("C-4", I["taiko"], 0x40)
            rows[b + 10][KICK] = cell("C-4", I["taiko"], 0x30)
            for q in (4, 12):
                rows[b + q][SNARE] = cell("C-4", I["tabor"], 0x40)
            if ticks:
                for q in range(0, 16, 2):
                    rows[b + q][TICK] = cell("C-4", I["metronome" if q % 4 == 0 else "typewriter"], 0x40 if q % 4 == 0 else 0x30)
            if fills and bar == 3:
                for q, k in ((13, "tabla"), (14, "tabla2"), (15, "tabla")):
                    rows[b + q][SNARE] = cell("C-4", I[k], 0x38)

    pats = []
    # 00 THE TUNE ALONE: the marimba plays the theme, the metronome counts.
    r = blank(6)
    hook(r, TUNE, I["concert"], -12)
    for q in range(0, 64, 4):
        r[q][TICK] = cell("C-4", I["metronome"], 0x40)
    pats.append(r)
    # 01 THE BAND: the ophicleide's bass, the taiko and the tabor.
    r = blank(6)
    hook(r, TUNE, I["concert"], -12)
    bass(r)
    kit(r)
    pats.append(r)
    # 02 THE REED TAKES IT: the bombarde plays the tune alone.
    r = blank(6)
    hook(r, TUNE, I["bombarde"], 0)
    bass(r, walk=True)
    kit(r, fills=True)
    r[0][TICK] = cell("C-4", I["pool"], 0x40)
    pats.append(r)
    # 03 THE BREAK: the Ecuadorian marimba plays half the tune, the log xylophone rings above.
    r = blank(6)
    # Kept clear and consonant at the change: the Ecuadorian marimba has the
    # tune, the log xylophone plays only roots, fifths and octaves softly over it
    # (a chord's third rubbed against the tune's notes), and the bass is a
    # short note on each bar rather than one held through it.
    arps(r, TUNE2, I["logxylo"], octave=4, soft=True, open_fifths=True)
    hook(r, TUNE, I["marimba"], -12, 0x40, first_half=True)
    for bar in range(4):
        r[bar * 16][KICK] = cell("C-4", I["taiko"], 0x40)
        r[bar * 16][BASS] = cell(ROOTS[bar] + "3", I["ophicleide"], 0x30)
        r[bar * 16 + 6][BASS] = OFF
    for q in range(0, 64, 4):
        r[q][TICK] = cell("C-4", I["metronome"], 0x38)
    pats.append(r)
    # 04 EVERYONE: the bombarde asks, the concert marimba answers (on the same
    # channel, so one tile hands over to the other), the full kit.
    r = blank(6)
    hook(r, TUNE, I["bombarde"], 0, first_half=True)
    hook(r, TUNE, I["concert"], -12, second_half=True)
    bass(r, walk=True)
    kit(r, fills=True)
    r[0][TICK] = cell("C-4", I["pool"], 0x40)
    pats.append(r)
    # 05 HOME: the marimba once more over the bass, and it lands on A.
    r = blank(6)
    hook(r, TUNE, I["concert"], -12)
    bass(r)
    kit(r, ticks=False, bars=range(3))
    for row in range(56, 64):
        for ch in range(6):
            r[row][ch] = "... .. .. ..."
    r[56][TUNE] = cell("A-3", I["concert"], 0x40)
    r[56][TUNE2] = cell("A-4", I["logxylo"], 0x30)
    r[56][BASS] = cell("A-3", I["ophicleide"], 0x40)
    r[56][KICK] = cell("C-4", I["taiko"], 0x40)
    r[56][TICK] = cell("C-4", I["pool"], 0x38)
    # The song ends on that hit: the ophicleide's note swells after it, so it
    # fades with the pool balls instead, and a render stops at the end of the
    # order rather than going round again.
    for row in range(57, 64):
        r[row][BASS] = "... .. .. A02"
    pats.append(r)
    # One channel a clip: a player is never on screen twice at once.
    used = {}
    for rows in pats:
        for cells in rows:
            for ch, c in enumerate(cells):
                if c[4:6] not in ("..", "  ") and c[:3] != "===":
                    used.setdefault(int(c[4:6], 16), set()).add(ch)
    twice = {n: chs for n, chs in used.items() if len(chs) > 1}
    assert not twice, "a clip on two channels: %r" % twice
    song.order = list(range(len(pats)))
    return song, pats


def pattern_text(rows):
    return "".join("%02X | %s\n" % (r, " | ".join(cells)) for r, cells in enumerate(rows))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--media", required=True,
                    help="the folder holding collage-clean/media and collage-colour/media (data/demos on the "
                         "branch claude/collage-footage)")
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
    entries.append(("CREDITS.txt", b"\n".join(f.read_bytes() for f in CREDIT_FILES)))
    levels = {}
    with tempfile.TemporaryDirectory(prefix="tracker-collage-") as tmp:
        for clip, (lo, hi) in sorted(span.items()):
            name = CLIPS[clip][1]
            cut = Path(tmp) / name
            start = offsets[clip]
            subprocess.run([args.ffmpeg, "-nostdin", "-loglevel", "error", "-y", "-ss", "%.3f" % start, "-t",
                            "%.3f" % (hi - start), "-i", str(Path(args.media) / CLIPS[clip][0] / "media" / name),
                            "-map", "0:v:0", "-map", "0:a:0", "-vf", "scale=-2:432,fps=30",
                            "-c:v", "libx264", "-preset", "slow", "-crf", "29", "-pix_fmt", "yuv420p", "-g", "15",
                            "-af", TONE.get(clip, "") + "afade=t=out:st=%.3f:d=0.03,loudnorm=I=-14:TP=-1.5:LRA=11" % max(0.0, hi - start - 0.03), "-ar", "48000", "-ac", "2", "-c:a", "aac",
                            "-b:a", "128k", "-movflags", "+faststart", str(cut)], check=True)
            entries.append(("videos/" + name, cut.read_bytes()))
            # The instrument's own level: its window's RMS, brought to its role's level.
            pcm = subprocess.run([args.ffmpeg, "-nostdin", "-loglevel", "error", "-i", str(cut), "-ac", "1",
                                  "-af", "highpass=f=38,highshelf=f=1680:g=4", "-ar", "48000", "-f", "f32le", "-"],
                                 capture_output=True, check=True).stdout
            levels[clip] = (np.frombuffer(pcm, dtype=np.float32), start)
        for I in song.instruments:
            x, start = levels[I["clip"]]
            win = x[int((I["start"] - start) * 48000):int((I["end"] - start) * 48000)]
            rms = 20 * np.log10(np.sqrt(np.mean(win.astype(float) ** 2)) + 1e-9)
            I["vol"] = int(max(4, min(64, round(64 * 10 ** ((LEVEL[I["role"]] - rms) / 20)))))
            # The hit point is where the sound really starts (its level first
            # reaches 15% of its peak), so every clip lands on the beat however
            # slowly it speaks; the engine starts it that much early.
            env = np.sqrt(np.convolve(win.astype(float) ** 2, np.ones(96) / 96, "same"))
            I["hit"] = I["start"] + float(np.argmax(env > env.max() * 0.15)) / 48000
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
