#!/usr/bin/env python3
"""A plugin that takes its time to open, or never does, and the desk goes on.

Real ones take seconds, and one was seen to wait for minutes on a window of its
own. Deckboy's test plugins open as slowly as this asks them to: the delay in
three seconds, the synth in a third of one (tools/test_vst3).

  1. RENDER answers at once and waits on a thread of its own; one that does not
     open in time is left out, said by name, and the file is made.
  2. What is set while a plugin opens is what it has once it is open: the knobs
     on the panel, a control by its name, an instrument's. In RENDER too.
  3. Another plugin chosen for the slot meanwhile is the one that stays.
  4. A new song meanwhile gets nothing of the last one's.
  5. The slot says which plugin it is waiting for, and that it is loading; an
     effect chosen as an instrument is taken back when it has opened. A cue's
     own chain does the same.
"""

import math
import os
import re
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from deckboy_harness import Deckboy, find_ffmpeg, finish, parse_args  # noqa: E402

RATE = 48000
OPENS = 3.0


def main():
    args = parse_args(__doc__, 5881)
    vst3 = os.environ.get("TRACKER_FX_VST3") or os.path.join(os.path.dirname(args.exe), "test-vst3")
    if not os.path.isdir(vst3):
        print("no test plugins in %s: build the targets DeckboyTestDelay and DeckboyTestSynth" % vst3)
        return 1
    ffmpeg = find_ffmpeg(args.exe, args.ffmpeg)
    if not ffmpeg:
        print("no ffmpeg: this check needs one to hear what RENDER wrote")
        return 1
    fails = []
    os.environ["DECKBOY_VST3_PATH"] = vst3
    os.environ["DECKBOY_TEST_DELAY_OPENS_MS"] = str(int(OPENS * 1000))
    os.environ["DECKBOY_TEST_SYNTH_OPENS_MS"] = "300"
    # Longer than the delay takes, but not than two of them, one after the other.
    os.environ["DECKBOY_RENDER_PLUGIN_WAIT_S"] = "8"

    def note(name, ok, info=""):
        print("  %-68s %s" % (name, "ok" if ok else "FAIL  " + str(info)[:240]), flush=True)
        if not ok:
            fails.append("%s -- %s" % (name, str(info)[:240]))

    def send(app, *words):
        bad = [(w, r) for w, r in ((w, app.send(w)) for w in words) if not r.startswith("OK")]
        if bad:
            note("the desk takes: " + bad[0][0], False, bad[0][1])

    def until(app, words, wanted, seconds):
        end = time.monotonic() + seconds
        said = app.send(words)
        while wanted not in said and time.monotonic() < end:
            time.sleep(0.1)
            said = app.send(words)
        return said

    def knobs(said):
        found = re.search(r"a=(\d+) b=(\d+) c=(\d+) d=(\d+)", said)
        return tuple(int(v) for v in found.groups()) if found else ()

    def render(app, path):
        """How long the desk took to answer, its longest silence while the file
        was made, what it said at the end, and how loud 440 Hz is in it."""
        began = time.monotonic()
        reply = app.send("MUSIC RENDER %s 1 180x320" % path)
        answered = longest = time.monotonic() - began
        said = reply
        while reply.startswith("OK") and time.monotonic() - began < 60:
            asked = time.monotonic()
            said = app.send("MUSIC")
            longest = max(longest, time.monotonic() - asked)
            if 'render="rendering' not in said:
                break
            time.sleep(0.05)
        raw = subprocess.run([ffmpeg, "-nostdin", "-v", "error", "-i", path, "-ac", "1", "-ar", str(RATE), "-f", "s16le", "-"],
                             capture_output=True).stdout
        import array
        pcm = array.array("h", raw[:len(raw) // 2 * 2])[RATE // 5:RATE // 2]
        re_, im = 0.0, 0.0
        for i, v in enumerate(pcm):
            re_ += v * math.cos(2 * math.pi * 440 * i / RATE)
            im += v * math.sin(2 * math.pi * 440 * i / RATE)
        loud = 20 * math.log10(max(1e-6, 2 * math.hypot(re_, im) / max(1, len(pcm)) / 32768.0))
        found = re.search(r'render="([^"]*)"', said)
        return answered, longest, found.group(1) if found else said, loud

    def song(app, tone):
        send(app, "MUSIC NEW", "MUSIC CHANNELS 2", "MUSIC BPM 125", "MUSIC INST ADD %s" % tone)
        until(app, "MUSIC LOADED", "loaded=1", 20)
        send(app, "MUSIC INST 1 SET hit=0.000", "MUSIC CELL 00 00 1 C-4 01 20 ...")

    with tempfile.TemporaryDirectory(prefix="deckboy-slow-plugins-") as scratch, Deckboy(args, prefix="deckboy-slow-") as app:
        print("check: plugins that are slow to open")
        print()
        tone = os.path.join(scratch, "tone.wav")
        subprocess.run([ffmpeg, "-nostdin", "-v", "error", "-y", "-f", "lavfi", "-i", "aevalsrc='0.3*sin(2*PI*440*t)':s=48000:d=1",
                        "-c:a", "pcm_s16le", tone], check=True)
        send(app, "TRACKER MODE MUSIC")
        song(app, tone)
        plain = render(app, os.path.join(scratch, "plain.mp4"))[3]
        note("the song alone can be heard in its file", plain > -40, "%.1f dB" % plain)

        send(app, "MUSIC FX 1 ADD plugin 100", "MUSIC FX 1 1 PLUGIN DeckboyTestDelay")
        said = app.send("MUSIC FX 1")
        note("5 the slot names its plugin and says it is loading", "TestDelay" in said and "state=loading" in said, said)
        send(app, "MUSIC FX 1 1 PARAM Level 25")
        answered, longest, result, loud = render(app, os.path.join(scratch, "opening.mp4"))
        note("1 RENDER answers while its plugins open", answered < 1.0, "%.1f s" % answered)
        note("1 and the desk never stops for them", longest < 1.0, "%.1f s" % longest)
        note("1 the file has them", result.startswith("rendered") and "without" not in result, result)
        note("2 a control set by name while it opens is in the file", abs(plain - loud - 12.04) < 1.0, "%.1f -> %.1f dB" % (plain, loud))
        said = until(app, "MUSIC FX 1", "state=running", 10)
        note("2 and on the slot", knobs(said) == (25, 0, 0, 0), said)

        send(app, "MUSIC FX 1 CLEAR", "MUSIC FX 1 ADD plugin 100", "MUSIC FX 1 1 PLUGIN DeckboyTestDelay", "MUSIC FX 1 1 100 40")
        said = until(app, "MUSIC FX 1", "state=running", 10)
        note("2 a knob set while it opens stays, the others are the plugin's", knobs(said) == (40, 0, 0, 0), said)

        send(app, "MUSIC FX 2 ADD plugin 100", "MUSIC FX 2 1 PLUGIN DeckboyTestDelay", "MUSIC FX 2 1 PLUGIN DeckboyTestSynth")
        said = until(app, "MUSIC FX 2", "state=running", 3)
        time.sleep(OPENS + 1.0)
        later = app.send("MUSIC FX 2")
        note("3 the plugin chosen last is the one that stays", "Test Synth" in said and "Test Synth" in later, said + " | " + later)

        send(app, "MUSIC FX 1 CLEAR", "MUSIC FX 1 ADD plugin 100", "MUSIC FX 1 1 PLUGIN DeckboyTestDelay", "MUSIC FX 1 1 PARAM Level 25",
             "MUSIC NEW", "MUSIC FX 1 ADD plugin 100")
        time.sleep(OPENS + 1.0)
        said = app.send("MUSIC FX 1")
        note("4 a new song gets nothing of the last one's", 'plugin="none"' in said and "state=empty" in said, said)

        song(app, tone)
        said = app.send("MUSIC INST ADD PLUGIN DeckboyTestSynth")
        note("5 an instrument is there while its plugin opens", "instrument 02" in said and "state=loading" in said, said)
        send(app, "MUSIC INST 02 PARAM Level 30")
        until(app, "MUSIC INST 02 PLUGIN", "state=running", 5)
        said = until(app, "MUSIC INST 02 PARAMS", "Level=30", 2)
        note("2 its control set meanwhile is set", "1:Level=30" in said, said)
        app.send("MUSIC INST ADD PLUGIN DeckboyTestDelay")
        time.sleep(OPENS + 1.0)
        said = app.send("MUSIC INST 03 PLUGIN")
        note("5 an effect is taken back out of the instruments", said.startswith("ERR") and "no such instrument" in said, said)
        said = app.send("MUSIC INST ADD PLUGIN DeckboyTestDelay")
        note("5 and refused the next time", said.startswith("ERR") and "effect" in said, said)

        # A cue's own chain, and another cue selected before it has opened.
        send(app, "DECK 1", "PATTERN ADD tracker", "PATTERN ADD tracker", "SELECT 1", "AUDIOFX ADD plugin 100")
        send(app, "AUDIOFX 1 PLUGIN DeckboyTestDelay", "AUDIOFX 1 100 35")
        said = app.send("AUDIOFX")
        note("5 a cue's slot says that it is loading", "TestDelay: loading" in said, said)
        send(app, "SELECT 2")
        time.sleep(OPENS + 1.0)
        other = app.send("AUDIOFX")
        send(app, "SELECT 1")
        said = app.send("AUDIOFX")
        note("2 its knobs: the one set, and the plugin's own", knobs(said) == (35, 0, 0, 0) and "loading" not in said, said)
        note("4 the cue selected meanwhile has nothing of it", "plugin" not in other, other)
        if fails:
            app.log_excerpt(r"music|tracker|plugin", lines=30)

    # 1, one that never opens: nothing waits for it longer than it is told to.
    os.environ["DECKBOY_TEST_DELAY_OPENS_MS"] = "600000"
    os.environ["DECKBOY_RENDER_PLUGIN_WAIT_S"] = "2"
    with tempfile.TemporaryDirectory(prefix="deckboy-slow-plugins-") as scratch, Deckboy(args, prefix="deckboy-never-") as app:
        tone = os.path.join(scratch, "tone.wav")
        subprocess.run([ffmpeg, "-nostdin", "-v", "error", "-y", "-f", "lavfi", "-i", "aevalsrc='0.3*sin(2*PI*440*t)':s=48000:d=1",
                        "-c:a", "pcm_s16le", tone], check=True)
        send(app, "TRACKER MODE MUSIC")
        song(app, tone)
        send(app, "MUSIC FX 1 ADD plugin 100", "MUSIC FX 1 1 PLUGIN DeckboyTestDelay", "MUSIC FX 2 ADD plugin 100", "MUSIC FX 2 1 PLUGIN DeckboyTestSynth")
        said = until(app, "MUSIC FX 2", "state=running", 5)
        note("1 one that never opens keeps no other from opening", "state=running" in said, said)
        answered, longest, result, loud = render(app, os.path.join(scratch, "never.mp4"))
        note("1 and RENDER goes on without it, and says so", result.startswith("rendered") and "without DeckboyTestDelay" in result, result)
        note("1 with the song all there", abs(plain - loud) < 1.0, "%.1f and %.1f dB" % (plain, loud))
        note("1 and the desk never stopped", longest < 1.0, "%.1f s" % longest)
        note("5 its slot still says that it is loading", "state=loading" in app.send("MUSIC FX 1"), app.send("MUSIC FX 1"))
    return finish("plugins that are slow to open", fails, [])


if __name__ == "__main__":
    sys.exit(main())
