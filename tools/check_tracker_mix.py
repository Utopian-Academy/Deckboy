#!/usr/bin/env python3
"""The tracker's mixer: channel effects, plugins, sends and the master, heard.

WHY THIS EXISTS. Big Tex asked on 2026-12-22 for the tracker's sound side to
work with VSTs and be more useful, "think like renoise maybe", and then for a
mixer. A mixer's words can all answer OK while nothing it does is heard, so
this measures the song itself, rendered to a file and played live:

  1. The song with no mix is the baseline; a mix taken off again gives the
     same sound back, sample for sample.
  2. A channel's fader moves that channel and no other.
  3. A VST3 on one channel is heard on that channel and no other, and a plugin
     that holds the sound back (50 ms) does not put that channel late.
  4. A send track with an echo sounds where the channel itself is silent.
  5. The master's low pass takes the top off everything.
  6. The mix comes back with a saved show, plugin settings and all.
  7. A plugin that crashes is switched off and named, live and in RENDER, and
     the song plays on; so is one this machine does not have.

The plugins are Deckboy's own test ones (tools/test_vst3), built beside the
app. Their folder is <build>/test-vst3 unless --vst3 says otherwise.

    python3 tools/check_tracker_mix.py --exe build/Deckboy
"""

import os
import re
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from check_tracker_fx import RATE, band_level, db, sound_of  # noqa: E402
from deckboy_harness import Deckboy, find_ffmpeg, finish, parse_args  # noqa: E402


