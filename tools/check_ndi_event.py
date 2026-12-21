#!/usr/bin/env python3
"""An NDI metadata trigger fires on its own switch, as text or as XML.

What the NDI receiver hands the desk is NDIEVENT <payload> (the listener's
thread enqueues exactly that), so this sends the same thing over the control
port: no NDI runtime is needed. Two faults it guards:

  - the XML parse was compiled out on Windows, so a Windows desk dropped
    every XML trigger (NDI metadata is XML);
  - NDI triggers went through the ATEM handler and did nothing unless the
    ATEM trigger was ALSO on.

    python tools/check_ndi_event.py --exe build/windows/Release/Deckboy.exe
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
    print("  %-60s %s%s" % (name, "ok" if ok else "FAIL", ("  " + str(detail)) if detail else ""), flush=True)
    failures += not ok


def selected(db):
    line = next((l for l in db.send("STATUS").splitlines() if l.startswith("DECK 1 ")), "")
    m = re.search(r"\bselected=(\d+)", line)
    return int(m.group(1)) if m else None


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--exe", default=str(ROOT / "build/windows/Release/Deckboy.exe"))
    args = ap.parse_args()
    work = Path(tempfile.mkdtemp(prefix="deckboy-ndi-event-"))
    # A copy: the desk saves into the show it runs, and the starter pack in
    # the checkout is what the later checks copy from.
    shutil.copytree(SHOW.parent, work / "show")
    with Runtime(args.exe, work / "run", work / "show" / SHOW.name) as db:
        time.sleep(1.5)
        db.send("DECK 1")
        db.send("ATEM OFF")

        def fire(payload):
            db.send("SELECT 1")
            time.sleep(0.2)
            db.send("NDIEVENT " + payload)
            time.sleep(0.3)
            return selected(db)

        db.send("NDITRIGGER OFF")
        check(fire("NEXT") == 1, "trigger off: an event does nothing", selected(db))
        db.send("NDITRIGGER ON")
        check(fire("NEXT") == 2, "plain text NEXT moves the selection, ATEM trigger off", selected(db))
        check(fire('<deckboy command="NEXT"/>') == 2, "XML attribute command=\"NEXT\" does too", selected(db))
        check(fire("<deckboy>NEXT</deckboy>") == 2, "XML element <deckboy>NEXT</deckboy> does too", selected(db))
        check(fire('<ndi_tally on_program="true" on_preview="false"/>') == 1,
              "an NDI tally message is not a trigger", selected(db))
        db.send("NDITRIGGER OFF")
    print("ndi event: %s" % ("%d FAILED" % failures if failures else "all cases pass"))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
