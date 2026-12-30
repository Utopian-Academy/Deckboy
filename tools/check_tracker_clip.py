#!/usr/bin/env python3
"""The music tracker's clip editor, on a take whose every note is known.

WHY THIS EXISTS. Big Tex asked on 2026-12-23 for clips to be cut and
prepared inside Deckboy: "make sure tracker mode has the ability and easy to
use interface to edit trim prepare clips etc. ... I'd like the ability to do
it all in deckboy." The editor answers OK whether or not it found the notes,
cut them where they are or tuned them, so this makes a take of six struck
notes at known times and pitches, loud and soft, and checks:

  1. The editor opens on an instrument and reads the whole file, sound and
     pictures.
  2. FIND finds the six notes, each hit within 15 ms of where it was struck.
  3. MAKE makes an instrument for each: the same file, a stretch that starts
     before its hit and ends before the next note, tuned to the note played.
  4. A marker dragged moves the stretch, and is kept inside the rules (the
     hit inside the stretch, no more than 8 s).
  5. LEVEL ALL gives every note a level by how loud it is to the ear.
  6. Framing is kept, and a second key makes a path.
  7. Esc closes it, and the pattern's keys write nothing while it is open.

With --out, pictures of the editor go there for people to look at.

    python3 tools/check_tracker_clip.py --exe build/Deckboy [--out build/tracker-clip]
"""

import math
import os
import re
import shutil
import struct
import subprocess
import sys
import time
import wave

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from deckboy_harness import Deckboy, find_ffmpeg, finish, parse_args  # noqa: E402

# when, which note (A-4 = 57), how hard
NOTES = [(0.50, 57, 0.9), (1.30, 60, 0.5), (2.05, 64, 0.25), (3.10, 57, 0.9), (4.20, 62, 0.12), (5.00, 69, 0.7)]
NAMES = ["C-", "C#", "D-", "D#", "E-", "F-", "F#", "G-", "G#", "A-", "A#", "B-"]