def main():
    args = parse_args(__doc__, 5795)
    vst3 = os.environ.get("TRACKER_FX_VST3") or os.path.join(os.path.dirname(args.exe), "test-vst3")
    fails, notes = [], []

    def note(name, ok, info=""):
        print("  %-66s %s" % (name, "ok" if ok else "FAIL  " + str(info)[:300]), flush=True)
        if not ok:
            fails.append("%s -- %s" % (name, str(info)[:300]))

    ffmpeg = find_ffmpeg(args.exe, args.ffmpeg)
    if not ffmpeg:
        print("no ffmpeg: this check needs one to make its sounds and read the render back")
        return 1
    if not os.path.isdir(vst3) or not os.listdir(vst3):
        print("no test plugins in %s: build the targets DeckboyTestDelay and DeckboyTestSynth" % vst3)
        return 1
    os.environ["DECKBOY_VST3_PATH"] = vst3
    os.environ.setdefault("SDL_AUDIO_DRIVER", "dummy")

    def send(app, *words):
        bad = [(w, r) for w, r in ((w, app.send(w)) for w in words) if not r.startswith("OK")]
        note("  " + words[0], not bad, bad) if bad else None
        return not bad

    def loaded(app, count):
        deadline = time.monotonic() + 30
        while time.monotonic() < deadline and "loaded=%d" % count not in app.send("MUSIC LOADED"):
            time.sleep(0.25)

    takes = [0]

    def render(app, seconds=2):
        """The song as the desk's own RENDER makes it: its sound, and what it said."""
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

    def level(pcm, hz):
        return db(band_level(pcm, hz)) if len(pcm) else -180.0

    with Deckboy(args, prefix="deckboy-tracker-mix-") as app:
        print("check: the tracker's mixer")
        print()
        media = os.path.join(app.root, "media")
        os.makedirs(media, exist_ok=True)
        # A low tone and a high one, a tenth of a second each, on a channel each.
        for name, hz in (("low", 440), ("high", 5000)):
            path = os.path.join(media, name + ".wav")
            subprocess.run([ffmpeg, "-nostdin", "-v", "error", "-y", "-f", "lavfi", "-i",
                            "aevalsrc='0.4*sin(2*PI*%d*t)':s=48000:d=0.1" % hz, "-c:a", "pcm_s16le", path], check=True)
        send(app, "TRACKER MODE MUSIC", "MUSIC NEW", "MUSIC CHANNELS 2", "MUSIC BPM 125",
             "MUSIC INST ADD %s" % os.path.join(media, "low.wav"), "MUSIC INST ADD %s" % os.path.join(media, "high.wav"))
        loaded(app, 2)
        # At a quarter of full volume, clear of the limiter on the way out: it
        # would turn one channel up as the other goes down.
        send(app, *["MUSIC CELL 00 %02X %d C-4 %02X 10 ..." % (r, ch, ch) for r in range(0, 64, 8) for ch in (1, 2)])

        plain, said = render(app)
        low0, high0 = level(plain, 440), level(plain, 5000)
        note("1 the song renders with no mix", low0 > -40 and high0 > -40, "%.1f and %.1f dB, %s" % (low0, high0, said))

        send(app, "MUSIC GAIN 1 -12")
        pcm, _ = render(app)
        note("2 a fader 12 dB down moves its own channel", abs(low0 - level(pcm, 440) - 12) < 0.5, "%.1f -> %.1f" % (low0, level(pcm, 440)))
        note("2 and not the other", abs(high0 - level(pcm, 5000)) < 0.3, "%.1f -> %.1f" % (high0, level(pcm, 5000)))
        send(app, "MUSIC GAIN 1 0")

        send(app, "MUSIC FX 1 ADD plugin", "MUSIC FX 1 1 PLUGIN DeckboyTestDelay", "MUSIC FX 1 1 100 25 0 0 0")
        time.sleep(0.5)
        strip = app.send("MUSIC FX 1")
        note("3 the plugin runs on the channel", "state=running" in strip and "latency=2400" in strip, strip)
        pcm, _ = render(app)
        note("3 at a quarter level its channel is 12 dB down", abs(low0 - level(pcm, 440) - 12.04) < 0.5, "%.1f -> %.1f" % (low0, level(pcm, 440)))
        note("3 and the other is as it was", abs(high0 - level(pcm, 5000)) < 0.3, "%.1f -> %.1f" % (high0, level(pcm, 5000)))
        starts = []
        for take in (plain, pcm):
            starts.append(next((i for i, v in enumerate(take) if abs(v) > 0.003), -1) * 1000.0 / RATE)
        note("3 the note still starts when it did", abs(starts[0] - starts[1]) < 3.0, "%.1f and %.1f ms" % tuple(starts))

        send(app, "MUSIC FX 1 1 100 25 0 0 100")
        time.sleep(0.5)
        strip = app.send("MUSIC FX 1")
        note("3 its look-ahead turned up, it is known to be later", "latency=4800" in strip, strip)
        pcm, _ = render(app)
        ahead = next((i for i, v in enumerate(pcm) if abs(v) > 0.003), -1) * 1000.0 / RATE
        note("3 and the note still starts when it did", abs(starts[0] - ahead) < 3.0, "%.1f and %.1f ms" % (starts[0], ahead))
        send(app, "MUSIC FX 1 1 100 25 0 0 0")

        # 6 before the rest: a knob of the plugin's own, saved and brought back.
        saved = app.saved_show()
        note("6 the show keeps the mix", "=== MIX ===" in saved.replace("\\n", "\n") or "MIX ===" in saved, saved.count("MIX"))

        send(app, "MUSIC FX 1 CLEAR")
        pcm, _ = render(app)
        note("1 the mix taken off, it is the same sound again", len(pcm) == len(plain) and pcm == plain, "%d and %d samples" % (len(plain), len(pcm)))

        send(app, "MUSIC SENDS ADD Echo", "MUSIC FX S1 ADD delay 100", "MUSIC SEND 1 1 40")
        pcm, _ = render(app)
        # The notes are every 0.96 s and 0.1 s long: between them there is only what the send holds.
        quiet = lambda take: max((abs(v) for v in take[int(0.3 * RATE):int(0.9 * RATE)]), default=0.0)
        note("4 the send's echo sounds between the notes", quiet(plain) < 1e-3 and quiet(pcm) > 0.005, "%.4f -> %.4f" % (quiet(plain), quiet(pcm)))
        send(app, "MUSIC SENDS DEL 1")

        send(app, "MUSIC FX MASTER ADD lpf 100", "MUSIC FX MASTER 1 100 20 0 0 0")
        pcm, _ = render(app)
        note("5 the master's low pass takes the top off", high0 - level(pcm, 5000) > 18, "%.1f -> %.1f" % (high0, level(pcm, 5000)))
        note("5 and leaves the low", low0 - level(pcm, 440) < 9, "%.1f -> %.1f" % (low0, level(pcm, 440)))
        send(app, "MUSIC FX MASTER CLEAR")

        # 7: a plugin that reads through a null pointer inside its own process().
        send(app, "MUSIC FX 1 ADD plugin", "MUSIC FX 1 1 PLUGIN DeckboyTestDelay", "MUSIC FX 1 1 100 100 100 0 0")
        pcm, said = render(app)
        note("7 a plugin that crashes in RENDER is named", "Deckboy Test Delay" in said, said)
        note("7 and the song is all there", abs(high0 - level(pcm, 5000)) < 0.5, "%.1f -> %.1f" % (high0, level(pcm, 5000)))
        send(app, "MUSIC PLAY SONG")
        time.sleep(2.0)
        strip, status = app.send("MUSIC FX 1"), app.send("MUSIC")
        note("7 live, it is switched off as crashed", "state=crashed" in strip, strip)
        note("7 and the song plays on", "state=song" in status, status)
        send(app, "MUSIC FX 1 1 100 100 0 0 0", "MUSIC FX 1 1 BYPASS OFF")
        time.sleep(1.0)
        strip = app.send("MUSIC FX 1")
        note("7 turned on again with its knob put right, it runs", "state=running" in strip, strip)
        send(app, "MUSIC STOP")

        other = Deckboy(args, prefix="deckboy-tracker-mix-back-", extra_args=["--allow-multi-instance"], port=args.port + 1)
        with open(other.show, "w", encoding="utf-8") as f:
            f.write(saved)
        with other as back:
            loaded(back, 2)
            time.sleep(1.0)
            strip = back.send("MUSIC FX 1")
            note("6 opened again, the plugin is where it was set", "state=running" in strip and "a=25" in strip, strip)
            pcm, _ = render(back)
            note("6 and sounds the same", abs(low0 - level(pcm, 440) - 12.04) < 0.5, "%.1f -> %.1f" % (low0, level(pcm, 440)))

        away = Deckboy(args, prefix="deckboy-tracker-mix-away-", extra_args=["--allow-multi-instance"], port=args.port + 2)
        with open(away.show, "w", encoding="utf-8") as f:
            f.write(saved.replace("DeckboyTestDelay", "NotOnThisMachine"))
        with away as gone:
            loaded(gone, 2)
            time.sleep(1.0)
            strip = gone.send("MUSIC FX 1")
            note("7 a plugin that is not here is named", "NotOnThisMachine" in strip and "state=missing" in strip, strip)
            pcm, said = render(gone)
            note("7 the render says it went without it", "NotOnThisMachine" in said, said)
            note("7 and the song plays without it", abs(low0 - level(pcm, 440)) < 0.5, "%.1f -> %.1f" % (low0, level(pcm, 440)))
        if fails:
            app.log_excerpt(r"music|tracker|audio|sound|plugin", lines=30)
    return finish("the tracker's mixer", fails, notes)


if __name__ == "__main__":
    sys.exit(main())
