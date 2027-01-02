"""SPIN: an oscillator on an angle turns it round and round with no jump.

James 2026-12-04: "i wish lfos could allow say, a parameter like rotation to
loop seamlessly". In a running desk:
  - GEOLFO ROTATION SPIN sets the picture's rotation turning (a saw at full
    depth over the full swing), LEFT the other way (a ramp);
  - GEOLFO on anything that is not the rotation refuses SPIN;
  - FX LFO <n> <slot> SPIN works on an effect parameter that is an angle
    (Kaleidoscope's rotation) and is refused on one that is not (its wedges);
  - the inspector draws SPIN RIGHT / SPIN LEFT under such an oscillator
    (a picture is saved for a person to look at; pass --keep).
The arithmetic (a spinning angle never jumps across the wrap) is in --smoke.

    py -3 tools/check_lfo_spin.py --exe build/windows/Release/Deckboy.exe [--keep DIR]
"""
import argparse
import shutil
import sys
import tempfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
from check_geometry_sweep import quick_ids  # noqa: E402
from example_show_runtime import Runtime  # noqa: E402

fails = []


def note(name, ok, info=""):
    print("  %-66s %s" % (name, "ok" if ok else "FAIL  " + str(info)), flush=True)
    if not ok:
        fails.append(name)


def ask(db, command):
    """A reply, an ERR included (Runtime.send raises on one)."""
    try:
        return db.send(command)
    except RuntimeError as e:
        return str(e).split(" => ", 1)[-1]


def run(exe, work, show, keep, scroll="1200"):
    with Runtime(exe, work / "run", show, extra=("--inspector-scroll", scroll)) as db:
        reply = db.send("PATTERN ADD checkerboard")
        note("a pattern cue to turn", reply.startswith("OK"), reply)
        reply = db.send("GEOLFO ROTATION SPIN")
        note("GEOLFO ROTATION SPIN is accepted", reply.startswith("OK") and "right" in reply, reply)
        reply = db.send("GEOLFO")
        note("and the rotation is moving on a saw", "rotation saw" in reply, reply)
        reply = db.send("GEOLFO ROTATION SPIN LEFT")
        note("SPIN LEFT turns it the other way (a ramp)",
             reply.startswith("OK") and "rotation ramp" in db.send("GEOLFO"), reply)
        reply = ask(db, "GEOLFO X SPIN")
        note("SPIN on a sideways move is refused", reply.startswith("ERR"), reply)
        reply = db.send("FX ADD kaleidoscope")
        note("a Kaleidoscope on the cue", reply.startswith("OK"), reply)
        reply = db.send("FX LFO 1 B SPIN")
        note("FX LFO 1 B SPIN turns its rotation", reply.startswith("OK") and "spinning right" in reply, reply)
        reply = ask(db, "FX LFO 1 A SPIN")
        note("FX LFO 1 A SPIN (the wedges, not an angle) is refused", reply.startswith("ERR"), reply)
        reply = ask(db, "FX LFO 1 B SPIN SIDEWAYS")
        note("a way that is not RIGHT or LEFT is refused", reply.startswith("ERR"), reply)
        if keep:
            # Open GEOMETRY and EFFECTS so both oscillators show.
            ids = quick_ids()
            ask(db, "QUICK %d" % ids["CueSectionGeometryToggle"])
            ask(db, "QUICK %d" % ids["CueSectionEffectsToggle"])
            time.sleep(1.0)
            shot = Path(keep) / "lfo_spin_inspector.png"
            reply = db.send("UISNAP %s" % shot)
            for _ in range(50):
                if shot.exists():
                    break
                time.sleep(0.1)
            note("a picture of the inspector for a person to look at", shot.exists(), reply)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--exe", default=str(ROOT / "build/windows/Release/Deckboy.exe"))
    ap.add_argument("--keep", default="")
    ap.add_argument("--scroll", default="1200", help="how far down the inspector the picture is taken")
    args = ap.parse_args()
    work = Path(tempfile.mkdtemp(prefix="deckboy-lfo-spin-"))
    try:
        show = work / "show" / "empty.deckboy"
        show.parent.mkdir(parents=True)
        show.write_text("", encoding="utf-8")
        run(args.exe, work, show, args.keep, args.scroll)
    finally:
        shutil.rmtree(work, ignore_errors=True)
    print("lfo spin: %s" % ("all pass" if not fails else "%d FAILED" % len(fails)))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
