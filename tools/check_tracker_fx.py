#!/usr/bin/env python3
"""A Tracker cue's AUDIO FX, heard on air: Deckboy's own effects, and a VST3.

WHY THIS EXISTS. Big Tex asked on 2026-12-22 for the tracker to work with VSTs.
The inspector already offered an AUDIO FX chain on a cue carrying the Tracker
source and `AUDIOFX` answered OK to it, while the function that queues the song
never ran the chain: a plugin put there was drawn, loaded and not heard. So
this measures the programme, never the reply:

  1. With no effects the song is on the programme (the baseline).
  2. A plugin at a quarter level makes it 12 dB quieter, and bypassing the
     plugin brings it back.
  3. A low pass takes the top off it.
  4. A plugin that holds the sound back (the test plugin: 50 ms) does not pull
     picture and sound apart: the flash in the clip and its beep stay as far
     apart on the programme as they were without it.
  5. A plugin this machine does not have is named, and the song still plays.

The plugins are Deckboy's own test ones (tools/test_vst3), built beside the
app. Their folder is <build>/test-vst3 unless --vst3 says otherwise.

    python3 tools/check_tracker_fx.py --exe build/Deckboy
"""

import array
import math
import os
import re
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from deckboy_harness import Deckboy, find_ffmpeg, finish, parse_args  # noqa: E402

RATE = 48000


