#!/usr/bin/env python3
"""A recording and a disk that runs out.

Left alone, a full disk made the encoder fail on its last write, and Deckboy
then started a new, empty take every second and a half. Now it says so well
ahead, and stops the take itself while the file can still be closed.

DECKBOY_TEST_DISK_FREE_GB stands in for the disk's free space:

  - plenty: the take runs, nothing is said;
  - 1 GB: said once, and the take runs on;
  - 0.1 GB: the take is stopped, in one file that plays, and nothing is
    started after it.

    python3 tools/check_recording_disk.py --exe ./build/Deckboy
"""

import glob
import os
import shutil
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from deckboy_harness import Deckboy, parse_args  # noqa: E402


def main():
    args = parse_args(__doc__, 5779)
    os.environ.setdefault("DECKBOY_RENDERER", "software")
    ffprobe = os.environ.get("DECKBOY_FFPROBE") or shutil.which("ffprobe") or "ffprobe"
    fails = []

    def note(name, ok, info=""):
        print("  %-62s %s" % (name, "ok" if ok else "FAIL  " + str(info)), flush=True)
        if not ok:
            fails.append(name)

    for free, said, stops in (("500", False, False), ("1", True, False), ("0.1", True, True)):
        os.environ["DECKBOY_TEST_DISK_FREE_GB"] = free
        with Deckboy(args, "deckboy-recdisk-") as db:
            db.send("VIDEO 640x360")
            db.send("PATTERN ADD smpte-bars")
            db.send("SELECT 1")
            db.send("TAKE")
            time.sleep(1)
            db.send("RECORD START")
            time.sleep(13)
            db.log.flush()
            with open(os.path.join(db.root, "app.log"), errors="replace") as f:
                lines = [line.strip() for line in f if line.startswith("record-disk:")]
            print("%s GB free:" % free, lines)
            note("  it says so once" if said else "  nothing is said", len(lines) == int(said), lines)
            if stops:
                note("  the take was stopped, and said so", bool(lines) and "stopped" in lines[0], lines)
            db.send("RECORD STOP")
            time.sleep(3)
            takes = sorted(glob.glob(os.path.join(db.recordings, "*")))
            note("  one file, and no empty ones after it", len(takes) == 1 and os.path.getsize(takes[0]) > 0,
                 [(os.path.basename(t), os.path.getsize(t)) for t in takes])
            if takes:
                out = subprocess.run([ffprobe, "-v", "error", "-count_frames", "-show_entries",
                                      "stream=codec_type,nb_read_frames:format=duration", "-of", "default=nw=1", takes[0]],
                                     capture_output=True, text=True).stdout
                seconds = next((float(v.split("=")[1]) for v in out.split() if v.startswith("duration=")), 0.0)
                note("  it plays", (0.0 < seconds < 9) if stops else seconds > 9, out.split())
    print("\nFAIL: %s" % ", ".join(fails) if fails else "\nall ok")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
