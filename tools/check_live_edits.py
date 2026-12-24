"""The live-change sweep: every control acts on a cue that is ALREADY playing.

Safeguard 1 of 3 (James 2026-12-12, "yes build all three"). A cue's AUDIO
switch did nothing to a playing cue from March to December 2026, and an audit
found three more of the same shape the same night: an OUT edit on a looping
clip (F1), any edit to a cue on an output of its own or in a group (F2), and
UNDO of an audio track (F3). Every check before this set a cue up and then
took it; none changed a setting on something already on air, which is what an
operator does all show long.

Each case below checks the state first (so nothing passes because it was
already that way), is applied to a cue that is playing, measured, then put
UNDONE and measured again: every remote show edit makes an undo step
(James 2026-12-13, audit F11; before, most made none and UNDO reached back
to the step before), a fader run of one command is ONE step, and a TAKE is
not an edit:

  picture, on the playlist's own output AND on an output of its own (a lane,
  CUEOUTPUT 2), read by OUTPROBE on the output:
    OUT          a looping two-colour clip (red before 3 s, blue after),
                 playing blue; OUT 2 -> red, without a re-take
    SCALE 0.5    the left edge that showed the clip shows black
    CROPLEFT 50  the left side that showed the clip shows black
    FX invert    the middle, blue, turns yellow

  sound, on the playlist's own engine, read by SCOPES SOUND (it listens to the
  focused playlist's own engine, so a lane's sound is NOT measured here):
    CUEAUDIO OFF     silent
    AUDIOGAIN -20    about 20 dB quieter
    AUDIOTRACK 2     the clip's second track is silent: silent
    SPEED 2          the position moves twice as fast

Usage: python tools/check_live_edits.py [--exe build/windows/Release/Deckboy.exe]
"""

import argparse
import os
import re
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from check_desk_name import free_port  # noqa: E402
from build_example_shows import CUE_FIELDS  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
failures = 0


def check(ok, name, detail=""):
    global failures
    print("  %-60s %s%s" % (name, "ok" if ok else "FAIL", ("  " + str(detail)) if detail else ""), flush=True)
    failures += not ok


