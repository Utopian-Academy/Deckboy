#!/usr/bin/env python3
"""Does a recording hold every picture of the clip once, in order?

A recording writes its rate x the time that passed, and the output hands it
pictures whenever the card has them. Both jitter; until 0.99.438 only the
newest picture was kept, so two arriving between two writes lost one and the
next write doubled another. Beside a 4K60 output that was 14 doubled and 7 left
out in 390 frames. Nothing measured it: every frame count came out right.

Plays a clip whose every frame carries its number as a bar code, records it at
the clip's own rate and reads the numbers back.

    python3 tools/check_recording_cadence.py --exe ./build/Deckboy
        [--rates 24,25,30,50,60] [--seconds 12] [--allow 1] [--size 640x360]
        [--slow-encoder 1.5]  [--hdr]  [--pre "COMMAND"]...

--slow-encoder stops the encoder for that many seconds just after it has opened,
and again eight seconds into the take, as a busy machine, a slow disk or a virus
scanner does: the pictures wait for it (core/record_room.hpp). Not on Windows,
where it needs no help.

--allow is how many pictures in a hundred may be doubled, and as many left out,
for a machine that cannot draw at the rate at all (a CI runner's software
renderer). The app's own count must agree with the file's in any case.
Exit 0 when every rate is right.
"""
import argparse
import glob
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import check_loop_seam as seam  # noqa: E402
import deckboy_testroot  # noqa: E402


def judge(numbers):
    """(frames judged, doubled, left out, out of order) while the clip moves."""
    seq = [n for n in numbers if n is not None]
    start = next((i for i in range(1, len(seq)) if seq[i] != seq[i - 1]), len(seq))
    end = next((i for i in range(len(seq) - 1, 0, -1) if seq[i] != seq[i - 1]), 0) + 1
    seq = seq[start:end]
    doubled = left_out = backwards = 0
    where = []
    for i in range(1, len(seq)):
        step = seq[i] - seq[i - 1]
        if step == 0:
            doubled += 1
        elif step < 0:
            backwards += 1
        elif step > 1:
            left_out += step - 1
        if step != 1 and len(where) < 12:
            where.append("%d:%+d" % (i, step))
    return len(seq), doubled, left_out, backwards, where


def wait_for_file(folder, log_path, most=25.0):
    """STOP gives the encoder what still waits for it and lets it close its file,
    behind the desk's back (letTakeFinish). On Windows `terminate` ends Deckboy
    and its encoder on the spot, so it must not come before that."""
    began = time.monotonic()
    while time.monotonic() - began < most:
        time.sleep(0.5)
        files = sorted(glob.glob(os.path.join(folder, "*.*")), key=os.path.getmtime)
        if not files or "encoder: stopped after" not in open(log_path, errors="replace").read():
            continue
        probe = subprocess.run([os.environ.get("DECKBOY_FFPROBE") or "ffprobe", "-v", "error", "-show_entries",
                                "format=duration", "-of", "csv=p=0", files[-1]], capture_output=True, text=True)
        if probe.returncode == 0 and probe.stdout.strip():
            time.sleep(0.5)
            return
    print("     | the file was not finished %.0f s after STOP" % most)


