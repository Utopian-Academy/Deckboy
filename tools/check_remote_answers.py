#!/usr/bin/env python3
"""Remote verbs that did nothing answer ERR, with the reason.

CLAUDE.md, Remote Protocol: every command answers. These used to come back
OK having done nothing, so a Companion button or a script could not tell a
command that worked from one that was refused:

  - SUBTITLE with a word it does not know
  - SUBTITLE FILE with an absolute path or .. (refused, but only toasted)
  - SUBTITLE ON/OFF/TOGGLE with nothing live

    python tools/check_remote_answers.py --exe build/windows/Release/Deckboy.exe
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

SHOW = ROOT / "data/demos/starter-pack/02-running-a-show.deckboy"
failures = 0


def check(ok, name, detail=""):
    global failures
    print("  %-58s %s%s" % (name, "ok" if ok else "FAIL", ("  " + str(detail)) if detail else ""), flush=True)
    failures += not ok


def answer(db, command):
    """The reply, ERR included (Runtime.send raises on ERR)."""
    try:
        return db.send(command)
    except RuntimeError as refused:
        return str(refused).split("=>", 1)[-1].strip()


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--exe", default=str(ROOT / "build/windows/Release/Deckboy.exe"))
    args = ap.parse_args()
    work = Path(tempfile.mkdtemp(prefix="deckboy-answers-"))
    # A copy: the desk saves into the show it runs, and the starter pack in
    # the checkout is what the later checks copy from.
    shutil.copytree(SHOW.parent, work / "show")
    with Runtime(args.exe, work / "run", work / "show" / SHOW.name) as db:
        time.sleep(1.5)
        answer(db, "DECK 1")
        answer(db, "CLEAR")
        answer(db, "SELECT 2")
        time.sleep(0.3)
        reply = answer(db, "SUBTITLE FROBNICATE")
        check(reply.startswith("ERR") and "expected" in reply, "SUBTITLE <unknown word>: ERR, with the words it takes", reply)
        reply = answer(db, "SUBTITLE ON")
        check(reply.startswith("ERR") and "nothing live" in reply, "SUBTITLE ON with nothing live: ERR", reply)
        for path in ("../x.srt", "/etc/x.srt", "C:/x.srt"):
            reply = answer(db, "SUBTITLE FILE " + path)
            check(reply.startswith("ERR") and "rejected" in reply, "SUBTITLE FILE %s: ERR, refused" % path, reply)
        reply = answer(db, "SUBTITLE FILE captions/talk.srt")
        check(reply.startswith("OK"), "SUBTITLE FILE with a path in the show: OK", reply)
        reply = answer(db, "SUBTITLE CLEAR")
        check(reply.startswith("OK"), "SUBTITLE CLEAR on the selected cue: OK", reply)
    print("remote answers: %s" % ("%d FAILED" % failures if failures else "all cases pass"))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
