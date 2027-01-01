#!/usr/bin/env python3
"""One show that uses everything, saved and opened again, line for line.

Each feature's own check saves its own settings. This one puts them in the same
show (tempo, end action goto, deck EQ, two turntables, a scoreboard, VJ sound,
Sutekh, Neon Drift, Swirl, output scopes, and a tracker song with sends, pan,
gains, effects, picture effects, a knob and a mute), saves it, opens it in a
fresh Deckboy and saves it again: the two files must be the same.

Then the check before doors: with the song's clip, the scoreboard's file and the
turntable's picture gone, CHECK has to name each of them.

    python3 tools/check_whole_show.py [--exe PATH]
"""
import os
import shutil
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import deckboy_harness

COMMANDS = """SELECT LAST
TEMPO SET 127.5
LIVEUPSCALE ON
ENDACTION GOTO 2
AUDIOFX ADD delay
FX ADD glow 0.5
DECKEQ LOW -3
DECKEQ HIGH KILL
TURNTABLE ON
TURNTABLE PRESSING cherry
TURNTABLE LABEL target
LOWERTHIRD
LOWERTEXT {{Home Score}} - {{Away Score}}
VJ ON
VJ SOUND CUT
VJ BPM 131.25
PATTERN ADD sutekh
SELECT LAST
SUTEKH LFO 11 glow ON
SUTEKH SET 11 glow 70
PATTERN ADD neondrift
SELECT LAST
NEONDRIFT VIEW 360
NEONDRIFT PALETTE 3
PATTERN ADD swirl
SELECT LAST
SWIRL MODE 3
OUTPUT ON
OUTPUT SCOPES WAVEFORM
DECK 2
TONECUE
SELECT LAST
DECKEQ MID 4
TURNTABLE 2 ON
MUSIC DEMO
MUSIC SENDS ADD Echo
MUSIC SEND 1 1 20
MUSIC PAN 2 -30
MUSIC GAIN 3 -7.5
MUSIC FX 1 ADD delay 40
MUSIC FX MASTER ADD comp 50
MUSIC PIC 2 ADD kaleidoscope 60
MUSIC PIC 2 1 LFO A ON
MUSIC KNOB 1 J fx1.amount
MUSIC BPM 140
MUSIC MUTE 4
OUTPUTS ADD FRONT CH 1-2
OUTPUTS ADD REAR CH 3-4
PATCH 1 FRONT 0
PATCH 1 REAR -3
DECK 1
SELECT 1
SPEAKER ROOM 20 12
OBJECT AT -40 60
OBJECT SPREAD 30""".splitlines()

# Outputs come back off when a show opens, on purpose.
EXPECTED = ("output_target\t",)


def main():
    args = deckboy_harness.parse_args(__doc__.splitlines()[0], 5665)
    failures = []

    def check(name, ok, why=""):
        print(("ok   " if ok else "FAIL ") + name + ("" if ok else ": " + str(why)), flush=True)
        if not ok:
            failures.append(name)

    work = deckboy_harness.Deckboy(args, "deckboy-whole-show-")
    media = tempfile.mkdtemp(prefix="deckboy-whole-show-media-")   # outlives the first desk
    clip = os.path.join(media, "clip.mov")
    ffmpeg = deckboy_harness.find_ffmpeg(args.exe, args.ffmpeg)
    subprocess.run([ffmpeg, "-v", "error", "-y", "-f", "lavfi", "-i", "testsrc=s=320x180:r=25:d=2", "-f", "lavfi",
                    "-i", "sine=f=440:d=2", "-ac", "2", "-c:v", "mjpeg", "-c:a", "pcm_s16le", "-shortest", clip], check=True)
    scores = os.path.join(media, "scores.json")
    with open(scores, "w", encoding="utf-8") as f:
        f.write('{"Home Score": 3, "Away Score": 2}')
    picture = os.path.join(media, "label.png")
    subprocess.run([ffmpeg, "-v", "error", "-y", "-f", "lavfi", "-i", "color=c=red:s=64x64:d=0.1", "-frames:v", "1", picture], check=True)
    with work as db:
        refused = []

        def send(line):
            reply = db.send(line)
            if not reply.startswith("OK"):
                refused.append(line + " -> " + reply[:120])
        send("DECKADD")
        send("DECK 1")
        drop = os.path.join(work.root, "drop.txt")
        with open(drop, "w", encoding="utf-8") as f:
            f.write(clip + "\n")
        send("DROPTEST " + drop)
        time.sleep(1.5)
        for line in COMMANDS:
            send(line)
        send("SCOREFEED FILE " + scores)
        send("TURNTABLE 1 LABELPICTURE " + picture)
        check("every feature takes its settings", not refused, "; ".join(refused[:6]))
        time.sleep(1.0)
        first = db.saved_show(8)
        check("nothing is broken in it", "nothing broken" in db.send("CHECK"), db.send("CHECK"))
        # One Deckboy at a time on a computer: the second opens when this one is
        # closed, which clears its folder.
        again = deckboy_harness.Deckboy(args, "deckboy-whole-show-2-", port=args.port + 1)
        shutil.copytree(os.path.dirname(db.show), os.path.dirname(again.show), dirs_exist_ok=True)

    with again as two:
        time.sleep(1.5)
        second = two.saved_show(8)
        a, b = first.splitlines(), second.splitlines()
        differ = [(x, y) for x, y in zip(a, b) if x != y and not x.startswith(EXPECTED)]
        check("opened again, it saves the same %d lines" % len(a), len(a) == len(b) and not differ,
              "%d and %d lines; first: %r" % (len(a), len(b), [(x[:160], y[:160]) for x, y in differ[:2]]))

        # The night before: things have been moved off this computer.
        os.remove(scores)
        os.remove(picture)
        gone = 0
        for folder, _, files in os.walk(os.path.dirname(again.show)):
            for name in files:
                if name == "kick.mp4":
                    os.remove(os.path.join(folder, name))
                    gone += 1
        check("the song brought its clips along", gone > 0, "no kick.mp4 beside the show")
        time.sleep(1.0)
        reply = two.send("CHECK")
        check("CHECK names the instrument whose clip is gone", "song instrument" in reply and "clip is missing" in reply, reply)
        check("CHECK names the scoreboard", "scoreboard feed" in reply, reply)
        check("CHECK names the turntable's picture", "turntable" in reply, reply)
        info = two.send("INFO")
        check("INFO says the scoreboard is quiet", "warn Scoreboard" in info, info[-300:])
    shutil.rmtree(media, ignore_errors=True)
    if failures:
        print("%d failed" % len(failures))
        return 1
    print("ok: a show with everything in it comes back whole")
    return 0


if __name__ == "__main__":
    sys.exit(main())