def note_name(n):
    return "%s%d" % (NAMES[n % 12], n // 12)


def take(path, rate=48000, seconds=6.0):
    """Struck notes: a tone with two partials that hits at once and dies away, over a little hiss."""
    n = int(rate * seconds)
    buf = [0.0] * n
    seed = 12345
    for i in range(n):
        seed = (seed * 1103515245 + 12345) & 0x7FFFFFFF
        buf[i] = (seed / 0x7FFFFFFF - 0.5) * 0.004
    for at, note, amp in NOTES:
        hz = 440.0 * 2 ** ((note - 57) / 12.0)
        a = int(at * rate)
        for i in range(a, min(n, a + int(rate * 0.7))):
            t = (i - a) / rate
            env = math.exp(-t / 0.15)
            buf[i] += amp * env * (math.sin(2 * math.pi * hz * t) + 0.3 * math.sin(4 * math.pi * hz * t)) / 1.3
    with wave.open(path, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(rate)
        w.writeframes(b"".join(struct.pack("<h", int(max(-1, min(1, v)) * 32000)) for v in buf))


def main():
    out = None
    if "--out" in sys.argv:   # the harness's own arguments do not know it
        i = sys.argv.index("--out")
        out = sys.argv[i + 1]
        del sys.argv[i:i + 2]
    args = parse_args(__doc__, 5811)
    fails, notes = [], []

    def note(name, ok, info=""):
        print("  %-66s %s" % (name, "ok" if ok else "FAIL  " + str(info)[:300]), flush=True)
        if not ok:
            fails.append("%s -- %s" % (name, str(info)[:300]))

    ffmpeg = find_ffmpeg(args.exe, args.ffmpeg)
    if not ffmpeg:
        print("no ffmpeg: this check needs one to make its take")
        return 1
    os.environ.setdefault("SDL_AUDIO_DRIVER", "dummy")
    if out:
        os.makedirs(out, exist_ok=True)

    def send(app, *words):
        last = ""
        for w in words:
            last = app.send(w)
            if not last.startswith("OK"):
                note("  " + w, False, last)
        return last

    def clip(app):
        return app.send("MUSIC CLIP")

    def field(reply, key):
        m = re.search(r"\b%s=([^ ]+)" % re.escape(key), reply)
        return m.group(1) if m else ""

    def instruments(app):
        """Every instrument's fields, from the song as text."""
        song = app.send("MUSIC SONG", timeout=20)
        found = []
        for line in song.split(" // "):   # a reply is one line: the song's lines are joined with " // "
            if "TURD" not in line or "start=" not in line:
                continue
            kv = dict(p.split("=", 1) for p in line[line.index("TURD"):].split(";")[1:] if "=" in p)
            found.append(kv)
        return found

    def snap(app, name):
        if not out:
            return
        bmp = os.path.join(app.root, name + ".bmp")
        if app.send("UISNAP %s" % bmp).startswith("OK"):
            deadline = time.monotonic() + 10
            while time.monotonic() < deadline and not (os.path.exists(bmp) and os.path.getsize(bmp) > 1000):
                time.sleep(0.1)
            time.sleep(0.3)
            subprocess.run([ffmpeg, "-nostdin", "-v", "error", "-y", "-i", bmp, os.path.join(out, name + ".png")])

    with Deckboy(args, prefix="deckboy-tracker-clip-") as app:
        print("check: the music tracker's clip editor")
        print()
        media = os.path.join(app.root, "media")
        os.makedirs(media, exist_ok=True)
        wav = os.path.join(media, "take.wav")
        take(wav)
        mp4 = os.path.join(media, "take.mp4")
        subprocess.run([ffmpeg, "-nostdin", "-v", "error", "-y", "-f", "lavfi", "-i", "testsrc2=s=640x360:r=30:d=6", "-i", wav,
                        "-c:v", "libx264", "-pix_fmt", "yuv420p", "-c:a", "aac", "-b:a", "192k", "-shortest", mp4], check=True)
        send(app, "DASH TRACKER", "TRACKER MODE MUSIC", "MUSIC NEW", "MUSIC CHANNELS 4", "MUSIC INST ADD %s" % mp4)
        deadline = time.monotonic() + 30
        while time.monotonic() < deadline and "loaded=1" not in app.send("MUSIC LOADED"):
            time.sleep(0.25)

        # 1 the editor reads the whole file
        reply = app.send("MUSIC CLIP OPEN 01")
        note("1 the editor opens on instrument 01", reply.startswith("OK"), reply)
        deadline = time.monotonic() + 30
        while time.monotonic() < deadline and field(clip(app), "loaded") != "1":
            time.sleep(0.25)
        state = clip(app)
        secs = float(field(state, "seconds") or 0)
        note("1 it reads the whole file", abs(secs - 6.0) < 0.1, state)
        note("1 and its pictures", int(field(state, "thumbs") or 0) >= 30, state)

        # 2 the six notes
        send(app, "MUSIC CLIP VIEW 0 6")
        reply = send(app, "MUSIC CLIP FIND 60")
        state = clip(app)
        spans = [tuple(float(v) for v in s.split("/")) for s in re.findall(r" ([0-9.]+/[0-9.]+/[0-9.]+)", state)]
        note("2 FIND finds six notes", len(spans) == len(NOTES), state)
        for (at, _, _), sp in zip(NOTES, spans):
            note("2 the note at %.2f s hits at %.3f" % (at, sp[1]), abs(sp[1] - at) < 0.015, sp)
        for a, b in zip(spans, spans[1:]):
            note("2 a stretch ends before the next note's", a[2] < b[1], (a, b))
        app.send("MUSIC CLIP HEAD 3.11")
        time.sleep(0.6)
        snap(app, "clip-editor-found")

        # 3 an instrument for each, tuned
        before = len(instruments(app))
        reply = send(app, "MUSIC CLIP MAKE")
        made = instruments(app)
        note("3 MAKE makes six instruments", len(made) - before == len(NOTES), "%d before, %d after" % (before, len(made)))
        for (at, n, _), inst in zip(NOTES, made[before:]):
            ok = abs(float(inst.get("hit", -1)) - at) < 0.015 and float(inst.get("start", 9)) < float(inst.get("hit", 0)) < float(inst.get("end", 0))
            note("3 the one at %.2f s plays its own stretch" % at, ok, inst)
            note("3 and is tuned to %s" % note_name(n), inst.get("base") == note_name(n) and abs(int(inst.get("fine", 0))) < 20,
                 "%s %s" % (inst.get("base"), inst.get("fine")))
            note("3 from the same file", os.path.basename(inst.get("video", "")) == "take.mp4", inst.get("video"))

        # 4 dragging the markers
        send(app, "MUSIC CLIP OPEN 03")
        deadline = time.monotonic() + 20
        while time.monotonic() < deadline and field(clip(app), "loaded") != "1":
            time.sleep(0.2)
        send(app, "MUSIC CLIP DRAG E 1.90")
        i3 = instruments(app)[2]
        note("4 E dragged moves the end", abs(float(i3["end"]) - 1.90) < 0.002, i3)
        send(app, "MUSIC CLIP DRAG S 1.95")
        i3 = instruments(app)[2]
        note("4 S past E stops short of it", float(i3["start"]) < float(i3["end"]) and float(i3["hit"]) >= float(i3["start"]), i3)
        send(app, "MUSIC CLIP DRAG S 1.20", "MUSIC CLIP DRAG H 1.31", "MUSIC CLIP DRAG E 1.90")
        i3 = instruments(app)[2]
        note("4 S, H and E land where they are dragged", abs(float(i3["start"]) - 1.20) < 0.002 and abs(float(i3["hit"]) - 1.31) < 0.002, i3)
        send(app, "MUSIC CLIP DRAG E 30")
        i3 = instruments(app)[2]
        note("4 E is never past the end of the file", float(i3["end"]) <= 6.0 + 0.05, i3)
        snap(app, "clip-editor-instrument")

        # 5 levels. Every window of a file is brought to the same peak as it is
        # read, so the made notes arrive at one level whatever their strength
        # in the take; LEVEL ALL then sets each by how loud it is to the ear:
        # every one gets a level, and two notes of the same pitch and shape
        # (0.50 s and 3.10 s, both A-4) end up within 2 dB of each other.
        deadline = time.monotonic() + 30
        while time.monotonic() < deadline:
            m = re.search(r"loaded=(\d+) failed=(\d+) of (\d+)", app.send("MUSIC LOADED"))
            if m and int(m.group(1)) + int(m.group(2)) == int(m.group(3)):
                break
            time.sleep(0.25)
        send(app, "MUSIC CLIP LEVEL ALL")
        lv = instruments(app)

        def gain(inst):
            amp = inst.get("amp", "100-100").split("|")[0].split("-")[0]
            return int(inst.get("vol", "40"), 16) / 64.0 * int(amp) / 100.0

        made_lv = lv[before:before + len(NOTES)]
        note("5 LEVEL ALL gives every made note a level", all(gain(i) != 1.0 for i in made_lv), [gain(i) for i in made_lv])
        a1, a3 = lv[before], lv[before + 3]
        note("5 two notes of the same kind end within 2 dB", abs(20 * math.log10(gain(a1) / gain(a3))) < 2.0,
             "%.2f and %.2f" % (gain(a1), gain(a3)))

        # 6 framing
        send(app, "MUSIC CLIP FOCUS 0.25 0.7")
        i3 = instruments(app)[2]
        note("6 FOCUS frames the tile", re.match(r"[0-9.]+:0\.250,0\.700$", i3.get("focus", "")) is not None, i3.get("focus"))
        send(app, "MUSIC CLIP HEAD 1.6", "MUSIC CLIP KEY")
        i3 = instruments(app)[2]
        note("6 KEY adds a second key, a path", i3.get("focus", "").count("|") == 1, i3.get("focus"))
        snap(app, "clip-editor-framing")

        # 7 keys
        cells = app.send("MUSIC SONG", timeout=20).count("C-4 01")
        app.send("MUSIC CLIP CLOSE")
        app.send("KEY space")   # EDIT on, while the song is stopped
        app.send("MUSIC CLIP OPEN 03")
        for k in ("z", "x", "c"):
            app.send("KEY %s" % k)
        note("7 the pattern's keys write nothing while it is open", app.send("MUSIC SONG", timeout=20).count("C-4 01") == cells)
        app.send("KEY Escape")
        note("7 Esc closes it", field(clip(app), "open") == "0", clip(app))
        if fails:
            app.log_excerpt(r"music|tracker|clip", lines=30)
    return finish("the tracker's clip editor", fails, notes)


if __name__ == "__main__":
    sys.exit(main())
