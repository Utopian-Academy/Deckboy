#!/usr/bin/env python3
"""Knobs turned by the music tracker's pattern, heard and seen.

WHY THIS EXISTS. Big Tex asked on 2026-12-22 for the tracker to think "like
renoise maybe", whose effects move with the pattern. A letter in a cell that
answers OK, is saved and drawn, but turns nothing, or the wrong channel's knob,
or stays turned after STOP, looks fine on the desk. So this measures the song
rendered to a file, and asks the running song where each knob stands:

  1. A letter given to the fader turns it on its row, and no other channel's.
  2. A letter turns an effect's knob, a send, the master, a plugin instrument.
  3. A letter turns a picture effect of its own tile.
  4. SLIDE fills the rows between two values, and the sound goes down evenly.
  5. Live, the knob moves; stopped, it is back where it was put.
  6. An effect moved or taken out takes its letter with it.
  7. The letters come back with a saved show.

    python3 tools/check_tracker_knobs.py --exe build/Deckboy
"""

import os
import re
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from check_tracker_fx import RATE, band_level, db, sound_of  # noqa: E402
from deckboy_harness import Deckboy, find_ffmpeg, finish, parse_args  # noqa: E402

W, H = 180, 320
ROW = 0.12   # 125 BPM at speed 6


def main():
    args = parse_args(__doc__, 5807)
    vst3 = os.environ.get("TRACKER_FX_VST3") or os.path.join(os.path.dirname(args.exe), "test-vst3")
    fails, notes = [], []

    def note(name, ok, info=""):
        print("  %-66s %s" % (name, "ok" if ok else "FAIL  " + str(info)[:300]), flush=True)
        if not ok:
            fails.append("%s -- %s" % (name, str(info)[:300]))

    ffmpeg = find_ffmpeg(args.exe, args.ffmpeg)
    if not ffmpeg:
        print("no ffmpeg: this check needs one to make its clips and read the render back")
        return 1
    if not os.path.isdir(vst3) or not os.listdir(vst3):
        print("no test plugins in %s: build the targets DeckboyTestDelay and DeckboyTestSynth" % vst3)
        return 1
    os.environ["DECKBOY_VST3_PATH"] = vst3
    os.environ.setdefault("SDL_AUDIO_DRIVER", "dummy")

    def send(app, *words):
        for w in words:
            r = app.send(w)
            if not r.startswith("OK"):
                note("  " + w, False, r)

    def loaded(app, count):
        deadline = time.monotonic() + 30
        while time.monotonic() < deadline and "loaded=%d" % count not in app.send("MUSIC LOADED"):
            time.sleep(0.25)

    takes = [0]

    def render(app, seconds=3):
        takes[0] += 1
        out = os.path.join(app.root, "take%d.mp4" % takes[0])
        reply = app.send("MUSIC RENDER %s %d %dx%d" % (out, seconds, W, H))
        deadline = time.monotonic() + 60
        while reply.startswith("OK") and time.monotonic() < deadline:
            time.sleep(0.25)
            found = re.search(r'render="([^"]*)"', app.send("MUSIC"))
            if found and found.group(1) and "rendering" not in found.group(1):
                break
        return out, (sound_of(ffmpeg, out) if os.path.isfile(out) else [])

    def frame(path, at):
        raw = subprocess.run([ffmpeg, "-nostdin", "-v", "error", "-ss", "%.3f" % at, "-i", path, "-frames:v", "1",
                              "-f", "rawvideo", "-pix_fmt", "gray", "-"], capture_output=True, timeout=60).stdout
        return raw[:W * H] if len(raw) >= W * H else b""

    def apart(a, b, top):
        """How far apart two frames are in the top or the bottom half."""
        if not a or not b:
            return -1.0
        lo, hi = (0, W * H // 2) if top else (W * H // 2, W * H)
        return sum(abs(x - y) for x, y in zip(a[lo:hi], b[lo:hi])) / (hi - lo)

    with Deckboy(args, prefix="deckboy-tracker-knobs-", extra_args=["--allow-multi-instance"]) as app:
        print("check: knobs the music tracker's pattern turns")
        print()
        media = os.path.join(app.root, "media")
        os.makedirs(media, exist_ok=True)
        for name, hz in (("low", 440), ("high", 5000)):
            subprocess.run([ffmpeg, "-nostdin", "-v", "error", "-y", "-f", "lavfi", "-i", "testsrc2=s=180x160:r=25:d=4",
                            "-f", "lavfi", "-i", "aevalsrc='0.1*sin(2*PI*%d*t)':s=48000:d=4" % hz, "-shortest",
                            "-c:v", "mpeg4", "-q:v", "3", "-c:a", "pcm_s16le", os.path.join(media, name + ".mov")], check=True)
        send(app, "TRACKER MODE MUSIC", "MUSIC NEW", "MUSIC CHANNELS 2", "MUSIC BPM 125",
             "MUSIC INST ADD %s" % os.path.join(media, "low.mov"), "MUSIC INST ADD %s" % os.path.join(media, "high.mov"),
             "MUSIC INST 1 SET end=4", "MUSIC INST 2 SET end=4")
        loaded(app, 2)
        send(app, "MUSIC CELL 00 00 1 C-4 01 20 ...", "MUSIC CELL 00 00 2 C-4 02 20 ...")

        # When row 0 is heard in the file: the first sample past the noise.
        _, plain = render(app)
        start = next((i for i, v in enumerate(plain) if abs(v) > 0.003), 0) / RATE

        def level(pcm, hz, row):
            at = start + row * ROW + 0.03
            return db(band_level(pcm[int(at * RATE):int((at + 0.3) * RATE)], hz))

        low, high = level(plain, 440, 10), level(plain, 5000, 10)
        note("the song renders", low > -50 and high > -50, "%.1f and %.1f dB" % (low, high))

        said = app.send("MUSIC KNOB 1 J gain")
        note("1 a letter for the fader", "J:gain" in said, said)
        send(app, "MUSIC CELL 00 08 1 ... .. .. J40", "MUSIC CELL 00 10 1 ... .. .. J80")
        _, pcm = render(app)
        note("1 it is 6 dB down from its row", abs(low - level(pcm, 440, 10) - 6.02) < 0.6, "%.1f -> %.1f" % (low, level(pcm, 440, 10)))
        note("1 and up again where the pattern says", abs(low - level(pcm, 440, 18)) < 0.6, "%.1f" % level(pcm, 440, 18))
        note("1 before its row it was as it was", abs(low - level(pcm, 440, 3)) < 0.6, "%.1f" % level(pcm, 440, 3))
        note("1 and the other channel is left alone", abs(high - level(pcm, 5000, 10)) < 0.6, "%.1f -> %.1f" % (high, level(pcm, 5000, 10)))

        # an effect's knob on channel 2
        send(app, "MUSIC FX 2 ADD lpf 0", "MUSIC FX 2 1 0 20 0 0 0", "MUSIC KNOB 2 M fx1.amount", "MUSIC CELL 00 08 2 ... .. .. MFF")
        _, pcm = render(app)
        note("2 a letter shuts a low pass", high - level(pcm, 5000, 10) > 15 and abs(high - level(pcm, 5000, 3)) < 0.8,
             "%.1f, then %.1f" % (level(pcm, 5000, 3), level(pcm, 5000, 10)))
        # 6: the effect moves, its letter with it; taken out, so is the letter
        send(app, "MUSIC FX 2 ADD comp 0", "MUSIC FX 2 1 MOVE 2")
        note("6 the effect moved, its letter with it", "M:fx2.amount" in app.send("MUSIC KNOB 2"), app.send("MUSIC KNOB 2"))
        send(app, "MUSIC FX 2 2 OFF")
        note("6 taken out, the letter is free", "M:" not in app.send("MUSIC KNOB 2"), app.send("MUSIC KNOB 2"))
        send(app, "MUSIC FX 2 CLEAR", "MUSIC CELL 00 08 2 ... .. .. ...")

        # the master, from channel 2's column
        send(app, "MUSIC KNOB 2 N master.gain", "MUSIC CELL 00 08 2 ... .. .. N20")
        _, pcm = render(app)
        note("2 the master, from another channel's column", 9 < high - level(pcm, 5000, 10) < 15, "%.1f -> %.1f" % (high, level(pcm, 5000, 10)))
        send(app, "MUSIC KNOB 2 CLEAR", "MUSIC CELL 00 08 2 ... .. .. ...")

        # a slide: from 80 to 00 over 16 rows
        send(app, "MUSIC CELL 00 04 1 ... .. .. J80", "MUSIC CELL 00 08 1 ... .. .. ...", "MUSIC CELL 00 10 1 ... .. .. ...", "MUSIC CELL 00 14 1 ... .. .. J00")
        said = app.send("MUSIC SLIDE 00 04 14 1")
        note("4 a slide is written", "15 rows written" in said, said)
        _, pcm = render(app)
        levels = [level(pcm, 440, r) for r in (5, 9, 13, 17)]
        note("4 it goes down all the way", all(a - b > 1.0 for a, b in zip(levels, levels[1:])), ["%.1f" % v for v in levels])
        note("4 half way it is at half", abs(low - level(pcm, 440, 12) - 6) < 1.6, "%.1f" % (low - level(pcm, 440, 12)))

        # the picture of channel 1's tile only: on top, with two channels
        picture, _ = render(app)
        base = frame(picture, 1.8)
        send(app, "MUSIC PIC 2 ADD mosaic 0", "MUSIC KNOB 2 Z pic1.amount", "MUSIC CELL 00 08 2 ... .. .. ZFF")
        picture, _ = render(app)
        after = frame(picture, 1.8)
        own, other = apart(base, after, False), apart(base, after, True)
        note("3 a letter turns a picture effect of its tile", own > 5, "%.2f" % own)
        # The file is compressed whole, so the other tile's grain moves a little.
        note("3 and leaves the other tile", 0 <= other < 1.5 and other * 5 < own, "%.2f, its own %.2f" % (other, own))

        # a plugin instrument's control, live as well
        send(app, "MUSIC INST ADD PLUGIN DeckboyTestSynth", "MUSIC CELL 00 00 1 A-4 03 20 ...", "MUSIC KNOB 1 CLEAR",
             "MUSIC KNOB 1 W inst03.1", "MUSIC CELL 00 04 1 ... .. .. W20", "MUSIC CELL 00 14 1 ... .. .. ...")
        for r in range(5, 0x14):
            send(app, "MUSIC CELL 00 %02X 1 ... .. .. ..." % r)
        _, pcm = render(app)
        drop = level(pcm, 440, 0) - level(pcm, 440, 10)
        note("2 a letter turns a plugin instrument's level", 12 < drop < 24, "%.1f dB" % drop)
        params = app.send("MUSIC INST 3 PARAMS")
        send(app, "MUSIC PLAY SONG")
        deadline = time.monotonic() + 6
        knob = ""
        while time.monotonic() < deadline and "W:inst03.1=20" not in knob:
            time.sleep(0.1)
            knob = app.send("MUSIC KNOB 1")
        moved = app.send("MUSIC INST 3 PARAMS")
        note("5 live, the knob is where the pattern has it", "W:inst03.1=20" in knob and params != moved, knob + " | " + moved)
        send(app, "MUSIC STOP")
        time.sleep(0.5)
        back = app.send("MUSIC INST 3 PARAMS")
        note("5 stopped, it is back where it was put", back == params, params + " -> " + back)
        note("5 and nothing holds it", app.send("MUSIC KNOB 1").rstrip().endswith("W:inst03.1"), app.send("MUSIC KNOB 1"))

        for bad in ("MUSIC KNOB 1 K gain", "MUSIC KNOB 1 J fx3.a", "MUSIC KNOB 1 J loudness", "MUSIC KNOB 9 J gain", "MUSIC SLIDE 00 20 28 1"):
            note("  refused: " + bad, not app.send(bad).startswith("OK"), app.send(bad))

        saved = app.saved_show()
        other = Deckboy(args, prefix="deckboy-tracker-knobs-back-", extra_args=["--allow-multi-instance"], port=args.port + 1)
        with open(other.show, "w", encoding="utf-8") as f:
            f.write(saved)
        with other as again:
            loaded(again, 3)
            time.sleep(1.0)
            one, two = again.send("MUSIC KNOB 1"), again.send("MUSIC KNOB 2")
            note("7 the letters come back with the show", "W:inst03.1" in one and "Z:pic1.amount" in two, one + " | " + two)
            _, pcm2 = render(again)
            note("7 and turn the same knobs", abs(level(pcm, 440, 10) - level(pcm2, 440, 10)) < 0.6, "%.1f and %.1f" % (level(pcm, 440, 10), level(pcm2, 440, 10)))
        if fails:
            app.log_excerpt(r"music|tracker|audio|sound|plugin", lines=30)
    return finish("knobs the music tracker's pattern turns", fails, notes)


if __name__ == "__main__":
    sys.exit(main())
