#!/usr/bin/env python3
"""A song rendered at full size while it plays on an output.

  1. The desk answers all through, and logs no frame that stalled.
  2. The render and its ffmpeg yield to the show: they run at a lower priority
     (read where the system says so, on Linux; tried on every system).
  3. The file is byte for byte the one a quiet desk makes.
"""

import hashlib
import os
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from deckboy_harness import Deckboy, find_ffmpeg, finish, parse_args  # noqa: E402

SIZE = "1080x1920"
SECONDS = 6


def clip(ffmpeg, folder, n, hz):
    """One second of picture and tone."""
    path = os.path.join(folder, "clip%d.mp4" % n)
    subprocess.run([ffmpeg, "-nostdin", "-v", "error", "-y", "-f", "lavfi", "-i", "testsrc2=s=640x640:r=30:d=1",
                    "-f", "lavfi", "-i", "sine=frequency=%d:sample_rate=48000:duration=1" % hz,
                    "-c:v", "libx264", "-pix_fmt", "yuv420p", "-c:a", "aac", path], check=True)
    return path


def low_priority_tasks(pid):
    """(threads of the desk, ffmpeg children) at a lower priority than the desk."""
    def nice(path):
        try:
            with open(path) as f:
                return int(f.read().rsplit(")", 1)[1].split()[16])
        except (OSError, IndexError, ValueError):
            return 0
    base = nice("/proc/%d/stat" % pid)
    threads = sum(nice("/proc/%d/task/%s/stat" % (pid, t)) > base for t in os.listdir("/proc/%d/task" % pid))
    children = []
    for p in os.listdir("/proc"):
        if not p.isdigit():
            continue
        try:
            with open("/proc/%s/stat" % p) as f:
                name, rest = f.read().split("(", 1)[1].rsplit(")", 1)
        except (OSError, IndexError):
            continue
        if int(rest.split()[1]) == pid and "ffmpeg" in name:
            children.append(nice("/proc/%s/stat" % p) > base)
    return threads, sum(children)


def main():
    args = parse_args(__doc__, 5882)
    ffmpeg = find_ffmpeg(args.exe, args.ffmpeg)
    if not ffmpeg:
        print("no ffmpeg: this check needs one to make its clips")
        return 1
    fails, notes = [], []

    def note(name, ok, info=""):
        print("  %-68s %s" % (name, "ok" if ok else "FAIL  " + str(info)[:240]), flush=True)
        if not ok:
            fails.append("%s -- %s" % (name, str(info)[:240]))

    with tempfile.TemporaryDirectory(prefix="deckboy-render-live-") as scratch, Deckboy(args, prefix="deckboy-render-live-") as app:
        def send(*words):
            for w in words:
                said = app.send(w)
                if not said.startswith("OK"):
                    note("the desk takes: " + w, False, said)

        def render(name):
            out = os.path.join(scratch, name)
            longest, threads, encoders = 0.0, 0, 0
            began = time.monotonic()
            send("MUSIC RENDER %s %d %s" % (out, SECONDS, SIZE))
            longest = time.monotonic() - began
            while time.monotonic() - began < 300:
                asked = time.monotonic()
                said = app.send("MUSIC", timeout=60)
                longest = max(longest, time.monotonic() - asked)
                if 'render="rendering' not in said:
                    break
                if sys.platform.startswith("linux"):
                    t, e = low_priority_tasks(app.proc.pid)
                    threads, encoders = max(threads, t), max(encoders, e)
            took = time.monotonic() - began
            digest = ""
            if os.path.isfile(out):
                with open(out, "rb") as f:
                    digest = hashlib.sha256(f.read()).hexdigest()
            return said, longest, took, threads, encoders, digest

        print("check: a full-size RENDER beside a live output")
        print()
        send("TRACKER MODE MUSIC", "MUSIC NEW", "MUSIC CHANNELS 6", "MUSIC BPM 125")
        for n in range(6):
            send("MUSIC INST ADD %s" % clip(ffmpeg, scratch, n, 220 + 60 * n))
        end = time.monotonic() + 30
        while "loaded=1" not in app.send("MUSIC LOADED") and time.monotonic() < end:
            time.sleep(0.1)
        send(*["MUSIC INST %d SET hit=0.000" % (n + 1) for n in range(6)])
        send(*["MUSIC CELL 00 %02X %d C-4 %02X 20 ..." % (r, n + 1, n + 1) for r in range(0, 64, 8) for n in range(6)])
        said, _, quiet, _, _, still = render("quiet.mp4")
        note("the render of a quiet desk is made", 'render="rendered' in said and still, said)

        send("DECK 1", "PATTERN ADD tracker", "SELECT 1", "TAKE", "OUTPUT SELECT 1", "OUTPUT ON", "MUSIC PLAY SONG")
        time.sleep(3.0)
        said, longest, took, threads, encoders, live = render("live.mp4")
        note("the one beside a live output is made", 'render="rendered' in said and live, said)
        note("1 the desk answers all through", longest < 1.0, "%.2f s" % longest)
        with open(os.path.join(app.root, "app.log"), errors="replace") as f:
            stalls = [line.strip() for line in f if line.startswith("stall:")]
        note("1 and no frame of it stalled", not stalls, " | ".join(stalls[-3:]))
        if sys.platform.startswith("linux"):
            note("2 the render yields to the show", threads > 0, "no thread at a lower priority")
            note("2 and so does its ffmpeg", encoders > 0, "no ffmpeg at a lower priority")
        note("3 both files are the same, byte for byte", live and live == still, "%s and %s" % (still[:12], live[:12]))
        notes.append("%d s at %s took %.1f s on a quiet desk and %.1f s beside the output; longest answer %.2f s"
                     % (SECONDS, SIZE, quiet, took, longest))
        if fails:
            app.log_excerpt(r"music|tracker|stall|render", lines=30)
    return finish("a RENDER beside a live output", fails, notes)


if __name__ == "__main__":
    sys.exit(main())
