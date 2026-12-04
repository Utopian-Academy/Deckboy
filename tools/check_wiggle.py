"""WIGGLE: a picture bobs and tilts like the Arcade Lower Third.

James 2026-12-02: "I wish a pip could wiggle". In a running desk, on a still
pattern on a 1280x720 output:
  - with WIGGLE OFF two output frames 0.6 s apart are the same picture;
  - with WIGGLE ON they differ (it moves on its own);
  - WIGGLE refuses a word that is not ON, OFF or TOGGLE.

    py -3 tools/check_wiggle.py --exe build/windows/Release/Deckboy.exe
"""
import argparse
import shutil
import sys
import tempfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
from example_show_runtime import Runtime  # noqa: E402

fails = []


def note(name, ok, info=""):
    print("  %-66s %s" % (name, "ok" if ok else "FAIL  " + str(info)), flush=True)
    if not ok:
        fails.append(name)


def ask(db, command):
    try:
        return db.send(command)
    except RuntimeError as e:
        return str(e).split(" => ", 1)[-1]


def changed(a, b):
    """Share of sampled bytes that differ by more than a little."""
    a, b = a.read_bytes(), b.read_bytes()
    n = min(len(a), len(b))
    step = max(1, (n - 54) // 40000)
    diff = sum(1 for i in range(54, n, step) if abs(a[i] - b[i]) > 16)
    return diff / max(1, (n - 54) // step)


def run(exe, work, show):
    with Runtime(exe, work / "run", show) as db:
        note("a still pattern", ask(db, "PATTERN ADD checkerboard").startswith("OK"))
        db.send("VIDEO 1280x720")
        db.send("TAKE")
        db.send("OUTPUT SELECT 1")
        db.send("OUTPUT ON")
        time.sleep(1.5)
        a = db.snapshot(work / "off_a.bmp", output=True)
        time.sleep(0.6)
        b = db.snapshot(work / "off_b.bmp", output=True)
        still = changed(a, b)
        note("wiggle off: the picture holds still (%.4f changed)" % still, still < 0.001)
        reply = ask(db, "WIGGLE ON")
        note("WIGGLE ON is taken", reply.startswith("OK") and "on" in reply, reply)
        time.sleep(1.0)
        a = db.snapshot(work / "on_a.bmp", output=True)
        time.sleep(0.6)
        b = db.snapshot(work / "on_b.bmp", output=True)
        moving = changed(a, b)
        note("wiggle on: it moves by itself (%.3f changed)" % moving, moving > 0.02)
        note("WIGGLE SIDEWAYS is refused", ask(db, "WIGGLE SIDEWAYS").startswith("ERR"))
        reply = ask(db, "WIGGLE")
        note("WIGGLE on its own toggles it off again", reply.startswith("OK") and "off" in reply, reply)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--exe", default=str(ROOT / "build/windows/Release/Deckboy.exe"))
    args = ap.parse_args()
    work = Path(tempfile.mkdtemp(prefix="deckboy-wiggle-"))
    try:
        show = work / "show" / "empty.deckboy"
        show.parent.mkdir(parents=True)
        show.write_text("", encoding="utf-8")
        run(args.exe, work, show)
    finally:
        shutil.rmtree(work, ignore_errors=True)
    print("wiggle: %s" % ("all pass" if not fails else "%d FAILED" % len(fails)))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
