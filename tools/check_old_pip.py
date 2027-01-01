#!/usr/bin/env python3
"""A picture-in-picture cue from an old show is on the output.

Deckboy stopped making PiP cues in 0.99.397 and promises that the ones in older
shows "still load, play and save exactly as before". They loaded, and played,
and nothing drew them: the one line that did was lost in August 2026, and no
check had an old show to open (found 2026-12-31).

Makes a red pattern and a green clip at 0.4 of its size, turns the saved clip's
line into the PiP cue an old show holds, opens that show, takes both and looks
at the output: green in the middle and red round it.

    python3 tools/check_old_pip.py --exe ./build/Deckboy
"""
import argparse
import os
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import check_cue_output as desk_tools  # noqa: E402
import deckboy_testroot  # noqa: E402
from check_loop_seam import send  # noqa: E402

failures = 0


def check(ok, name, detail=""):
    global failures
    print("  %-62s %s" % (name, "ok" if ok else "FAIL  %s" % (detail,)), flush=True)
    failures += 0 if ok else 1


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--exe", default=os.path.join(HERE, "..", "build", "windows", "Release", "Deckboy.exe"))
    ap.add_argument("--port", type=int, default=5676)
    args = ap.parse_args()
    exe = os.path.abspath(args.exe)
    print("check: a picture-in-picture cue from an old show\n")
    root = tempfile.mkdtemp(prefix="deckboy-old-pip-")
    show = os.path.join(root, "data", "default.deckboy")
    os.makedirs(os.path.dirname(show), exist_ok=True)
    deckboy_testroot.populate(root)
    clip = os.path.join(root, "green.mp4")
    subprocess.run(["ffmpeg", "-v", "error", "-y", "-f", "lavfi", "-i", "color=c=0x00ff00:s=640x360:r=25:d=30",
                    "-c:v", "libx264", "-pix_fmt", "yuv420p", clip], check=True)
    os.environ["DECKBOY_PROJECT"] = show
    desk = desk_tools.Desk(exe, root, args.port, [clip])
    try:
        for command in ("PATTERN ADD full-red", "SELECT 1", "SCALE 0.4"):
            check(not send(args.port, command).startswith("ERR"), command)
        time.sleep(1.5)
    finally:
        desk.close()
    lines = open(show, encoding="utf-8").read().splitlines()
    made = 0
    for i, line in enumerate(lines):
        fields = line.split("\t")
        if fields[0] == "cue" and any(f.endswith("green.mp4") for f in fields[:4]) and "video" in fields[:6]:
            fields[fields.index("video")] = "pip"
            lines[i] = "\t".join(fields)
            made += 1
    check(made == 1, "the show holds one PiP cue", made)
    open(show, "w", encoding="utf-8").write("\n".join(lines) + "\n")
    desk = desk_tools.Desk(exe, root, args.port)
    try:
        for command in ("TRANSITION CUT", "OUTPUT SELECT 1", "OUTPUT ON", "SELECT 2", "TAKE"):
            send(args.port, command)
        check(desk_tools.settle(args.port, 1, "red") == "red", "the pattern is on", desk_tools.colour(args.port, 1))
        send(args.port, "SELECT 1")
        send(args.port, "TAKE")
        got = desk_tools.settle(args.port, 1, "green", 8.0)
        check(got == "green", "the PiP's clip is over its middle", got)
        corner = send(args.port, "OUTPROBE 1 0.06 0.06")
        check("r=1" in corner or "r=0.9" in corner, "...and the pattern round it", corner)
    finally:
        desk.close()
    print("\n%s" % ("all ok" if failures == 0 else "%d FAILED" % failures))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
