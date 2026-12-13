"""A graphics-card encoder that refuses a take: the take goes on, on the CPU.

WHY THIS EXISTS. 2026-12-13: RECORD uses the graphics card's encoder (NVENC,
QuickSync, AMF) when a test frame at launch says it works. It can still refuse
a take -- a consumer card allows only so many encoder sessions at once. Before
the fallback, the take restarted every 1.5 s with the same encoder and left an
empty file each time (MEASURED: seven in ten seconds, no picture).

This records with DECKBOY_RECORD_ENCODER naming an encoder no ffmpeg has but
shaped like a graphics-card one, so it runs the same on every machine, and
checks the render log says it moved to the CPU, the take is in ONE file that
holds the frames owed, and no empty file is left.

    python tools/check_record_encoder_fallback.py --exe build/Release/Deckboy.exe
"""

import argparse
import glob
import os
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--exe", required=True)
    args = parser.parse_args()

    root = tempfile.mkdtemp(prefix="deckboy-encoder-fallback-")
    env = dict(os.environ, DECKBOY_RECORD_ENCODER="deckboy_test_nvenc")
    fails = []

    def note(name, ok, info=""):
        print("  %-58s %s" % (name, "ok" if ok else "FAIL  " + info))
        if not ok:
            fails.append(name)

    try:
        run = subprocess.run([sys.executable, os.path.join(HERE, "record_rate_check.py"),
                              "--exe", args.exe, "--fixture", "main10", "--renderer", "software",
                              "--readback", "sync", "--standard", "640x360@25", "--seconds", "8",
                              "--root", root],
                             env=env, capture_output=True, text=True)
        print(run.stdout[-1500:])
        note("the take holds the frames owed (record_rate_check)", run.returncode == 0,
             run.stderr[-500:])
        log = os.path.join(root, "data", "deckboy-render.log")
        text = open(log, encoding="utf-8", errors="replace").read() if os.path.exists(log) else ""
        note("the log names the refused encoder", "video encoder deckboy_test_nvenc (graphics card)" in text)
        note("the log says it moved to the CPU", "encoding on the CPU from now on" in text)
        note("the take after it is on libx264", "record: video encoder libx264" in text)
        takes = sorted(glob.glob(os.path.join(root, "data", "recordings", "*")))
        empty = [t for t in takes if os.path.getsize(t) == 0]
        note("one recording", len(takes) == 1, "%d: %s" % (len(takes), [os.path.basename(t) for t in takes]))
        note("no empty file left", not empty, ", ".join(os.path.basename(t) for t in empty))
    finally:
        shutil.rmtree(root, ignore_errors=True)

    print()
    if fails:
        print("FAIL: %d check(s): %s" % (len(fails), ", ".join(fails)))
        return 1
    print("all ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
