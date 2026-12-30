#!/usr/bin/env python3
"""A deck led by a control record: does the clip follow the needle?

There is no turntable here. SDL's "disk" sound driver reads its microphone from
a file, and the file is a pipe: this script plays the part of the record, the
needle and the preamp, writing the two channels of a control tone as a hand
turns it, at true speed. So everything from the sound card on is the real thing
-- the input, the reading of the tone, the deck -- and nothing before it is.

  set up    a 2 kHz record with its channels crossed is told by listening
  follow    the clip goes where the record went: at 33, back, scratched
  held      a still record stops the clip
  lifted    a needle off the record leaves the clip playing on
  internal  so does the switch back to the deck's own motor, on air

    python3 tools/check_control_record.py --exe ./build/Deckboy

Linux and macOS (it needs a named pipe).
"""
import array
import math
import os
import random
import shutil
import subprocess
import sys
import tempfile
import threading
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import deckboy_harness as harness  # noqa: E402

class Turntable:
    """The two channels of a record, written into a pipe as time passes."""

    def __init__(self, path, hz, right_leads):
        self.rate = 48000                # told what the input runs at once it is open
        self.hz, self.lead = hz, (-0.25 if right_leads else 0.25)
        self.speed = lambda t: 0.0       # record speed, t seconds into the move
        self.going = 0.0
        self.since = 0
        self.down = False
        self.waves = 0.0
        self.made = 0
        self.trail = []
        self.stop = False
        self.lock = threading.Lock()
        self.fd = os.open(path, os.O_RDWR | os.O_NONBLOCK)
        self.thread = threading.Thread(target=self.run, daemon=True)
        self.thread.start()

    def turn(self, speed):
        with self.lock:
            # A hand takes a moment to stop or turn a record. One that stops
            # dead between two samples is a needle coming off, and reads as one.
            was = self.going
            to = speed if callable(speed) else (lambda t: speed)

            def eased(t):
                part = min(1.0, t / 0.08)
                part = part * part * (3.0 - 2.0 * part)
                return was * (1.0 - part) + to(t) * part

            self.speed = eased
            self.since = self.made

    def needle(self, down):
        with self.lock:
            self.down = down

    def place(self):
        """Seconds of record gone by under the needle."""
        with self.lock:
            return self.waves / self.hz

    def run(self):
        rnd = random.Random(5)
        noise = [rnd.gauss(0.0, 0.0006) for _ in range(9973)]
        then, owed = time.perf_counter(), 0.0
        block, k = 96, 0
        while not self.stop:
            now = time.perf_counter()
            owed += (now - then) * self.rate
            then = now
            out = array.array("f")
            with self.lock:
                while owed >= block:
                    owed -= block
                    v = self.speed((self.made - self.since) / self.rate)
                    self.going = v
                    size = min(1.4, abs(v)) * 0.25 if self.down else 0.0
                    step = v * self.hz / self.rate
                    for _ in range(block):
                        a = 2.0 * math.pi * self.waves
                        self.waves += step
                        k = (k + 1) % 9973
                        out.append(size * math.sin(a + 2.0 * math.pi * self.lead) + noise[k])
                        out.append(size * math.sin(a) + noise[(k * 7) % 9973])
                    self.made += block
                self.trail.append((time.perf_counter(), self.waves / self.hz))
            try:
                os.write(self.fd, out.tobytes())
            except BlockingIOError:
                pass                     # nobody is reading yet
            time.sleep(0.002)

    def been(self, since, until):
        """The least and the most of the record's place between two times."""
        with self.lock:
            self.trail = [p for p in self.trail if p[0] > since - 1.0]
            places = [p for t, p in self.trail if since <= t <= until]
        return min(places), max(places)

    def close(self):
        self.stop = True
        self.thread.join()
        os.close(self.fd)