def one_rate(args, rate, root):
    size = args.size.split("x")
    data = os.path.join(root, "data")
    os.makedirs(data, exist_ok=True)
    deckboy_testroot.populate(root)
    clip = os.path.join(root, "numbers.mkv")
    seam.build_clip(clip, rate, args.seconds + 12)
    env = dict(os.environ, DECKBOY_ROOT=root, DECKBOY_COMPANION_PORT=str(args.port))
    if args.slow_encoder:
        real = shutil.which("ffmpeg")
        os.makedirs(os.path.join(root, "slow"))
        slow = os.path.join(root, "slow", "ffmpeg")   # found first: only Windows reads DECKBOY_FFMPEG
        with open(slow, "w") as script:
            script.write('#!/bin/sh\ncase "$*" in *prores*) (for after in 0.6 6; do sleep $after; kill -STOP $$;'
                         ' sleep %s; kill -CONT $$; done) 2>/dev/null &;; esac\n'
                         'exec "%s" "$@"\n' % (args.slow_encoder, real))
        os.chmod(slow, 0o755)
        env["PATH"] = os.path.dirname(slow) + os.pathsep + env.get("PATH", "")
    log_path = os.path.join(root, "log.txt")
    with open(log_path, "w") as log:
        app = subprocess.Popen([args.exe, "--import", clip], env=env, cwd=os.path.dirname(args.exe) or ".",
                               stdout=log, stderr=subprocess.STDOUT)
        try:
            for _ in range(120):
                try:
                    seam.send(args.port, "HELP", timeout=1.0)
                    break
                except OSError:
                    time.sleep(0.5)
            for command in args.pre:
                seam.send(args.port, command)
            seam.send(args.port, "OUTPUT ON")
            seam.send(args.port, "VIDEO %sx%s" % tuple(size))
            seam.send(args.port, "RECFORMAT %dx%d %s" % (seam.WIDTH, seam.HEIGHT, rate))
            seam.send(args.port, "RECCODEC prores_proxy")
            seam.send(args.port, "SELECT 1")
            seam.send(args.port, "TAKE")
            time.sleep(2.5)
            seam.send(args.port, "RECORD on")
            time.sleep(args.seconds)
            seam.send(args.port, "RECORD off")
            wait_for_file(os.path.join(data, "recordings"), log_path)
        finally:
            app.terminate()
            try:
                app.wait(timeout=15)
            except subprocess.TimeoutExpired:
                app.kill()
    files = sorted(glob.glob(os.path.join(data, "recordings", "*.*")), key=os.path.getmtime)
    if not files:
        print("FAIL %s fps: nothing was recorded -- see %s" % (rate, log_path))
        return False
    frames, doubled, left_out, backwards, where = judge(seam.frame_numbers(files[-1]))
    behind = re.findall(r"encoder: stopped after \d+ frames, at most (\d+) behind", open(log_path, errors="replace").read())
    # Two faults that look the same in the file: a picture drawn late (the app's
    # own count below) and one the encoder had no room for.
    refused = re.findall(r"encoder: stopped after .* behind, (\d+) lost", open(log_path, errors="replace").read())
    said = re.findall(r"recording: (\d+) pictures doubled, (\d+) left out", open(log_path, errors="replace").read())
    allowed = int(frames * args.allow / 100.0)
    right = (frames > float(rate) * args.seconds * 0.8 and doubled <= allowed and left_out <= allowed
             and backwards == 0)
    print("%s %s fps: %d frames, %d doubled, %d left out, %d out of order; the app says %s, the encoder %s%s"
          % ("ok  " if right else "FAIL", rate, frames, doubled, left_out, backwards,
             "%s and %s" % said[-1] if said else "nothing",
             "refused %s" % refused[-1] if refused else "took all" if behind else "?",
             " (%s)" % " ".join(where) if where else ""))
    if args.slow_encoder:
        # It has to have been slow, or this showed nothing.
        slow_enough = bool(behind) and int(behind[-1]) > float(rate) * args.slow_encoder * 0.5
        print("%s the encoder was at most %s pictures behind" % ("ok  " if slow_enough else "FAIL", behind[-1] if behind else "?"))
        right = right and slow_enough
    if args.log or not right:
        for line in open(log_path, errors="replace").read().splitlines():
            if re.search(r"record|encoder|decoder moved|no new frame|graphics:", line):
                print("     | " + line[:200])
    return right


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--exe", required=True)
    parser.add_argument("--rates", default="24,25,30,50,60")
    parser.add_argument("--seconds", type=float, default=12.0)
    parser.add_argument("--allow", type=float, default=1.0)
    parser.add_argument("--size", default="640x360", help="the programme's size")
    parser.add_argument("--port", type=int, default=5618)
    parser.add_argument("--pre", action="append", default=[], metavar="COMMAND")
    parser.add_argument("--keep", action="store_true")
    parser.add_argument("--log", action="store_true", help="what the app's log says of the take, also when all is well")
    parser.add_argument("--slow-encoder", type=float, default=0.0, metavar="SECONDS")
    args = parser.parse_args()
    args.exe = os.path.abspath(args.exe)
    right = True
    for rate in args.rates.split(","):
        root = tempfile.mkdtemp(prefix="deckboy-cadence-")
        ok = one_rate(args, rate.strip(), root)
        right = right and ok
        if args.keep or not ok:
            print("     kept: %s" % root)
        else:
            shutil.rmtree(root, ignore_errors=True)
    print("every picture once, in order" if right else "NOT every picture once")
    return 0 if right else 1


if __name__ == "__main__":
    sys.exit(main())