def sound_of(ffmpeg, path):
    """The recording's sound, mono, as floats."""
    raw = subprocess.run([ffmpeg, "-nostdin", "-v", "error", "-i", path, "-vn", "-ac", "1", "-ar", str(RATE),
                          "-f", "f32le", "-"], capture_output=True).stdout
    pcm = array.array("f")
    pcm.frombytes(raw[:len(raw) // 4 * 4])
    return pcm


def light_of(ffmpeg, path, fps=60):
    """The recording's mean brightness, `fps` times a second, 0-255."""
    raw = subprocess.run([ffmpeg, "-nostdin", "-v", "error", "-i", path, "-an", "-vf",
                          "fps=%d,scale=16:16:flags=area,format=gray" % fps, "-f", "rawvideo", "-"],
                         capture_output=True).stdout
    return [sum(raw[i:i + 256]) / 256.0 for i in range(0, len(raw) - 255, 256)]


def db(x):
    return 20.0 * math.log10(x) if x > 1e-9 else -180.0


def band_level(pcm, hz):
    """How much of one frequency there is, by Goertzel over tenths of a
    second, the loudest tenth: a song has rests."""
    n = RATE // 10
    k = 2.0 * math.cos(2.0 * math.pi * hz / RATE)
    best = 0.0
    for at in range(0, len(pcm) - n, n):
        s1 = s2 = 0.0
        for v in pcm[at:at + n]:
            s0 = v + k * s1 - s2
            s2, s1 = s1, s0
        best = max(best, s1 * s1 + s2 * s2 - k * s1 * s2)
    return math.sqrt(best) * 2.0 / n


def rises(values, threshold, per_second, gap=0.4):
    """When the signal climbs past the threshold, in seconds."""
    out, last = [], -10.0
    for i, v in enumerate(values):
        if abs(v) > threshold:
            t = i / per_second
            if t - last > gap:
                out.append(t)
            last = t
    return out


def flash_to_beep(ffmpeg, path):
    """Median of (beep - flash) in ms over the recording's beats."""
    light = light_of(ffmpeg, path)
    sound = sound_of(ffmpeg, path)
    if not light or not len(sound):
        return None, 0
    lo, hi = min(light), max(light)
    peak = max(abs(v) for v in sound)
    if hi - lo < 10 or peak < 1e-4:
        return None, 0
    flashes = rises([v - lo for v in light], (hi - lo) * 0.5, 60)
    beeps = rises(sound, peak * 0.3, RATE)
    gaps = []
    for f in flashes:
        near = [b - f for b in beeps if abs(b - f) < 0.35]
        if near:
            gaps.append(min(near, key=abs) * 1000.0)
    gaps.sort()
    return (gaps[len(gaps) // 2] if gaps else None), len(gaps)


def main():
    args = parse_args(__doc__, 5791)
    vst3 = os.environ.get("TRACKER_FX_VST3") or os.path.join(os.path.dirname(args.exe), "test-vst3")
    fails, notes = [], []

    def note(name, ok, info=""):
        print("  %-66s %s" % (name, "ok" if ok else "FAIL  " + str(info)[:240]), flush=True)
        if not ok:
            fails.append("%s -- %s" % (name, str(info)[:240]))

    ffmpeg = find_ffmpeg(args.exe, args.ffmpeg)
    if not ffmpeg:
        print("no ffmpeg: this check needs one to make its clip and read the programme back")
        return 1
    if not os.path.isdir(vst3) or not os.listdir(vst3):
        print("no test plugins in %s: build the targets DeckboyTestDelay and DeckboyTestSynth" % vst3)
        return 1
    os.environ["DECKBOY_VST3_PATH"] = vst3
    # A device of SDL's own, so the playlist has a clock on a runner with no
    # sound card. What is measured is the recording, never the device.
    os.environ.setdefault("SDL_AUDIO_DRIVER", "dummy")

    with Deckboy(args, prefix="deckboy-tracker-fx-") as app:
        print("check: a Tracker cue's audio effects, on the programme")
        print()
        media = os.path.join(app.root, "media")
        os.makedirs(media, exist_ok=True)
        # One second: black and silent, then at half a second white with a
        # 440 Hz and a 6 kHz tone together, for a tenth of a second.
        clip = os.path.join(media, "flash.mov")
        subprocess.run([ffmpeg, "-nostdin", "-v", "error", "-y",
                        "-f", "lavfi", "-i", "color=black:s=360x640:r=60:d=1",
                        "-f", "lavfi", "-i",
                        "aevalsrc='between(t,0.5,0.6)*(0.4*sin(2*PI*440*t)+0.3*sin(2*PI*6000*t))':s=48000:d=1",
                        "-vf", "drawbox=c=white:t=fill:enable='between(t,0.4999,0.5999)'",
                        "-c:v", "libx264", "-qp", "0", "-pix_fmt", "yuv444p", "-c:a", "pcm_s16le", clip], check=True)
        app.send("TRACKER MODE MUSIC")
        app.send("MUSIC NEW")
        app.send("MUSIC CHANNELS 1")
        app.send("MUSIC BPM 125")
        reply = app.send("MUSIC INST ADD %s" % clip)
        note("the clip is an instrument", reply.startswith("OK"), reply)
        deadline = time.monotonic() + 30
        while time.monotonic() < deadline and "loaded=1" not in app.send("MUSIC LOADED"):
            time.sleep(0.25)
        reply = app.send("MUSIC INST 1 SET hit=0.500")
        note("its hit is the flash", reply.startswith("OK"), reply)
        bad = [r for r in range(0, 64, 8) if not app.send("MUSIC CELL 00 %02X 1 C-4 01 40 ..." % r).startswith("OK")]
        note("a note every 8 rows (0.96 s)", not bad, bad)
        app.send("MUSIC SHAPE FILL")

        app.send("DECK 1")
        app.send("PATTERN ADD tracker")
        app.send("SELECT 1")
        app.send("TAKE")
        app.send("OUTPUT SELECT 1")
        app.send("OUTPUT ON")
        app.send("MASTERVOL 80")
        time.sleep(2.0)
        flags = re.search(r"deckseen=(\d+)", app.send("MUSIC"))
        note("the playlist has a sound device", bool(flags) and int(flags.group(1)) & 2, flags and flags.group(0))

        def take(seconds=5.5):
            path = app.record(seconds)
            return path, (sound_of(ffmpeg, path) if path else [])

        plain, pcm = take()
        low0, top0 = db(band_level(pcm, 440)), db(band_level(pcm, 6000))
        note("1 the song is on the programme with no effects", low0 > -40, "440 Hz at %.1f dB" % low0)
        gap0, beats0 = flash_to_beep(ffmpeg, plain) if plain else (None, 0)
        note("  its flashes and beeps are paired", gap0 is not None and beats0 >= 3, "%s over %d" % (gap0, beats0))

        reply = app.send("AUDIOFX ADD plugin 100")
        note("AUDIOFX ADD plugin is taken by a Tracker cue", reply.startswith("OK"), reply)
        reply = app.send("AUDIOFX 1 PLUGIN DeckboyTestDelay")
        note("the test plugin goes in the slot", reply.startswith("OK"), reply)
        app.send("AUDIOFX 1 100 25 0 0 0")
        time.sleep(1.0)
        delayed, pcm = take()
        low = db(band_level(pcm, 440))
        note("2 at a quarter level the song is 12 dB down", abs((low0 - low) - 12.04) < 1.0, "%.1f -> %.1f dB" % (low0, low))
        gap1, beats1 = flash_to_beep(ffmpeg, delayed) if delayed else (None, 0)
        moved = None if gap0 is None or gap1 is None else gap1 - gap0
        note("4 a plugin 50 ms late leaves flash and beep together", moved is not None and beats1 >= 3 and abs(moved) < 25.0,
             "beep - flash %s ms -> %s ms over %d" % (gap0, gap1, beats1))
        notes.append("beep - flash: %s ms without the plugin, %s ms with it" % (
            "%.1f" % gap0 if gap0 is not None else "?", "%.1f" % gap1 if gap1 is not None else "?"))
        app.send("AUDIOFX 1 BYPASS ON")
        time.sleep(1.0)
        _, pcm = take()
        low = db(band_level(pcm, 440))
        note("2 bypassed, it is back where it was", abs(low0 - low) < 1.0, "%.1f -> %.1f dB" % (low0, low))

        app.send("AUDIOFX CLEAR")
        app.send("AUDIOFX ADD lpf 100")
        app.send("AUDIOFX 1 100 20 0 0 0")
        time.sleep(1.0)
        _, pcm = take()
        low, top = db(band_level(pcm, 440)), db(band_level(pcm, 6000))
        note("3 a low pass takes the 6 kHz off and leaves the 440 Hz", top0 - top > 20 and low0 - low < 9,
             "440 %.1f -> %.1f, 6k %.1f -> %.1f dB" % (low0, low, top0, top))
        app.send("AUDIOFX CLEAR")

        # 5: the show opened on a machine without the plugin.
        app.send("AUDIOFX ADD plugin 100")
        app.send("AUDIOFX 1 PLUGIN DeckboyTestDelay")
        time.sleep(0.5)
        saved = app.saved_show()
        note("the show keeps the plugin", "DeckboyTestDelay" in saved)
        app.send("STOP")
        # The same show on a desk of its own, where that plugin is not.
        other = Deckboy(args, prefix="deckboy-tracker-fx-away-", port=args.port + 1)
        with open(other.show, "w", encoding="utf-8") as f:
            f.write(saved.replace("DeckboyTestDelay", "NotOnThisMachine"))
        with other as away:
            away.send("SELECT 1")
            away.send("TAKE")
            away.send("OUTPUT SELECT 1")
            away.send("OUTPUT ON")
            away.send("MASTERVOL 80")
            time.sleep(3.0)
            chain = away.send("AUDIOFX")
            note("5 the missing plugin is named in its slot", "NotOnThisMachine" in chain and "not installed" in chain,
                 chain)
            path = away.record(5.5)
            low = db(band_level(sound_of(ffmpeg, path), 440)) if path else -180.0
            note("5 and the song still plays", abs(low0 - low) < 1.5, "%.1f -> %.1f dB" % (low0, low))
            if fails:
                away.log_excerpt(r"music|tracker|audio|sound|plugin", lines=20)
        if fails:
            app.log_excerpt(r"music|tracker|audio|sound|plugin", lines=30)
    return finish("tracker cue effects", fails, notes)


if __name__ == "__main__":
    sys.exit(main())