def main():
    args = harness.parse_args(__doc__, 5643)
    if not hasattr(os, "mkfifo"):
        print("SKIP: no named pipes here")
        return 0
    ffmpeg = harness.find_ffmpeg(args.exe, getattr(args, "ffmpeg", ""))
    fails, notes = [], []

    def check(ok, what):
        print(("ok    " if ok else "FAIL  ") + what)
        if not ok:
            fails.append(what)

    pipe = os.path.join(tempfile.mkdtemp(prefix="control-record-"), "needle")
    os.mkfifo(pipe)
    os.environ.update(SDL_AUDIO_DRIVER="disk", SDL_AUDIO_DISK_INPUT_FILE=pipe, SDL_AUDIO_DISK_OUTPUT_FILE="/dev/null")
    # A 2 kHz record wired crosswise: the left channel leads, which for that
    # make is backwards.
    deck = Turntable(pipe, 2000.0, right_leads=False)

    with harness.Deckboy(args, "control-record-") as desk:
        def words(text):
            return dict(w.split("=", 1) for w in text.split() if "=" in w)

        def table():
            return words(desk.send("TURNTABLE STATUS"))

        def needle(rest=""):
            return words(desk.send(("TURNTABLE A NEEDLE " + rest).strip()))

        def at():
            return float(table().get("position", 0))

        def run(speed, seconds, what, limit):
            """Turn the record, and see how far the clip is from it all the way:
            from where the record was while the desk was answering, or just
            before, which is the time the sound takes in and out."""
            deck.turn(speed)
            until, worst, asked = time.time() + seconds, 0.0, 0
            while time.time() < until:
                began = time.perf_counter()
                place = at()
                lo, hi = deck.been(began - 0.06, time.perf_counter())
                off = place - zero
                worst = max(worst, lo - off, off - hi)
                asked += 1
                time.sleep(0.01)
            time.sleep(0.02)
            check(worst <= limit and asked > seconds * 5, "%s: the clip is where the record was in the last 60 ms, to %.0f ms (%d looks)" % (what, max(0.0, worst) * 1000, asked))

        clip = os.path.join(desk.root, "clip.mov")
        subprocess.run([ffmpeg, "-v", "error", "-y", "-f", "lavfi", "-i", "testsrc=s=640x360:r=30:d=60", "-f", "lavfi", "-i",
                        "sine=f=440:r=48000:d=60", "-c:v", "libx264", "-preset", "veryfast", "-g", "30", "-pix_fmt", "yuv420p",
                        "-c:a", "pcm_s16le", clip], check=True)
        with open(os.path.join(desk.root, "drop.txt"), "w") as f:
            f.write(clip + "\n")
        desk.send("DROPTEST " + os.path.join(desk.root, "drop.txt"))
        time.sleep(1.5)
        desk.send("SELECT 1")
        desk.send("TURNTABLE ON")
        desk.send("TAKE")
        until = time.time() + 60
        while time.time() < until and table().get("ready") != "yes":
            time.sleep(0.2)
        check(table().get("ready") == "yes", "the clip is ready to be scratched")

        inputs = desk.send("TURNTABLE A NEEDLE INPUTS")
        needle("INPUT DEFAULT")
        needle("ON")
        time.sleep(1.0)
        got = needle()
        deck.rate = int(got.get("rate", 48000))
        time.sleep(0.5)
        check(got.get("input") == "open" and got.get("state") == "silent" and got.get("leads") == "0" and table().get("on_vinyl") == "0",
              "with no needle down the deck plays by itself (%s; inputs: %s)" % (got, inputs))

        # SET UP, with the record going round.
        deck.turn(1.0)
        deck.needle(True)
        needle("SETUP")
        until = time.time() + 10
        while time.time() < until and needle().get("setup") == "1":
            time.sleep(0.2)
        got = needle()
        check(got.get("tone") == "2000" and got.get("right_leads") == "0", "SET UP tells the make and the way round (%s)" % got)
        time.sleep(1.0)
        got, t = needle(), table()
        check(got.get("leads") == "1" and t.get("on_vinyl") == "1" and abs(float(t.get("speed", 0)) - 1.0) < 0.02,
              "and the record leads the deck at 1x (%s)" % t)

        limit = 0.040 if os.environ.get("CI") else 0.020
        # Stopped, the two places can be read off without a clock between them;
        # everything after is held to that, so nothing may slip on the way.
        deck.turn(0.0)
        time.sleep(0.8)
        zero = at() - deck.place()
        run(1.0, 2.0, "at 33", limit)
        run(-1.0, 1.5, "turned back", limit)
        run(1.08, 2.0, "pitched up 8%", limit)
        run(lambda t: 3.0 * math.sin(2 * math.pi * 2.5 * t), 2.0, "scratched", limit)
        deck.turn(0.0)
        time.sleep(0.5)
        one = at()
        time.sleep(0.4)
        two = at()
        check(abs(one - two) < 0.002 and needle().get("state") == "held", "held still, the clip is still (%.4f, %.4f)" % (one, two))
        deck.turn(1.0)
        time.sleep(0.6)
        deck.needle(False)
        a, began = at(), time.time()
        time.sleep(2.0)
        b, took = at(), time.time() - began
        got = needle()
        check(got.get("state") == "lifted" and abs((b - a) / took - 1.0) < 0.04,
              "the needle lifted, the clip plays on at %.3fx (%s)" % ((b - a) / took, got.get("state")))
        # Down again somewhere else on the record: on from where the clip is.
        deck.turn(1.0)
        deck.needle(True)
        time.sleep(0.5)
        c = at()
        check(abs(c - b) < 1.5, "put down again, the clip carries on from where it is")
        needle("OFF")
        deck.turn(0.0)
        a, began = at(), time.time()
        time.sleep(1.0)
        b, took = at(), time.time() - began
        check(abs((b - a) / took - 1.0) < 0.05, "switched to INTERNAL it plays on by itself with the record stopped (%.3fx)" % ((b - a) / took))
        state = os.path.join(desk.root, "state", "control_records.tsv")
        found = [os.path.join(d, f) for d, _, files in os.walk(desk.root) for f in files if f == "control_records.tsv"]
        check(bool(found) and "\t2000\t0" in open(found[0]).read(), "the set-up is kept on this computer (%s)" % (found or state))
    deck.close()
    shutil.rmtree(os.path.dirname(pipe), ignore_errors=True)
    return harness.finish("control record", fails, notes)


if __name__ == "__main__":
    sys.exit(main())
