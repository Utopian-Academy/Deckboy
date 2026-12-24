#!/usr/bin/env python3
"""Undo puts back edits, never the live show.

Edits must not change the cue the operator meant to play (the 24 October
edges audit, F12 and F13), checked against the real app on a private desktop:

1. A cue waiting out its pre-wait fired the WRONG cue after an Undo that put
   a deleted cue back above it: the wait remembered a row, not the cue.
2. An Undo stopped a running recording (starting one adds an output, and the
   restored step had no such output); Redo then began a second file.
3. A deck layered onto an output after the restored step dropped off it.
4. Every fader went back to where it stood at the restored step: the
   crossfader jumped to the other playlist, a KILL came back up (12-23).
5. FINDTAKE re-used old search result row numbers after a cue was removed
   or renamed; it could put a different cue on air.

    py -3 tools/check_undo_live.py --exe build/windows/Release/Deckboy.exe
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
from example_show_runtime import Runtime  # noqa: E402

SEED = "update_check\t0\nui_sounds\t0\nui_scale\t1.0\n"
fails = []


def note(name, ok, info=""):
    print("  %-62s %s" % (name, "ok" if ok else "FAIL  " + str(info)), flush=True)
    if not ok:
        fails.append(name)


def clips(folder):
    out = []
    for colour, freq in (("red", 440), ("lime", 880), ("blue", 1320)):
        path = folder / f"{colour}.mp4"
        subprocess.run(["ffmpeg", "-y", "-v", "error", "-f", "lavfi", "-i", f"color=c={colour}:s=640x360:r=25:d=24",
                        "-f", "lavfi", "-i", f"sine=f={freq}:r=48000:d=24", "-c:v", "libx264",
                        "-pix_fmt", "yuv420p", "-c:a", "aac", "-shortest", str(path)], check=True)
        out.append(path)
    return out


def show(work, name):
    folder = work / name
    folder.mkdir(parents=True)
    path = folder / "show.deckboy"
    path.write_text(SEED, encoding="utf8")
    return folder, path


def state(db):
    return json.loads(db.send("STATUS JSON"))


def pending_keeps_its_cue(exe, work, media):
    folder, path = show(work, "pending")
    extra = tuple(x for p in media for x in ("--import", str(p)))
    with Runtime(exe, folder / "run", path, extra=extra) as db:
        db.commands("SELECT 1", "LOOP ON", "TAKE", "OUTPUT ON", "VIDEO 640x360", "SELECT 2")
        db.send("DELETE")                       # lime goes; blue becomes row 2
        db.commands("SELECT 2", "PREWAIT 2.5")
        db.send("TAKE")                         # blue waits 2.5 s
        undo = db.send("UNDO")                  # lime comes back above it
        time.sleep(3.2)
        deck = state(db)["decks"][0]
    note("Undo during a pre-wait is accepted", undo.startswith("OK"), undo)
    note("...and the cue asked for (blue) is what goes live", deck.get("cue") == "blue", deck.get("cue"))


def findtake_resolves_live_list(exe, work):
    folder, path = show(work, "findtake")
    with Runtime(exe, folder / "run", path) as db:
        def live_cue():
            deck = state(db)["decks"][0]
            return deck.get("cue") if deck.get("active", 0) > 0 else None

        for i, (pattern, name) in enumerate((("full-red", "findtest-red"),
                                             ("full-white", "findtest-target"),
                                             ("full-blue", "findtest-blue")), 1):
            db.commands("PATTERN ADD " + pattern, "SELECT " + str(i), "RENAME " + name)
        db.commands("SELECT 1", "LOOP ON", "TAKE", "FIND findtest-target", "RENAME findtest-renamed")
        try:
            no_match = db.send("FINDTAKE findtest-target")
        except RuntimeError as error:
            no_match = str(error)
        time.sleep(0.3)
        live = live_cue()
        note("FINDTAKE of a renamed search hit is refused, red stays on air",
             "=> ERR" in no_match and live == "findtest-red", (no_match, live))
        db.commands("SELECT 2", "RENAME findtest-target", "FIND findtest-target")
        db.send("DELETE")   # target's old row is now blue
        try:
            no_match = db.send("FINDTAKE findtest-target")
        except RuntimeError as error:
            no_match = str(error)
        time.sleep(0.3)
        live = live_cue()
        note("FINDTAKE of a deleted search hit is refused",
             "=> ERR" in no_match, no_match)
        note("...and the cue already on air stays red", live == "findtest-red", live)
        db.send("UNDO")
        db.send("FINDTAKE findtest-target")
        time.sleep(0.3)
        live = live_cue()
        note("undo restores the target and FINDTAKE finds it again",
             live == "findtest-target", live)
        db.commands("FIND findtest-blue", "DELETE")  # last row -- stale index was out of range
        try:
            no_match = db.send("FINDTAKE findtest-blue")
        except RuntimeError as error:
            no_match = str(error)
        live = live_cue()
        note("FINDTAKE of a deleted last row is refused, desk stays live",
             "=> ERR" in no_match and live == "findtest-target", (no_match, live))


def recording_survives_undo(exe, work, media):
    folder, path = show(work, "recording")
    with Runtime(exe, folder / "run", path, extra=("--import", str(media[0]))) as db:
        db.commands("SELECT 1", "LOOP ON", "TAKE", "OUTPUT ON", "VIDEO 640x360", "RECFORMAT 640x360 25")
        db.send("PATTERN ADD full-white")
        db.commands("SELECT 1", "SELECT 2")
        deleted = db.send("DELETE")             # the edit Undo will restore
        db.send("RECORD START")
        time.sleep(2)
        before = state(db)["outputCount"]
        undo = db.send("UNDO")
        time.sleep(1.5)
        after = state(db)["outputCount"]
        redo = db.send("REDO")
        time.sleep(1.5)
        redone = state(db)["outputCount"]
        db.send("RECORD STOP")
        time.sleep(1.0)
    files = sorted((path.parent / "recordings").glob("*.mp4"))
    note("the setup edit and Undo/Redo are accepted",
         deleted.startswith("OK") and undo.startswith("OK") and redo.startswith("OK"), (deleted, undo, redo))
    note("Undo and Redo leave the recording output in place", before == after == redone, (before, after, redone))
    note("...and the take is one file, not two", len(files) == 1, [f.name for f in files])
    if len(files) == 1:
        seconds = float(subprocess.run(["ffprobe", "-v", "error", "-show_entries", "format=duration",
                                        "-of", "csv=p=0", str(files[0])], capture_output=True,
                                       text=True).stdout.strip() or 0)
        note("...covering the whole take (about 5 s)", seconds >= 4.5, f"{seconds:.2f} s")


def mean_rgb(path):
    """Mean R, G, B of an image, measured by ffmpeg (no Pillow on CI)."""
    raw = subprocess.run(["ffmpeg", "-v", "error", "-i", str(path), "-vf", "scale=1:1:flags=area",
                          "-f", "rawvideo", "-pix_fmt", "rgb24", "-"], capture_output=True).stdout
    return list(raw[:3]) if len(raw) >= 3 else [255, 255, 255]


def brightness(db, path):
    """Mean brightness (0-255) of what output 1 is showing."""
    db.snapshot(path, output=True)
    return sum(mean_rgb(path)) / 3.0


def layer_survives_undo(exe, work):
    folder, path = show(work, "routing")
    with Runtime(exe, folder / "run", path) as db:
        db.commands("PATTERN ADD full-white", "TAKE", "DECKADD", "DECK 2", "PATTERN ADD full-black", "TAKE")
        db.send("PATTERN ADD smpte-bars")
        db.commands("SELECT 1", "SELECT 2")
        db.send("DELETE")                       # the edit Undo will restore
        # Black from deck 2 layered over deck 1's white, after that edit.
        db.commands("OUTPUT SELECT 1", "VIDEO OUTPUT ASSIGN", "OUTPUT ON", "VIDEO 640x360")
        time.sleep(0.8)
        before = brightness(db, folder / "before.bmp")
        undo = db.send("UNDO")
        time.sleep(0.8)
        after = brightness(db, folder / "after.bmp")
    note("the layer (black over white) is on the output to begin with", before < 20, f"{before:.0f}")
    note("...and Undo leaves it there", undo.startswith("OK") and after < 20, (undo, f"{after:.0f}"))


def faders_survive_undo(exe, work):
    folder, path = show(work, "faders")
    with Runtime(exe, folder / "run", path) as db:
        db.commands("PATTERN ADD full-white", "DECKADD", "DECK 2", "PATTERN ADD full-black", "DECK 1", "SELECT 1")
        renamed = db.send("RENAME opener")     # the edit Undo will take back
        db.commands("VJ ON", "VJ MIX 0.75", "VJ SOUND CUT", "VJ BPM 131", "DECKEQ LOW KILL", "DECKEQ HIGH 3",
                    "MASTERVOL 40", "DIMMER 60")
        time.sleep(1.5)
        asks = ("VJ STATUS", "DECKEQ STATUS", "STATUS JSON")
        keep = ("masterVolume", "masterDimmer")

        def levels():
            out = [db.send(a).strip() for a in asks[:2]]
            now = json.loads(db.send(asks[2]))
            return out + [now.get(k) for k in keep]
        before = levels()
        undo = db.send("UNDO")
        time.sleep(1.0)
        after = levels()
        name = state(db)["decks"][0].get("selectedCue", "")
    note("the rename and its Undo are accepted", renamed.startswith("OK") and undo.startswith("OK"), (renamed, undo, name))
    note("the crossfader, EQ, tempo and master stand where they were moved to",
         "KILL" in before[1] and before == after, [x for x in zip(before, after) if x[0] != x[1]] or before)


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--exe", default=str(ROOT / "build/windows/Release/Deckboy.exe"))
    args = ap.parse_args()
    exe = Path(args.exe).resolve()
    work = Path(tempfile.mkdtemp(prefix="deckboy-undo-live-"))
    media = clips(work)
    print("check: Undo puts back edits, not the live show\n")
    pending_keeps_its_cue(exe, work, media)
    findtake_resolves_live_list(exe, work)
    recording_survives_undo(exe, work, media)
    layer_survives_undo(exe, work)
    faders_survive_undo(exe, work)
    print()
    print("%d FAILED" % len(fails) if fails else "all ok")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