def make_clip(path):
    """20 s at 25 fps: red before 3 s, blue after. Sound track 1 is a
    48 kHz stereo tone, track 2 is 44.1 kHz mono silence. A second picture
    stream is small, alpha-bearing and 50 fps, not the cue's picture."""
    subprocess.run([
        "ffmpeg", "-v", "error", "-y",
        "-f", "lavfi", "-i", "color=c=red:s=320x180:r=25:d=3",
        "-f", "lavfi", "-i", "color=c=blue:s=320x180:r=25:d=17",
        "-f", "lavfi", "-i", "sine=frequency=440:sample_rate=48000:duration=20",
        "-f", "lavfi", "-i", "anullsrc=r=44100:cl=mono:d=20",
        "-f", "lavfi", "-i", "color=c=green:s=32x32:r=50:d=20",
        "-filter_complex", "[0:v][1:v]concat=n=2:v=1:a=0[v];[2:a]aformat=channel_layouts=stereo[a1]",
        "-map", "[v]", "-map", "[a1]", "-map", "4:v", "-map", "3:a",
        "-disposition:v:0", "default", "-disposition:v:1", "0",
        # The other sound track is the container's default, not the cue's selection.
        "-disposition:a:0", "0", "-disposition:a:1", "default",
        "-c:v:0", "libx264", "-pix_fmt:v:0", "yuv420p", "-g:v:0", "25",
        "-c:v:1", "qtrle", "-pix_fmt:v:1", "argb", "-c:a", "pcm_s16le", "-t", "20", path],
        check=True)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--exe", default=os.path.join(ROOT, "build", "windows", "Release",
                                                  "Deckboy.exe" if os.name == "nt" else "Deckboy"))
    args = ap.parse_args()
    work = tempfile.mkdtemp(prefix="live-edits-")
    clip = os.path.join(work, "redblue.mov")
    make_clip(clip)
    os.environ["SDL_AUDIO_DRIVER"] = "dummy"
    os.environ["SDL_AUDIODRIVER"] = "dummy"
    os.environ["DECKBOY_HIDE_WINDOWS"] = "1"
    from deckboy_harness import Deckboy
    harness = argparse.Namespace(exe=os.path.abspath(args.exe), port=free_port(), keep=False, ffmpeg="")

    with Deckboy(harness, "deckboy-live-edits-", extra_args=["--import", clip]) as db:
        for _ in range(120):
            if db.send("SELECT 1").strip().startswith("OK"):
                break
            time.sleep(0.25)

        def cmd(text):
            reply = db.send(text).strip()
            if not reply.startswith("OK"):
                print("    (%s -> %s)" % (text, reply[:80]))
            return reply

        def saved_cue_values(names, expected):
            # Metadata is written by the async autosave. Give it the same
            # bounded opportunity to settle as the other live observations.
            deadline = time.monotonic() + 5.0
            actual = ()
            while time.monotonic() < deadline:
                line = next((ln for ln in db.saved_show(settle=0.1).splitlines() if ln.startswith("cue\t")), "")
                fields = line.split("\t")
                try:
                    actual = tuple(float(fields[CUE_FIELDS[name]]) for name in names)
                except (IndexError, ValueError):
                    continue
                if actual == expected:
                    break
            return actual

        def probe(output, x, y):
            reply = db.send("OUTPROBE %d %.2f %.2f" % (output, x, y))
            m = re.search(r"r=([\d.]+) g=([\d.]+) b=([\d.]+)", reply)
            return tuple(float(v) for v in m.groups()) if m else (-1.0, -1.0, -1.0)

        def is_(rgb, name):
            r, g, b = rgb
            return {"red": r > 0.7 and g < 0.3 and b < 0.3,
                    "blue": b > 0.7 and r < 0.3 and g < 0.3,
                    "yellow": r > 0.7 and g > 0.7 and b < 0.3,
                    "black": r < 0.15 and g < 0.15 and b < 0.15}[name]

        def wait_for(output, x, y, name, seconds):
            # The clip loops every 20 s and its first 3 s are red: a wait for
            # blue that lands on a loop's start must outlast them.
            if name == "blue":
                seconds = max(seconds, 4.5)
            end = time.time() + seconds
            rgb = probe(output, x, y)
            while not is_(rgb, name) and time.time() < end:
                time.sleep(0.25)
                rgb = probe(output, x, y)
            return is_(rgb, name), "(%.2f, %.2f, %.2f)" % rgb

        def sound():
            db.send("SCOPES SOUND RESET")
            time.sleep(1.5)
            m = re.search(r"\bM=(-?[\d.]+)", db.send("SCOPES SOUND"))
            return float(m.group(1)) if m else -999.0

        def position():
            m = re.search(r"\bpos=(\d+):(\d+(?:\.\d+)?)", db.send("STATUS"))
            return int(m.group(1)) * 60 + float(m.group(2)) if m else -1.0

        for text in ("MASTERVOL 100", "OUTPUT SELECT 1", "OUTPUT ON", "OUTPUT ADD 1", "OUTPUT ON"):
            cmd(text)
        time.sleep(1.0)

        # ── picture, on the playlist's output (1) and on a lane (output 2)
        # Each case: the state before is checked (nothing passes because the
        # picture was already that way), the change is made while playing and
        # measured, then put back the way an operator would and measured.
        for where, output, route in (("playlist", 1, "CUEOUTPUT ALL"), ("lane", 2, "CUEOUTPUT 2")):
            print("%s (output %d):" % (where, output))
            for text in ("STOP", "SELECT 1", route, "LOOP ON", "OUT 20", "TAKE"):
                cmd(text)
            ok, got = wait_for(output, 0.5, 0.5, "blue", 8.0)
            check(ok, "%s: playing, past 3 s: blue" % where, got)

            cmd("OUT 2")
            ok, got = wait_for(output, 0.5, 0.5, "red", 4.0)
            check(ok, "%s: OUT 2 while playing -> red (the new range)" % where, got)
            cmd("UNDO")
            ok, got = wait_for(output, 0.5, 0.5, "blue", 6.0)
            check(ok, "%s: UNDO -> blue (the range back)" % where, got)

            # The left edge, half way down: inside the 16:9 clip on a 16:9 or
            # a 4:3 output (letterboxed top and bottom), outside it once SCALE
            # 0.5 shrinks it to the middle. The top corner was used first and
            # is in the letterbox on a 4:3 screen -- CI's runners (2026-12-13:
            # "corner shows the clip" FAILED there as (0,0,0), and SCALE's
            # "black" passed without testing anything).
            ok, got = wait_for(output, 0.06, 0.5, "blue", 1.0)
            check(ok, "%s: before SCALE, its left edge shows the clip" % where, got)
            cmd("SCALE 0.5")
            ok, got = wait_for(output, 0.06, 0.5, "black", 3.0)
            check(ok, "%s: SCALE 0.5 while playing -> its left edge black" % where, got)
            cmd("UNDO")
            ok, got = wait_for(output, 0.06, 0.5, "blue", 3.0)
            check(ok, "%s: UNDO -> the left edge shows it again" % where, got)

            # CROPLEFT 50 keeps the right half (8:9) and fits it, centred:
            # it spans x 0.25-0.75 on 16:9, 0.17-0.83 on 4:3 and 0.14-0.86 on
            # a 5:4 screen (xvfb's default, 1280x1024, CI's Linux runners) --
            # where x 0.15, used first, is INSIDE the picture and stayed blue.
            # The left edge is outside it on any screen wider than square.
            ok, got = wait_for(output, 0.06, 0.5, "blue", 1.0)
            check(ok, "%s: before CROP, its left edge shows the clip" % where, got)
            cmd("CROPLEFT 50")
            ok, got = wait_for(output, 0.06, 0.5, "black", 3.0)
            check(ok, "%s: CROPLEFT 50 while playing -> left edge black" % where, got)
            cmd("UNDO")
            ok, got = wait_for(output, 0.06, 0.5, "blue", 3.0)
            check(ok, "%s: UNDO -> the left edge back" % where, got)

            cmd("FX ADD invert")
            ok, got = wait_for(output, 0.5, 0.5, "yellow", 3.0)
            check(ok, "%s: FX ADD invert while playing -> yellow" % where, got)
            cmd("UNDO")
            ok, got = wait_for(output, 0.5, 0.5, "blue", 3.0)
            check(ok, "%s: UNDO -> blue again" % where, got)

        # ── sound, on the playlist's own engine
        print("sound (the playlist's own engine):")
        for text in ("STOP", "SELECT 1", "CUEOUTPUT ALL", "LOOP ON", "OUT 20", "TAKE", "SCOPES SCOPES", "SCOPES BIG sound"):
            cmd(text)
        time.sleep(2.0)
        base = sound()
        check(base > -40, "playing: the tone sounds", "M=%.1f" % base)
        first_fields = ("width", "height", "fps", "sourceHasAlpha", "audioTrack", "audioTrackCount", "audioChannels", "audioSampleRate")
        first_expected = (320, 180, 25, 0, 0, 2, 2, 48000)
        first = saved_cue_values(first_fields, first_expected)
        check(first == first_expected, "probe describes the first picture and audio, not later streams", first)

        # Numeric input must be a whole, finite number. stod accepts NaN and
        # numeric prefixes unless its caller checks both explicitly.
        for bad in ("SPEED nan", "SPEED 2oops", "AUDIOPAN nan", "AUDIOPAN 0.5junk",
                    "AUDIOGAIN inf", "AUDIOMONO nan"):
            reply = db.send(bad).strip()
            check(reply.startswith("ERR"), bad + " is refused", reply[:100])
        level = sound()
        check(abs(level - base) < 3, "refused numbers leave the live sound unchanged", "M=%.1f" % level)

        cmd("CUEAUDIO OFF")
        level = sound()
        check(base > -40 and level < -90, "CUEAUDIO OFF while playing -> silent", "M=%.1f" % level)
        cmd("UNDO")
        level = sound()
        check(abs(level - base) < 3, "UNDO -> it sounds again", "M=%.1f" % level)

        # A fader on a controller: four values in quick succession, ONE undo.
        for gain in ("-5", "-10", "-15", "-20"):
            cmd("AUDIOGAIN " + gain)
            time.sleep(0.15)
        level = sound()
        check(base - level > 15, "AUDIOGAIN to -20 (a fader run) while playing -> about 20 dB down", "M=%.1f" % level)
        cmd("UNDO")
        level = sound()
        check(abs(level - base) < 3, "one UNDO -> the level before the whole run", "M=%.1f" % level)

        # AUDIOTRACK makes an undo step (the inspector's own function), so
        # UNDO is tested here: the audit's F3.
        cmd("AUDIOTRACK 2")
        level = sound()
        check(base > -40 and level < -90, "AUDIOTRACK 2 (silent) while playing -> silent", "M=%.1f" % level)
        audio_fields = ("audioTrack", "audioChannels", "audioSampleRate")
        alternate = saved_cue_values(audio_fields, (1, 1, 44100))
        check(alternate == (1, 1, 44100), "selected track 2 carries its own channels and rate", alternate)
        reply = cmd("UNDO")
        level = sound()
        check(reply.startswith("OK") and abs(level - base) < 3, "UNDO -> track 1 sounds again", "M=%.1f" % level)
        reply = cmd("AUDIOTRACK NEXT")
        alternate = saved_cue_values(audio_fields, (1, 1, 44100))
        check(reply.startswith("OK") and alternate == (1, 1, 44100), "NEXT selects track 2 and its metadata", alternate)
        reply = cmd("AUDIOTRACK 1")
        original = saved_cue_values(audio_fields, (0, 2, 48000))
        check(reply.startswith("OK") and original == (0, 2, 48000), "track 1 restores its own channels and rate", original)

        # From near the start: the 20 s clip loops, and a loop mid-measure
        # reads as the position going back (it did: -16 s).
        cmd("TAKE")
        time.sleep(1.0)
        p0 = position()
        time.sleep(2.0)
        normal = position() - p0
        check(normal > 1.5, "playing at normal speed", "%.1f s in 2 s" % normal)
        cmd("SPEED 2")
        time.sleep(0.5)
        p0 = position()
        time.sleep(2.0)
        fast = position() - p0
        check(fast > normal * 1.6, "SPEED 2 while playing -> twice as fast",
              "%.1f s in 2 s (was %.1f)" % (fast, normal))
        cmd("UNDO")
        cmd("TAKE")   # from near the start again
        time.sleep(0.5)
        p0 = position()
        time.sleep(2.0)
        again = position() - p0
        check(normal * 0.7 < again < normal * 1.3, "UNDO -> normal speed", "%.1f s in 2 s" % again)
        # A take is not an edit: UNDO after one takes back the edit before it
        # (AUDIOGAIN -6 here), and the cue stays taken and playing.
        cmd("AUDIOGAIN -6")
        time.sleep(1.6)
        dipped = sound()
        cmd("TAKE")
        reply = cmd("UNDO")
        level = sound()
        playing = "status=Playing" in db.send("STATUS")
        check(base - dipped > 3.5 and abs(level - base) < 3 and playing,
              "UNDO after a TAKE undoes the edit before it; the take stays",
              "M=%.1f -> %.1f, %s" % (dipped, level, "playing" if playing else "NOT playing"))
        print("  (not measured: a lane's SOUND -- the sound scopes listen to the playlist's own engine)")
    print("\nlive edits: %s" % ("all cases pass" if not failures else "%d FAILED" % failures))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
