#!/usr/bin/env python3
"""The running order does what the manual and the inspector say it does.

Found by looking for more faults like discussion #63's goto: a control or a
promise that did nothing in some state. Walked here, against the real app:

  * a disarmed cue is stepped over by auto next, goto, a continue, SKIP and
    PREV, a clicker, a looping playlist and a sequence group. Each of them used
    to land on it, do nothing and stay there
  * a loop that has played its repeats, or was let out by DEVAMP, goes on to
    the next cue with hold off and keeps its last picture with hold on
  * repeats works on a picture and says so on a cue that has none; a number
    turns loop on
  * STOP fades a cue with a fade out, a second STOP cuts, PLAY brings it back,
    a TAKE goes ahead, and CLEAR never waits
  * no tip in the inspector or the transport names a key that does something else

    py -3 tools/check_running_order.py --exe build/windows/Release/Deckboy.exe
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
    print("  %-70s %s" % (name, "ok" if ok else "FAIL  " + str(info)), flush=True)
    if not ok:
        fails.append(name)


def deck(db):
    return json.loads(db.send("STATUS JSON"))["decks"][0]


def wait_for(test, seconds):
    deadline = time.monotonic() + seconds
    while time.monotonic() < deadline:
        if test():
            return True
        time.sleep(0.05)
    return False


def media(folder):
    out = []
    for name, colour, length in (("red", "red", 1), ("green", "lime", 1), ("blue", "blue", 1), ("long", "white", 60)):
        path = folder / f"{name}.mp4"
        subprocess.run(["ffmpeg", "-y", "-v", "error", "-f", "lavfi", "-i", f"color=c={colour}:s=320x180:r=25:d={length}",
                        "-c:v", "libx264", "-pix_fmt", "yuv420p", str(path)], check=True)
        out.append(path)
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--exe", default=str(ROOT / "build/windows/Release/Deckboy.exe"))
    args = ap.parse_args()
    work = Path(tempfile.mkdtemp(prefix="deckboy-order-"))
    show = work / "show.deckboy"
    show.write_text("update_check\t0\nui_sounds\t0\nui_scale\t1.0\n", encoding="utf8")
    print("check: the running order\n")
    files = media(work)
    extra = tuple(x for p in files for x in ("--import", str(p)))
    with Runtime(Path(args.exe).resolve(), work / "run", show, extra) as db:
        def selectable(n):
            try:
                db.send(f"SELECT {n}")
                return True
            except RuntimeError:
                return False
        if not wait_for(lambda: selectable(len(files)), 20):
            raise RuntimeError("the clips did not import")
        db.send("PATTERN ADD checkerboard")   # cue 5, a picture with no end of its own
        RED, GREEN, BLUE, LONG, PICTURE = 1, 2, 3, 4, 5

        def reset():
            db.commands("STOP", "STOP", "PLAYLISTLOOP 0")
            for i in range(1, 6):
                db.commands(f"SELECT {i}", f"ARM {i}", "ENDACTION INHERIT", "CONTINUE OFF", "LOOPCOUNT 0", "LOOP 0",
                            "PAUSEATEND 1", "FADEOUT 0")
            db.commands(f"SELECT {PICTURE}", "DURATION 1", f"SELECT {RED}")

        def seen_from(cue, seconds, until=None):
            """What was on air, in order: [(cue, status)...]."""
            db.commands(f"SELECT {cue}", "TAKE")
            seen = []
            deadline = time.monotonic() + seconds
            while time.monotonic() < deadline:
                d = deck(db)
                now = (d["active"], d["status"])
                if not seen or seen[-1] != now:
                    seen.append(now)
                if until and now[0] == until:
                    break
                time.sleep(0.05)
            return seen

        def order(seen):
            return [c for i, (c, _) in enumerate(seen) if i == 0 or seen[i - 1][0] != c]

        # ── a disarmed cue ──
        for name, how in (("auto next", ["ENDACTION NEXT"]), ("goto", [f"ENDACTION GOTO {GREEN}"]),
                          ("continue, from end", ["CONTINUE FOLLOW"])):
            reset()
            db.commands(*how, f"DISARM {GREEN}")
            seen = seen_from(RED, 8, until=BLUE)
            note(f"{name} steps over a disarmed cue", order(seen) == [RED, BLUE], seen)
        reset()
        db.commands(f"DISARM {GREEN}", f"SELECT {RED}", "TAKE", "SKIP")
        note("SKIP steps over a disarmed cue", wait_for(lambda: deck(db)["active"] == BLUE, 4), deck(db)["active"])
        db.send("SKIPBACK")
        note("SKIPBACK steps back over it", wait_for(lambda: deck(db)["active"] == RED, 4), deck(db)["active"])
        db.send("KEY PageDown")
        note("a clicker steps over it", wait_for(lambda: deck(db)["active"] == BLUE, 4), deck(db)["active"])
        reset()
        db.commands("PLAYLISTLOOP 1", f"DISARM {LONG}", f"DISARM {PICTURE}", f"SELECT {BLUE}", "ENDACTION NEXT")
        seen = seen_from(BLUE, 8, until=RED)
        note("a looping playlist goes round past disarmed cues", order(seen) == [BLUE, RED], seen)
        reset()
        for i in range(1, 6):
            db.send(f"DISARM {i}")
        db.commands("ARM 1", f"SELECT {RED}", "ENDACTION NEXT")
        seen = seen_from(RED, 2.5)
        note("nothing armed to go to: it stays, and does not hang", order(seen) == [RED] and bool(db.send("PING")), seen)

        # ── a loop that ends ──
        reset()
        db.commands("PAUSEATEND 0", "LOOP 1", "TAKE", "DEVAMP")
        note("a devamped loop with hold off plays the next cue", wait_for(lambda: deck(db)["active"] == GREEN, 6), deck(db))
        reset()
        db.commands("PAUSEATEND 0", "LOOPCOUNT 2")
        begun = time.monotonic()
        seen = seen_from(RED, 10, until=GREEN)
        took = time.monotonic() - begun
        note("two repeats with hold off, then the next cue", order(seen) == [RED, GREEN] and took > 1.6, (took, seen))
        reset()
        db.send("LOOPCOUNT 2")
        seen = seen_from(RED, 4)
        note("two repeats with hold on, then it holds", order(seen) == [RED] and seen[-1][1] == "Paused", seen)
        reset()
        db.commands(f"SELECT {PICTURE}", "LOOPCOUNT 2")
        begun = time.monotonic()
        db.send("TAKE")
        ended = wait_for(lambda: deck(db)["status"] == "Paused", 8)
        took = time.monotonic() - begun
        note("a picture repeats too", ended and took > 1.6, (ended, took))
        db.send("MEMOCUE a note")
        try:
            answer = db.send("LOOPCOUNT 2")
        except RuntimeError as e:
            answer = str(e)
        note("LOOPCOUNT on a cue with no repeats says so", "no repeats" in answer, answer)

        # ── STOP ──
        reset()
        db.commands("OUTPUT ON", "VIDEO 640x360")
        shots = 0

        def light():
            nonlocal shots
            shots += 1
            path = db.snapshot(work / f"o{shots}.bmp", output=True)
            w, h, pixel = read_bmp(path)
            return max(pixel(w // 2, h // 2))

        def on_air(fade):
            db.commands(f"SELECT {LONG}", f"FADEOUT {fade}", "TAKE")
            wait_for(lambda: light() > 200, 10)

        on_air(4)
        db.send("STOP")
        begun = time.monotonic()
        levels = []
        while deck(db)["status"] == "Playing" and time.monotonic() - begun < 12:
            levels.append(light())
        took = time.monotonic() - begun
        middle = [v for v in levels if 40 < v < 215]
        note("STOP fades a cue with a fade out", len(middle) > 1 and middle == sorted(middle, reverse=True), levels)
        note("...over its own time, then it is stopped and dark", 3.5 < took < 9 and light() < 10, took)
        on_air(6)
        db.commands("STOP", "STOP")
        note("a second STOP cuts", deck(db)["status"] == "Stopped" and light() < 10, deck(db)["status"])
        on_air(6)
        db.send("STOP")
        time.sleep(0.8)
        db.send("PLAY")
        note("PLAY while it fades brings it back", wait_for(lambda: light() > 230, 4) and deck(db)["status"] == "Playing")
        db.send("STOP")
        db.commands(f"SELECT {RED}", "TAKE")
        note("a TAKE while it fades goes ahead", wait_for(lambda: deck(db)["active"] == RED and light() > 200, 5), deck(db))
        on_air(6)
        db.commands("CLEAR", "CLEAR")
        note("CLEAR does not wait for a fade", deck(db)["status"] != "Playing", deck(db)["status"])
        db.send("OUTPUT ON")
        on_air(0)
        db.send("STOP")
        note("STOP with no fade out cuts, as before", deck(db)["status"] == "Stopped" and light() < 10, deck(db)["status"])

        # ── groups ──
        reset()
        db.commands(f"CUEGROUP MAKE {RED} {BLUE}", "CUEGROUP MODE SEQUENCE")
        # the group's row is 1 now, and its cues 2, 3 and 4
        db.commands("DISARM 3", "SELECT 1")
        seen = seen_from(1, 8, until=4)
        note("a sequence group steps over its disarmed cue", 3 not in order(seen) and order(seen)[-1] == 4, seen)

        # ── tips that name a key ──
        db.commands("STOP", "SELECT 5")
        tips = db.send("QUICKLIST")
        wrong = [t for t in ("C - cycle cue color tag", "Left — skip", "Right — skip", "Home — skip") if t in tips]
        note("no tip names a key that does something else", not wrong and "skip forward 10s" in tips, wrong)

        # ── every playlist at once ──
        # a group in layers leaves its playlist with no cue of its own
        db.commands("STOP", "CUEGROUP MAKE 5 6", "CUEGROUP MODE LAYERS", "SELECT 5", "TAKE")   # the long clip over the picture
        wait_for(lambda: light() > 200, 5)
        paused = db.send("PAUSEALL"), db.send("PAUSEALL")
        resumed = db.send("RESUMEALL"), db.send("RESUMEALL")
        note("PAUSEALL and RESUMEALL reach a group in layers",
             all("1 deck" in one and "0 decks" in two for one, two in (paused, resumed)), (paused, resumed))
        up = light()
        said = db.send("STOPALL")
        note("STOPALL stops a group in layers", up > 200 and "1 deck" in said and wait_for(lambda: light() < 10, 3), (up, said, light()))
        db.commands("SELECT 6", "FADEOUT 6", "SELECT 5", "TAKE")
        wait_for(lambda: light() > 200, 5)
        db.send("STOPALL")
        time.sleep(1)
        fading = light()
        said = db.send("STOPALL")
        note("...with its fade out, and a second one cuts", fading > 20 and wait_for(lambda: light() < 10, 3), (fading, said, light()))
    print()
    print("%d FAILED" % len(fails) if fails else "all ok")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
