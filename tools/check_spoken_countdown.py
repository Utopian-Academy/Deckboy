#!/usr/bin/env python3
"""The spoken countdown: the time left on the cue on air, said aloud.

The SPOKEN chip beside OUTPUT turns it on; the setup is this computer's, in
<state dir>/spoken-countdown.txt. DECKBOY_SPOKEN_LOG makes the desk write a
line each time it says a number, with the time left when it said it, so the
cases read the log:

  - the chip turns it on, and the setup is saved with the computer;
  - played through, each number is said once, in order, as the time left
    passes it;
  - a seek past a number does not say it late, and a paused cue says nothing;
  - off, nothing is said; TRY IT says "three, two, one" whether on or off;
  - the setup comes back after a restart; bad values are refused.

Nothing is heard: VOLUME 0, and MASTERVOL 0 for the cue itself.

    py -3 tools/check_spoken_countdown.py [--exe build/windows/Release/Deckboy.exe]
"""
import argparse
import json
import os
import re
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import deckboy_testroot  # noqa: E402
from check_loop_seam import build_clip, send  # noqa: E402

RATE = 30
SECONDS = 13.0

failures = 0


def check(ok, name, detail=""):
    global failures
    print("  %-66s %s" % (name, "ok" if ok else "FAIL  %s" % (detail,)), flush=True)
    if not ok:
        failures += 1


def said(log):
    if not os.path.exists(log):
        return []
    out = []
    with open(log, encoding="utf-8", errors="replace") as f:
        for line in f:
            m = re.match(r"said (\d+) remaining ([\d.]+) samples (\d+)", line)
            if m:
                out.append((int(m.group(1)), float(m.group(2)), int(m.group(3))))
    return out


def tries(log):
    if not os.path.exists(log):
        return []
    with open(log, encoding="utf-8", errors="replace") as f:
        return [int(m.group(1)) for m in re.finditer(r"try samples (\d+)", f.read())]


def status(port):
    return send(port, "SPOKEN STATUS")


def wait_ready(port, timeout=20.0):
    end = time.time() + timeout
    reply = ""
    while time.time() < end:
        reply = status(port)
        if "ready=1" in reply:
            return reply
        time.sleep(0.3)
    return reply


