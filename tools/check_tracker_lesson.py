#!/usr/bin/env python3
"""The tracker lessons, card by card, with pictures and a before-and-after clip.

WHY THIS EXISTS. James, 2026-12-22, on the Deckboy Collage demo song:
"this will be part of the new lesson teaching the tracker?" The lesson plays
the song, swaps the tune's player with one digit, writes a note, and plays the
pattern again. check_lessons.py walks every lesson with SHOW ME; this one
keeps a picture of each card for a person to look at, checks that the swap and
the note landed in the song itself, and renders the first pattern before and
after them, so the difference can be heard as well as read.

The second lesson, The mixer (trackermix), is walked the same way: a low pass
on the bass's strip, J for its frequency, a kaleidoscope on its picture, and
J written in pattern 01, each read back from the song, and the first two
patterns rendered before and after.

    python tools/check_tracker_lesson.py --exe build/Deckboy --out build/tracker-music
"""
import argparse
import os
import re
import shutil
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
    print("  %-60s %s" % (name, "ok" if ok else "FAIL  " + str(info)[:240]), flush=True)
    if not ok:
        fails.append(name)


def step_of(db):
    reply = db.send("TUTORIAL STATUS")
    found = re.search(r"step (\d+) of (\d+) (.*?)(?: says:|$)", reply)
    return (int(found.group(1)), int(found.group(2)), reply) if found else (None, None, reply)


def wait_file(path, seconds=20.0, min_size=1000):
    deadline = time.monotonic() + seconds
    last = -1
    while time.monotonic() < deadline:
        if path.exists() and path.stat().st_size >= min_size:
            size = path.stat().st_size
            if size == last:
                return True
            last = size
        time.sleep(0.4)
    return False


def snap(db, out, name):
    bmp = out / (name + ".bmp")
    if bmp.exists():
        bmp.unlink()
    db.send("UISNAP %s" % bmp)
    if not wait_file(bmp, 10.0):
        return None
    try:
        from PIL import Image
        png = bmp.with_suffix(".png")
        Image.open(bmp).save(png)
        bmp.unlink()
        return png
    except Exception:  # noqa: BLE001 -- a picture for people, never the verdict
        return bmp


def pattern_line(song, row):
    """One row of pattern 00 from MUSIC SONG's reply ("RR | C-4 01 40 ... | ...")."""
    m = re.search(r"(?:^|// )%02X \| ([^|/]*)" % row, song)
    return m.group(1).strip() if m else ""


def wait_loaded(db, seconds=60.0):
    """Every instrument's clip read: a render refuses while one is still loading."""
    deadline = time.monotonic() + seconds
    reply = ""
    while time.monotonic() < deadline:
        reply = db.send("MUSIC LOADED")
        m = re.search(r"loaded=(\d+) failed=(\d+) of (\d+)", reply)
        if m and int(m.group(1)) + int(m.group(2)) == int(m.group(3)) and int(m.group(3)) > 0:
            return m.group(2) == "0", reply
        time.sleep(0.5)
    return False, reply


def render(db, out, name, ffmpeg, seconds=7, size="540x960"):
    path = out / (name + ".mp4")
    if path.exists():
        path.unlink()
    wait_loaded(db)
    db.send("MUSIC RENDER %s %s %s" % (path, seconds, size))
    deadline = time.monotonic() + 300
    status = ""
    while time.monotonic() < deadline:
        status = db.send("MUSIC")
        if 'render="rendered' in status or 'render="failed' in status:
            break
        time.sleep(0.5)
    ok = 'render="rendered' in status and wait_file(path, 10.0, 20000)
    return path if ok else None


def bass_line(song, pattern, row):
    """The Bass channel (the third) of one row, from MUSIC SONG's reply."""
    part = song.split("=== PATTERN %02X ===" % pattern, 1)
    if len(part) < 2:
        return ""
    m = re.search(r"(?:^|// )%02X \| [^|]*\|[^|]*\| ([^|/]*)" % row, part[1].split("=== PATTERN", 1)[0])
    return m.group(1).strip() if m else ""


