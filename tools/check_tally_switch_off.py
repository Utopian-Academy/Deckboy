#!/usr/bin/env python3
"""The "When taken off air" row in Settings > Control changes the setting.

The row sent one action id (752) and its handler listened for another (728),
so a click on it did nothing from 0.99.4xx until the fix. Clicked as an
operator clicks it: Settings, the Control tab, the row. Each click cycles the
choice and says so (a toast); four clicks are four changes.

    python tools/check_tally_switch_off.py --exe build/windows/Release/Deckboy.exe
"""
import argparse
import re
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


def click(db, *labels):
    """Press the first of these buttons that exists, by its label, and click it."""
    for label in labels:
        try:
            found = re.search(r"at (-?\d+),(-?\d+) (\d+)x(\d+)", db.send("PRESS " + label))
        except RuntimeError:
            continue
        db.send("PRESS OFF")
        if found:
            x, y, w, h = map(int, found.groups())
            db.send("CLICK %d %d" % (x + w // 2, y + h // 2))
            time.sleep(0.5)
            return True
    return False


def toasts(db):
    m = re.search(r"toasts=(\d+)", db.send("DROPTEST"))
    return int(m.group(1)) if m else None


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--exe", default=str(ROOT / "build/windows/Release/Deckboy.exe"))
    args = ap.parse_args()
    work = Path(tempfile.mkdtemp(prefix="deckboy-tally-off-"))
    # A copy: the desk saves into the show it runs, and the starter pack in
    # the checkout is what the later checks copy from.
    shutil.copytree(SHOW.parent, work / "show")
    with Runtime(args.exe, work / "run", work / "show" / SHOW.name) as db:
        time.sleep(2.0)
        check(click(db, "SETTINGS", "SETUP", "MENU"), "the settings window opens")
        check(click(db, "CONTROL"), "its Control tab opens")
        before = toasts(db)
        clicked = [click(db, "tally_switch_off") for _ in range(4)]
        after = toasts(db)
        check(all(clicked), "the \"When taken off air\" row is there to click", clicked)
        check(before is not None and after is not None and after - before == 4,
              "each click changes the choice and says so", (before, after))
    print("tally switch-off row: %s" % ("%d FAILED" % failures if failures else "all cases pass"))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
