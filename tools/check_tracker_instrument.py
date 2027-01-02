#!/usr/bin/env python3
"""A VST3 instrument played from the music tracker's notes, heard.

WHY THIS EXISTS. Big Tex asked on 2026-12-22 for the tracker to work with
VSTs. An instrument that is loaded, listed and drawn but silent, a semitone
out, or late against the clips beside it answers OK all the same. Deckboy's
test synth is one sine a note, starting on the sample it is told to, so the
song rendered to a file says exactly what was played:

  1. A plugin becomes an instrument, and its notes sound at their own pitch.
  2. A note starts with the clip on the same row, and a key-off stops it.
  3. The volume column is how hard the key is struck.
  4. Two notes on two channels are two notes: one stopping leaves the other.
  5. A knob of the plugin's is heard, and comes back with a saved show.
  6. The channel's own effects and fader treat it.
  7. A plugin this machine does not have is named, and the song plays on.

    python3 tools/check_tracker_instrument.py --exe build/Deckboy
"""

import math
import os
import re
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from check_tracker_fx import RATE, band_level, db, sound_of  # noqa: E402
from deckboy_harness import Deckboy, find_ffmpeg, finish, parse_args  # noqa: E402

SYNTH = "DeckboyTestSynth"


def main():
    args = parse_args(__doc__, 5803)
    vst3 = os.environ.get("TRACKER_FX_VST3") or os.path.join(os.path.dirname(args.exe), "test-vst3")
    fails, notes = [], []

    def note(name, ok, info=""):
        print("  %-66s %s" % (name, "ok" if ok else "FAIL  " + str(info)[:300]), flush=True)
        if not ok:
            fails.append("%s -- %s" % (name, str(info)[:300]))

    ffmpeg = find_ffmpeg(args.exe, args.ffmpeg)
    if not ffmpeg:
        print("no ffmpeg: this check needs one to make its sound and read the render back")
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

    def render(app, seconds=2):
        takes[0] += 1
        out = os.path.join(app.root, "take%d.mp4" % takes[0])
        reply = app.send("MUSIC RENDER %s %d 180x320" % (out, seconds))
        if not reply.startswith("OK"):
            return [], reply
        deadline = time.monotonic() + 60
        said = ""
        while time.monotonic() < deadline:
            time.sleep(0.25)
            found = re.search(r'render="([^"]*)"', app.send("MUSIC"))
            said = found.group(1) if found else ""
            if said and "rendering" not in said:
                break
        return (sound_of(ffmpeg, out) if os.path.isfile(out) else []), said

    def part(pcm, a, b):
        return pcm[int(a * RATE):int(b * RATE)]

    def level(pcm, hz):
        return db(band_level(pcm, hz)) if len(pcm) else -180.0

    def tone(pcm, hz):
        """How much of one frequency there is in all of it: long enough to tell a semitone."""
        c = sum(v * math.cos(2 * math.pi * hz * i / RATE) for i, v in enumerate(pcm))
        s = sum(v * math.sin(2 * math.pi * hz * i / RATE) for i, v in enumerate(pcm))
        return db(math.hypot(c, s) * 2.0 / max(1, len(pcm)))

    def clear(app):
        send(app, *["MUSIC CELL 00 %02X %d ... .. .. ..." % (r, ch) for r in (0, 4, 8, 16) for ch in (1, 2, 3)])

    with Deckboy(args, prefix="deckboy-tracker-inst-") as app:
        print("check: a VST3 instrument in the music tracker")
        print()
        media = os.path.join(app.root, "media")
        os.makedirs(media, exist_ok=True)
        tick = os.path.join(media, "tick.wav")
        subprocess.run([ffmpeg, "-nostdin", "-v", "error", "-y", "-f", "lavfi", "-i",
                        "aevalsrc='0.4*sin(2*PI*5000*t)':s=48000:d=0.1", "-c:a", "pcm_s16le", tick], check=True)
        # 125 BPM at speed 6: a row is 0.12 s.
        send(app, "TRACKER MODE MUSIC", "MUSIC NEW", "MUSIC CHANNELS 3", "MUSIC BPM 125", "MUSIC INST ADD %s" % tick)
        loaded(app, 1)
        said = app.send("MUSIC INST ADD PLUGIN %s" % SYNTH)
        # A plugin opens on a thread of its own (PluginOpener): the answer can
        # be "loading", and the instrument arrives when it has opened.
        deadline = time.monotonic() + 15
        while "state=running" not in said and time.monotonic() < deadline:
            time.sleep(0.2)
            said = app.send("MUSIC INST 02 PLUGIN")
        note("1 the synth is an instrument", "instrument 02" in said and "state=running" in said, said)

        send(app, "MUSIC CELL 00 00 1 A-4 02 20 ...", "MUSIC CELL 00 08 1 === .. .. ...", "MUSIC CELL 00 00 2 C-4 01 10 ...")
        pcm, why = render(app)
        held = part(pcm, 0.2, 0.9)
        a4, near = tone(held, 440), max(tone(held, 415.3), tone(held, 466.16))
        note("1 A-4 is 440 Hz", a4 > -40 and a4 - near > 20, "%.1f dB, a semitone off %.1f, %s" % (a4, near, why))
        first = lambda take, lo: next((i for i, v in enumerate(take) if abs(v) > lo), -1) * 1000.0 / RATE
        off = max((abs(v) for v in part(pcm, 1.15, 1.9)), default=0.0)
        note("2 a key-off eight rows on stops it", off < 1e-3, "%.4f" % off)

        send(app, "MUSIC CELL 00 00 2 ... .. .. ...")
        synth, _ = render(app)
        send(app, "MUSIC CELL 00 00 1 ... .. .. ...", "MUSIC CELL 00 08 1 ... .. .. ...", "MUSIC CELL 00 00 2 C-4 01 10 ...")
        clip, _ = render(app)
        note("2 it starts with the clip on its row", abs(first(synth, 0.004) - first(clip, 0.004)) < 2.0 and first(synth, 0.004) >= 0,
             "%.1f and %.1f ms" % (first(synth, 0.004), first(clip, 0.004)))

        clear(app)
        send(app, "MUSIC CELL 00 00 1 A-4 02 10 ...", "MUSIC CELL 00 04 1 === .. .. ...")
        pcm, _ = render(app)
        soft = level(part(pcm, 0.1, 0.4), 440)
        send(app, "MUSIC CELL 00 00 1 A-4 02 20 ...")
        pcm, _ = render(app)
        hard = level(part(pcm, 0.1, 0.4), 440)
        note("3 twice the volume is a harder key", 4.0 < hard - soft < 8.0, "%.1f -> %.1f dB" % (soft, hard))

        clear(app)
        send(app, "MUSIC CELL 00 00 1 A-4 02 10 ...", "MUSIC CELL 00 00 3 E-5 02 10 ...", "MUSIC CELL 00 04 1 === .. .. ...")
        pcm, _ = render(app)
        both, after = part(pcm, 0.1, 0.4), part(pcm, 0.7, 1.2)
        note("4 two channels are two notes", level(both, 440) > -45 and level(both, 659.26) > -45, "%.1f and %.1f" % (level(both, 440), level(both, 659.26)))
        note("4 one stopped leaves the other", level(after, 440) < level(both, 440) - 25 and abs(level(after, 659.26) - level(both, 659.26)) < 1.5,
             "%.1f and %.1f" % (level(after, 440), level(after, 659.26)))

        clear(app)
        send(app, "MUSIC CELL 00 00 1 A-4 02 10 ...", "MUSIC CELL 00 08 1 === .. .. ...")
        plain, _ = render(app)
        knobs = app.send("MUSIC INST 2 PARAMS")
        note("5 its knobs are listed", "1:Level" in knobs and "2:Octave" in knobs, knobs)
        send(app, "MUSIC INST 2 PARAM Level 50")
        pcm, _ = render(app)
        drop = level(part(plain, 0.2, 0.8), 440) - level(part(pcm, 0.2, 0.8), 440)
        full = re.search(r"1:Level=(\d+)", knobs)
        note("5 half its level is heard", full and drop > 1.0, "%.1f dB from %s" % (drop, full and full.group(1)))
        saved = app.saved_show()

        send(app, "MUSIC GAIN 1 -12")
        faded, _ = render(app)
        d = level(part(pcm, 0.2, 0.8), 440) - level(part(faded, 0.2, 0.8), 440)
        note("6 the channel's fader treats it", abs(d - 12) < 0.7, "%.1f dB" % d)
        send(app, "MUSIC GAIN 1 0", "MUSIC FX 1 ADD lpf 100", "MUSIC FX 1 1 100 0 0 0 0")
        dull, _ = render(app)
        d = level(part(pcm, 0.2, 0.8), 440) - level(part(dull, 0.2, 0.8), 440)
        note("6 and so do its effects", d > 3, "%.1f dB" % d)
        send(app, "MUSIC FX 1 CLEAR")

        send(app, "MUSIC PLAY SONG")
        time.sleep(1.5)
        status, inst = app.send("MUSIC"), app.send("MUSIC INST 2 PLUGIN")
        note("1 and it plays live", "state=song" in status and "state=running" in inst, status + inst)
        send(app, "MUSIC STOP")

        other = Deckboy(args, prefix="deckboy-tracker-inst-back-", extra_args=["--allow-multi-instance"], port=args.port + 1)
        with open(other.show, "w", encoding="utf-8") as f:
            f.write(saved)
        with other as back:
            loaded(back, 1)
            time.sleep(1.0)
            knobs = back.send("MUSIC INST 2 PARAMS")
            note("5 opened again, its knob is where it was", "1:Level=50" in knobs, knobs)
            again, _ = render(back)
            d = level(part(pcm, 0.2, 0.8), 440) - level(part(again, 0.2, 0.8), 440)
            note("5 and it sounds the same", abs(d) < 0.5, "%.1f dB" % d)

        away = Deckboy(args, prefix="deckboy-tracker-inst-away-", extra_args=["--allow-multi-instance"], port=args.port + 2)
        with open(away.show, "w", encoding="utf-8") as f:
            f.write(saved.replace(SYNTH, "NotOnThisMachine"))
        with away as gone:
            loaded(gone, 1)
            time.sleep(1.0)
            send(gone, "MUSIC CELL 00 00 2 C-4 01 10 ...")
            inst = gone.send("MUSIC INST 2 PLUGIN")
            note("7 an instrument that is not here is named", "NotOnThisMachine" in inst and "state=missing" in inst, inst)
            pcm, said = render(gone)
            note("7 the render says it went without it", "NotOnThisMachine" in said, said)
            note("7 and the rest of the song plays", level(part(pcm, 0.0, 0.5), 5000) > -45, "%.1f" % level(part(pcm, 0.0, 0.5), 5000))
        if fails:
            app.log_excerpt(r"music|tracker|audio|sound|plugin", lines=30)
    return finish("a VST3 instrument in the music tracker", fails, notes)


if __name__ == "__main__":
    sys.exit(main())