def walk(db, out, prefix, renders, after=None):
    """Every card with SHOW ME, a picture of each; renders[step] runs on arriving
    there, after[step] once SHOW ME has passed it."""
    step, count, reply = step_of(db)
    while step is not None:
        time.sleep(3.0)
        _, _, reply = step_of(db)
        words = re.search(r"step \d+ of \d+ ((?:[A-Z0-9'!.+]+ ?)+)", reply)
        title = re.sub(r"[^a-z0-9]+", "-", words.group(1).lower()).strip("-") if words else ""
        snap(db, out, "%s-%02d-%s" % (prefix, step, title or "card"))
        if step in renders:
            renders[step]()
        if step == count:
            break
        db.send("TUTORIAL SHOWME")
        deadline = time.monotonic() + 8
        now = step
        while time.monotonic() < deadline and now == step:
            time.sleep(0.2)
            now, _, reply = step_of(db)
        note("%s: step %d passes by what SHOW ME did" % (prefix, step), now == step + 1, reply)
        if now == step:
            break
        if after and step in after:
            after[step]()
        step = now
    return step, count


def mixer(db, out, ffmpeg):
    print("check: the mixer lesson, card by card")
    db.send("LESSONS START trackermix")
    step, count, reply = step_of(db)
    note("the mixer lesson starts on step 1 of 8", step == 1 and count == 8, reply)
    ok, reply = wait_loaded(db)
    note("its song's clips are read", ok, reply)
    took = {}

    def before():
        if ffmpeg:
            took["before"] = render(db, out, "mixer-before", ffmpeg, 14)

    def playing():
        time.sleep(3.0)   # past row 20 (2.1 s in), where the filter opens
        snap(db, out, "mixer-07-playing")

    step, count = walk(db, out, "mixer", {2: before}, {7: playing})
    note("the mixer lesson reaches its last card", step == count, step)
    song = db.send("MUSIC SONG")
    chain, knobs, picture = db.send("MUSIC FX 3"), db.send("MUSIC KNOB 3"), db.send("MUSIC PIC 3")
    note("the bass's strip has a low pass", "lpf" in chain, chain[:300])
    note("J turns its frequency", "J:fx1.a" in knobs, knobs[:300])
    note("the bass's picture has a kaleidoscope", "kaleidoscope" in picture, picture[:300])
    note("J20 on row 00 of pattern 01", bass_line(song, 1, 0).endswith("J20"), bass_line(song, 1, 0))
    note("JFF on row 20 of pattern 01", bass_line(song, 1, 0x20).endswith("JFF"), bass_line(song, 1, 0x20))
    if ffmpeg:
        db.send("MUSIC STOP")
        after = render(db, out, "mixer-after", ffmpeg, 14)
        ok = bool(took.get("before") and after)
        note("the first two patterns rendered before and after", ok, (took.get("before"), after))
        if ok:
            joined = out / "mixer-before-and-after.mp4"
            run = subprocess.run([ffmpeg, "-nostdin", "-loglevel", "error", "-y", "-i", str(took["before"]), "-i",
                                  str(after), "-filter_complex", "[0:v][0:a][1:v][1:a]concat=n=2:v=1:a=1[v][a]",
                                  "-map", "[v]", "-map", "[a]", "-c:v", "libx264", "-pix_fmt", "yuv420p", "-c:a", "aac",
                                  str(joined)], capture_output=True, text=True)
            note("...joined into one clip", run.returncode == 0 and joined.exists(), run.stderr[-300:])
    db.send("TUTORIAL EXIT")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--exe", required=True)
    parser.add_argument("--out", default="tracker-music")
    args = parser.parse_args()
    out = Path(args.out).resolve()
    out.mkdir(parents=True, exist_ok=True)
    ffmpeg = shutil.which("ffmpeg")
    work = Path(tempfile.mkdtemp(prefix="deckboy-tracker-lesson-"))
    try:
        folder = work / "show"
        folder.mkdir()
        show = folder / "show.deckboy"
        show.write_text(SEED, encoding="utf8")
        with Runtime(os.path.abspath(args.exe), folder / "run", show, karasoka_declined=True) as db:
            time.sleep(1.0)
            print("check: the tracker lesson, card by card")
            db.send("LESSONS START tracker")
            step, count, reply = step_of(db)
            note("the tracker lesson starts on step 1", step == 1 and count == 7, reply)
            song = db.send("MUSIC SONG")
            note("its practice show holds the Deckboy Collage", "Deckboy Collage" in song, song[:200])
            note("...with the tune's instrument named once, on row 00",
                 pattern_line(song, 0).startswith("A-3 01") and pattern_line(song, 3).startswith("E-4 .."),
                 (pattern_line(song, 0), pattern_line(song, 3)))
            ok, reply = wait_loaded(db)
            note("every clip of the song is read", ok, reply)
            if ffmpeg:
                # The whole song as Deckboy renders it: the site's clip.
                whole = render(db, out, "deckboy-collage-song", ffmpeg, 0, "720x1280")
                note("the whole song renders to a file", bool(whole), whole)
            before = None
            while step is not None:
                time.sleep(3.0)   # the teachers' lines type themselves out
                _, _, reply = step_of(db)
                words = re.search(r"step \d+ of \d+ ((?:[A-Z0-9'!.]+ ?)+)", reply)
                title = re.sub(r"[^a-z0-9]+", "-", words.group(1).lower()).strip("-") if words else ""
                snap(db, out, "lesson-%02d-%s" % (step, title or "card"))
                if step == 4 and ffmpeg:
                    before = render(db, out, "lesson-before", ffmpeg)
                if step == count:
                    break
                db.send("TUTORIAL SHOWME")
                deadline = time.monotonic() + 8
                now = step
                while time.monotonic() < deadline and now == step:
                    time.sleep(0.2)
                    now, _, reply = step_of(db)
                note("step %d passes by what SHOW ME did" % step, now == step + 1, reply)
                if now == step:
                    break
                if step in (3, 6):
                    time.sleep(2.5)   # the song, then the new version, playing
                    snap(db, out, "lesson-%02d-playing" % step)
                step = now
            song = db.send("MUSIC SONG")
            note("the swap is in the song: row 00 plays instrument 05", pattern_line(song, 0).startswith("A-3 05"),
                 pattern_line(song, 0))
            note("the new note is in the song: row 3B is E-5", pattern_line(song, 0x3B).startswith("E-5"),
                 pattern_line(song, 0x3B))
            if ffmpeg:
                after = render(db, out, "lesson-after", ffmpeg)
                note("the first pattern rendered before and after", bool(before and after), (before, after))
                if before and after:
                    joined = out / "lesson-before-and-after.mp4"
                    run = subprocess.run([ffmpeg, "-nostdin", "-loglevel", "error", "-y", "-i", str(before), "-i",
                                          str(after), "-filter_complex",
                                          "[0:v][0:a][1:v][1:a]concat=n=2:v=1:a=1[v][a]", "-map", "[v]", "-map", "[a]",
                                          "-c:v", "libx264", "-pix_fmt", "yuv420p", "-c:a", "aac", str(joined)],
                                         capture_output=True, text=True)
                    note("...joined into one clip", run.returncode == 0 and joined.exists(), run.stderr[-300:])
            db.send("TUTORIAL EXIT")
            time.sleep(1.0)
            mixer(db, out, ffmpeg)
    finally:
        shutil.rmtree(work, ignore_errors=True)
    print()
    print("%d failed" % len(fails) if fails else "all passed")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
