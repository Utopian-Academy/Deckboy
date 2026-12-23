#!/usr/bin/env python3
"""End action GOTO: the cue it names plays next, and never any other.

The manual listed Goto with the end actions and the app had none: the goto
target was a row of its own a section further down, used only by an end action
of auto next, so on a new cue (which holds its last frame) a target did nothing
at all (discussion #63). Walked here, against the real app:

  * goto plays its target, by number and by id, for a clip, a sound and a still
  * auto next still follows a target, as it did in every show made before this
  * hold with a target holds, and setting one there says what else it needs
  * goto with no target, or one that is gone, keeps its last picture up, says
    so in the show log and is on the CHECK list; the next cue does not play
  * X reaches goto, and the show file keeps it

    py -3 tools/check_goto_end.py --exe build/windows/Release/Deckboy.exe
"""
import argparse
import json
import subprocess
import sys
import tempfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
from check_alpha_clip import read_bmp  # noqa: E402
from example_show_runtime import Runtime  # noqa: E402

fails = []


def note(name, ok, info=""):
    print("  %-66s %s" % (name, "ok" if ok else "FAIL  " + str(info)), flush=True)
    if not ok:
        fails.append(name)


def deck(db):
    return json.loads(db.send("STATUS JSON"))["decks"][0]


def media(folder):
    """Four clips and a sound, a second each."""
    out = []
    for i, colour in enumerate(("red", "lime", "blue", "white")):
        path = folder / f"{colour}.mp4"
        subprocess.run(["ffmpeg", "-y", "-v", "error", "-f", "lavfi", "-i", f"color=c={colour}:s=320x180:r=25:d=1",
                        "-c:v", "libx264", "-pix_fmt", "yuv420p", str(path)], check=True)
        out.append(path)
    tone = folder / "tone.wav"
    subprocess.run(["ffmpeg", "-y", "-v", "error", "-f", "lavfi", "-i", "sine=f=440:r=48000:d=1", str(tone)], check=True)
    return out + [tone]


def play(db, cue, seconds=2.4, snap=None, until=None):
    """Take a cue: what was on air, in order, until well after it ended.

    until: stop once that cue is on air. A sound's clock is its device's, and
    the dummy device on a busy runner can take several times the length."""
    db.send(f"SELECT {cue}")
    db.send("TAKE")
    seen = []
    deadline = time.monotonic() + seconds
    while time.monotonic() < deadline:
        active = deck(db)["active"]
        if not seen or seen[-1] != active:
            seen.append(active)
        if until and active == until:
            break
        time.sleep(0.05)
    if snap:
        db.snapshot(snap, output=True)
    db.send("STOP")
    return seen


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--exe", default=str(ROOT / "build/windows/Release/Deckboy.exe"))
    args = ap.parse_args()
    work = Path(tempfile.mkdtemp(prefix="deckboy-goto-"))
    show = work / "show.deckboy"
    show.write_text("update_check\t0\nui_sounds\t0\nui_scale\t1.0\n", encoding="utf8")
    print("check: end action goto\n")
    files = media(work)
    extra = tuple(x for p in files for x in ("--import", str(p)))
    with Runtime(Path(args.exe).resolve(), work / "run", show, extra) as db:
        deadline = time.monotonic() + 20
        while True:                       # the imports land one by one
            try:
                db.send(f"SELECT {len(files)}")
                break
            except RuntimeError:
                if time.monotonic() > deadline:
                    raise
                time.sleep(0.3)
        log = work / "run" / "state" / "deckboy-show.log"

        def missed():
            return log.read_text(encoding="utf8", errors="replace").count("GOTO MISSED") if log.exists() else 0

        db.send("SELECT 4")
        db.send("CUEIDSHORT Q12")
        for i in (2, 3, 4):               # what is gone to stays up
            db.send(f"SELECT {i}")
            db.send("ENDACTION HOLD")

        # Before Goto was a choice: a target, and an end action that uses it or not.
        db.send("SELECT 1")
        db.send("CUEGOTO 3")
        seen = play(db, 1)
        note("a new cue holds, so a target alone goes nowhere", seen[-1] == 1, seen)
        db.send("SELECT 1")
        db.send("ENDACTION NEXT")
        seen = play(db, 1)
        note("auto next follows a target, as before", seen[-1] == 3 and 2 not in seen, seen)

        db.send("SELECT 1")
        db.send("ENDACTION GOTO")
        seen = play(db, 1)
        note("goto plays its target, not the next cue", seen[-1] == 3 and 2 not in seen, seen)
        db.send("SELECT 1")
        db.send("ENDACTION GOTO Q12")
        seen = play(db, 1)
        note("ENDACTION GOTO Q12 sets both, and finds a cue by its id", seen[-1] == 4 and 2 not in seen, seen)

        db.send("SELECT 5")
        db.send("ENDACTION GOTO 2")
        seen = play(db, 5, 20, until=2)
        note("a sound goes to its target", seen == [5, 2], seen)
        db.send("PATTERN ADD checkerboard")
        db.send("SELECT 6")
        db.send("DURATION 1")
        db.send("ENDACTION GOTO 2")
        seen = play(db, 6)
        note("a still with a duration goes to its target", seen[-1] == 2, seen)

        # Nowhere to go.
        db.send("SELECT 1")
        db.send("CUEGOTO Q99")
        db.commands("OUTPUT ON", "VIDEO 640x360")
        before = missed()
        held = work / "held.bmp"
        seen = play(db, 1, snap=held)
        note("goto a cue that is gone: the next cue does not play", seen == [1], seen)
        w, h, pixel = read_bmp(held)
        red = pixel(w // 2, h // 2)
        note("...and its last picture stays on the output", red[0] > 150 and max(red[1:]) < 90, red)
        note("...and the show log says so, once", missed() == before + 1, missed() - before)
        problems = db.send("CHECK")
        note("...and CHECK lists it", 'goto "Q99" matches no cue' in problems, problems)
        db.send("SELECT 1")
        db.send("CUEGOTO")                # asks; the target stands
        db.send("ENDACTION STOP")
        db.send("ENDACTION GOTO")
        note("choosing goto keeps the target it had", 'goto "Q99" matches no cue' in db.send("CHECK"))

        db.send("SELECT 2")
        db.send("ENDACTION NEXT")
        db.send("KEY X")                  # after auto next comes goto
        problems = db.send("CHECK")
        note("X reaches goto; with no target CHECK asks for one", "goto, with no target" in problems, problems)
        seen = play(db, 2)
        note("goto with no target: the next cue does not play", seen == [2], seen)
        db.send("SELECT 2")
        db.send("KEY X")
        note("X goes round to the start after goto", "goto, with no target" not in db.send("CHECK"))
        db.send("SELECT 1")
        db.send("CUEGOTO 3")
        db.saved()
        text = show.read_text(encoding="utf8", errors="replace")
        note("the show file keeps goto", "\tgoto\t" in text)
    print()
    print("%d FAILED" % len(fails) if fails else "all ok")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