class Desk:
    def __init__(self, exe, root, clip, port, log, size=None):
        self.port = port
        # The state folder is the run's own (where "saved with this computer" looks:
        # unpinned, Linux put it elsewhere), and every run
        # gets SDL's dummy device so the countdown's own device can open at all.
        env = dict(os.environ, DECKBOY_ROOT=root, DECKBOY_STATE_DIR=root, DECKBOY_COMPANION_PORT=str(port),
                   DECKBOY_HIDE_WINDOWS="1", DECKBOY_SPOKEN_LOG=log)
        # SDL's dummy device, on every platform: a runner has no sound card (the
        # Linux one never did; the Windows one said nothing at all -- no device
        # opened, so nothing was said or logged), and here it keeps the check
        # silent at any hour. The countdown's timing is the desk's own.
        if "SDL_AUDIO_DRIVER" not in os.environ:
            env["SDL_AUDIO_DRIVER"] = "dummy"
        self.out = open(os.path.join(root, "log-%d.txt" % int(time.time() * 1000)), "w")
        # size: 1920x1080 for the chip (CI's screen when SPOKEN went missing
        # beside OUTPUT, 12-06); the timing cases run at the default size, as
        # a runner with no graphics card draws a 1080p desk too slowly to
        # keep a countdown's 0.2 s (Windows CI said nothing at all, 12-09)
        self.proc = subprocess.Popen([exe, "--import", clip] + (["--ui-size", str(size[0]), str(size[1])] if size else []),
                                     env=env, cwd=os.path.dirname(exe),
                                     stdout=self.out, stderr=subprocess.STDOUT)
        for _ in range(120):
            try:
                send(port, "HELP", timeout=1.0)
                break
            except OSError:
                time.sleep(0.5)
        time.sleep(1.5)                    # the probe fills in the clip's length
        send(port, "MASTERVOL 0")

    def close(self):
        self.proc.terminate()
        try:
            self.proc.wait(timeout=15)
        except subprocess.TimeoutExpired:
            self.proc.kill()
        self.out.close()


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--exe", default=os.path.join(HERE, "..", "build", "windows", "Release", "Deckboy.exe"))
    ap.add_argument("--port", type=int, default=5634)
    args = ap.parse_args()
    exe = os.path.abspath(args.exe)
    print("check: the spoken countdown\n")

    root = tempfile.mkdtemp(prefix="deckboy-spoken-")
    os.makedirs(os.path.join(root, "data"), exist_ok=True)
    deckboy_testroot.populate(root)
    clip = os.path.join(root, "numbers.mkv")
    build_clip(clip, str(RATE), SECONDS)
    log = os.path.join(root, "spoken.log")
    port = args.port

    desk = Desk(exe, root, clip, port, log, size=(1920, 1080))
    try:
        # 1. Off at first; the SPOKEN chip beside OUTPUT turns it on.
        check(status(port).startswith("OK SPOKEN: off"), "off on a new computer", status(port))
        chip = [0, 0, 0, 0]
        for _ in range(30):   # the first frames may not be drawn yet on a slow runner
            chip = json.loads(send(port, "STATUS JSON")).get("spokenChipRect") or [0, 0, 0, 0]
            if chip[2] > 0:
                break
            time.sleep(0.1)
        check(chip[2] > 0, "the SPOKEN chip is drawn beside OUTPUT", chip)
        if chip[2] > 0:
            send(port, "CLICK %d %d" % (chip[0] + chip[2] // 2, chip[1] + chip[3] // 2))
            time.sleep(0.4)
        check(" on " in status(port) or status(port).startswith("OK SPOKEN: on"), "clicking the chip turns it on",
              status(port))
        saved = [p for p in (os.path.join(root, "data", "spoken-countdown.txt"),
                             os.path.join(root, "spoken-countdown.txt")) if os.path.exists(p)]
        check(bool(saved) and "on=1" in open(saved[0]).read(), "and it is saved with this computer", saved)
        # The rest at the default size (above): the setting is this computer's,
        # so the new desk starts with it on.
        desk.close()
        desk = Desk(exe, root, clip, port, log)
        check(" on " in status(port) or status(port).startswith("OK SPOKEN: on"), "a desk opened again has it on",
              status(port))

        # 2. Played through: each number once, in order, as the time left passes it.
        for reply in (send(port, "SPOKEN VOLUME 0"), send(port, "SPOKEN NUMBERS 10, 5 3 2 1")):
            check(reply.startswith("OK"), "set up: " + reply.split(":")[0], reply)
        reply = wait_ready(port)
        check("ready=1" in reply, "the numbers are rendered in the voice", reply)
        send(port, "SELECT 1")
        send(port, "TAKE")
        time.sleep(SECONDS + 1.5)
        got = said(log)
        check([n for n, _, _ in got] == [10, 5, 3, 2, 1], "played through: 10 5 3 2 1, once each, in order", got)
        late = [(n, r) for n, r, _ in got if not (n - 0.2 <= r <= n)]
        check(not late, "each said as the time left passes it (within 0.2 s)", late)
        check(all(s > RATE * 100 for _, _, s in got), "and each is a real stretch of speech", [s for _, _, s in got])

        # 3. A seek past 10 and 5 does not say them late; a paused cue says nothing.
        open(log, "w").close()
        send(port, "TAKE")
        time.sleep(0.8)
        send(port, "PAUSE")
        send(port, "SEEK %.1f" % (SECONDS - 4.4))
        time.sleep(1.5)
        check(said(log) == [], "sought past 10 and 5, paused: nothing said", said(log))
        send(port, "PLAY")
        time.sleep(5.5)
        check([n for n, _, _ in said(log)] == [3, 2, 1], "played on from 4.4 s left: 3 2 1 only", said(log))

        # 3b. The time left is the room's, not the file's. Judged by the desk's
        # own clock (the log's ms), not by the "remaining" it reports: a cue
        # at 2x and a cue trimmed short both say their numbers 1 s apart.
        def gaps():
            ms = []
            with open(log, encoding="utf-8", errors="replace") as f:
                for line in f:
                    m = re.match(r"said (\d+) .* ms (\d+)", line)
                    if m:
                        ms.append(int(m.group(2)))
            return [b - a for a, b in zip(ms, ms[1:])]
        for label, setup, undo in (("at SPEED 2", ["SPEED 2"], ["SPEED 1"]),
                                   ("trimmed out to 8 s", ["TRIMOUT 8"], ["TRIMOUT %.1f" % SECONDS])):
            send(port, "SELECT 1")
            for cmd in setup:
                send(port, cmd)
            open(log, "w").close()
            send(port, "TAKE")
            time.sleep(SECONDS / 2 + 3.0 if "SPEED" in label else 9.5)
            g = gaps()
            nums = [n for n, _, _ in said(log)]
            want = [(a - b) * 1000 for a, b in zip(nums, nums[1:])]
            check(nums == [5, 3, 2, 1] and all(abs(x - w) <= 150 for x, w in zip(g, want)),
                  "%s: 5 3 2 1, as many real seconds apart" % label, (nums, g))
            for cmd in undo:
                send(port, cmd)

        # 4. Off: nothing. TRY IT speaks either way.
        open(log, "w").close()
        check(send(port, "SPOKEN OFF").startswith("OK"), "SPOKEN OFF")
        send(port, "TAKE")
        time.sleep(SECONDS + 1.0)
        check(said(log) == [], "off: a cue runs out in silence", said(log))
        send(port, "SPOKEN TRY")
        end = time.time() + 15
        while time.time() < end and not tries(log):
            time.sleep(0.3)
        check(tries(log) and tries(log)[0] > 48000, "TRY says three, two, one while off", tries(log))

        # 5. A voice of our own, CUSTOM, renders too.
        for cmd in ("SPOKEN VOICE custom", "SPOKEN PITCH 200", "SPOKEN VOICE dr. pixel"):
            reply = send(port, cmd)
            check(reply.startswith("OK"), cmd, reply)
        send(port, "SPOKEN ON")
        check("ready=1" in wait_ready(port), "another character's numbers are rendered too")

        # 5b. One of the computer's own voices, where it has any.
        voices = ""
        for _ in range(60):
            voices = send(port, "SPOKEN VOICES")
            if "listing" not in voices:
                break
            time.sleep(0.5)
        ids = re.findall(r"(system:\S+) = ", voices)
        if not ids:
            print("    (this computer has no system voices: %s)" % voices)
        else:
            reply = send(port, "SPOKEN VOICE " + ids[0])
            check(reply.startswith("OK"), "a system voice can be chosen", reply)
            reply = wait_ready(port, timeout=60.0)
            check("ready=1" in reply and "can't speak" not in reply, "and it renders the numbers", reply)
            open(log, "w").close()
            send(port, "TAKE")
            time.sleep(SECONDS + 1.5)
            got = said(log)
            check([n for n, _, _ in got] == [10, 5, 3, 2, 1] and all(n - 0.2 <= r <= n for n, r, _ in got),
                  "and says each on time", got)
            send(port, "SPOKEN VOICE dr. pixel")

        # 6. Bad values are refused with the reason.
        for cmd in ("SPOKEN VOLUME 200", "SPOKEN VOICE nobody", "SPOKEN NUMBERS none", "SPOKEN DEVICE No Such Box"):
            reply = send(port, cmd)
            check(reply.startswith("ERR SPOKEN"), "refused: " + cmd, reply)
    finally:
        desk.close()

    # 7. The setup is the computer's: back after a restart, with no show saved.
    desk = Desk(exe, root, clip, port + 1, log)
    try:
        reply = send(port + 1, "SPOKEN STATUS")
        check(reply.startswith("OK SPOKEN: on") and 'voice="DR. PIXEL"' in reply and 'numbers="10 5 3 2 1"' in reply
              and "volume=0" in reply, "after a restart: on, DR. PIXEL, 10 5 3 2 1, volume 0", reply)
    finally:
        desk.close()

    print()
    if failures:
        print("spoken countdown: %d FAILED (run folder kept: %s)" % (failures, root))
        return 1
    print("spoken countdown: all cases pass")
    return 0


if __name__ == "__main__":
    sys.exit(main())
