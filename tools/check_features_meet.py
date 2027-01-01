#!/usr/bin/env python3
"""The DJ decks, a turntable and a tracker song, in each other's way.

A clip on a turntable against the tracker's song on a second playlist: the
crossfader and the EQ kills are heard on both, a held record is silent, taking
the turntable's playlist away while its record is held leaves a working desk,
Undo brings it back playing, and a new show starts silent.

    python3 tools/check_features_meet.py [--exe PATH]
"""
import json
import os
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import deckboy_harness


def main():
    args = deckboy_harness.parse_args(__doc__.splitlines()[0], 5669)
    failures = []

    def check(name, ok, why=""):
        print(("ok   " if ok else "FAIL ") + name + ("" if ok else ": " + str(why)[:400]), flush=True)
        if not ok:
            failures.append(name)

    db = deckboy_harness.Deckboy(args, "deckboy-meet-")
    clip = os.path.join(db.root, "clip.mov")
    subprocess.run([deckboy_harness.find_ffmpeg(args.exe, args.ffmpeg), "-v", "error", "-y",
                    "-f", "lavfi", "-i", "testsrc2=s=320x180:r=25:d=20", "-f", "lavfi", "-i", "sine=f=440:d=20",
                    "-ac", "2", "-c:v", "mjpeg", "-c:a", "pcm_s16le", "-shortest", clip], check=True)
    drop = os.path.join(db.root, "drop.txt")
    with open(drop, "w", encoding="utf-8") as f:
        f.write(clip + "\n")

    with db:
        def send(*lines):
            reply = ""
            for line in lines:
                reply = db.send(line)
                if not reply.startswith("OK"):
                    check(line, False, reply)
            return reply

        def state():
            return json.loads(db.send("STATUS JSON"))

        def loudest(settle=1.5):
            """The focused playlist's level, over a second."""
            time.sleep(settle)
            most = 0.0
            for _ in range(10):
                most = max(most, state()["audioHeard"]["playlist"]["level"])
                time.sleep(0.1)
            return most

        def turntable_ready():
            end = time.time() + 20
            while time.time() < end and "ready=yes" not in db.send("TURNTABLE STATUS"):
                time.sleep(0.2)

        send("MASTERVOL 100", "DROPTEST " + drop)
        time.sleep(1.5)
        send("SELECT 1", "LOOP ON", "DECKADD", "DECK 2", "PATTERN ADD tracker", "SELECT LAST", "MUSIC DEMO", "TAKE",
             "MUSIC PLAY", "DECK 1", "OUTPUT ON", "TAKE", "TURNTABLE ON")
        turntable_ready()
        send("VJ ON", "VJ SOUND smooth", "VJ MIX 0")
        clip_level = loudest()
        check("the clip on the turntable is heard on its side of the fader", clip_level > 0.02, clip_level)
        send("TURNTABLE HOLD")
        held = loudest()
        check("a held record is silent", held < 0.02, held)
        send("VJ MIX 1", "DECK 2")
        song = loudest()
        check("the tracker's song is heard on the other side", song > 0.02, song)
        send("DECKEQ LOW KILL", "DECKEQ MID KILL", "DECKEQ HIGH KILL")
        killed = loudest(2.0)
        check("three kills silence the song", killed < song * 0.05, (killed, song))

        send("DECK 1", "DECKREMOVE 1")
        time.sleep(1.0)
        check("the held record's playlist can go", state()["deckCount"] == 1, state()["deckCount"])
        send("MUSIC PLAY", "UNDO", "DECK 1")
        time.sleep(1.0)
        reply = db.send("TURNTABLE STATUS")
        check("Undo brings it back, still a turntable, its record let go",
              state()["deckCount"] == 2 and "turntable=on" in reply and "held=0" in reply, reply)
        send("SELECT 1", "TAKE", "VJ MIX 0")
        turntable_ready()
        again = loudest()
        check("...and it plays", again > 0.02, again)

        send("MUSIC PLAY", "DASH TRACKER", "TRACKER MODE MUSIC")
        db.send("NEWSHOW")   # live or unsaved: it asks twice
        send("NEWSHOW")
        silent = loudest(2.0)
        check("a new show has one playlist and is silent", state()["deckCount"] == 1 and silent < 0.01, silent)
        send("UNDO")
        time.sleep(1.0)
        check("Undo brings the show back", state()["deckCount"] == 2, state()["deckCount"])
    print("%d failed" % len(failures) if failures else "ok: the decks, a turntable and the tracker get on")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
