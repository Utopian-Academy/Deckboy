#!/usr/bin/env python3
"""Check Pro Player table controls and transport in an isolated, silent show.
The table keeps the operator's scroll across takes. Optional captures cover
dark and Virtual Boy at 1x and 1.5x; inspect those images separately.
"""
import argparse
import os
import re
import subprocess
import sys
import tempfile
import time

from PIL import Image, ImageChops

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import deckboy_testroot  # noqa: E402
from check_loop_seam import send  # noqa: E402

failures = 0
checks = 0


def check(ok, name, detail=""):
    global failures, checks
    checks += 1
    print("  %-56s %s" % (name, "ok" if ok else "FAIL  %s" % (detail,)), flush=True)
    if not ok:
        failures += 1


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--exe", default=os.path.join(HERE, "..", "build", "windows", "Release", "Deckboy.exe"))
    ap.add_argument("--port", type=int, default=5796)
    ap.add_argument("--artifacts", default="codex/pro-player-captures")
    args = ap.parse_args()
    artifacts = os.path.abspath(args.artifacts)
    os.makedirs(artifacts, exist_ok=True)
    exe = os.path.abspath(args.exe)
    port = args.port
    print("check: Pro Player table controls and transport\n")

    root = tempfile.mkdtemp(prefix="deckboy-pro_player-")
    os.makedirs(os.path.join(root, "data"), exist_ok=True)
    deckboy_testroot.populate(root)
    show = os.path.join(root, "pro_player.deckboy")
    with open(show, "w", encoding="utf-8") as f:
        f.write("title\tPro Player\nupdate_check\t0\n")
    env = dict(os.environ, DECKBOY_ROOT=root, DECKBOY_COMPANION_PORT=str(port), DECKBOY_HIDE_WINDOWS="1",
               DECKBOY_SURF_MOON_AGE="14.77", SDL_AUDIODRIVER="dummy")
    proc = subprocess.Popen([exe, show, "--ui-size", "2400", "1350"], env=env, cwd=os.path.dirname(exe),
                            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)

    def cmd(c):
        reply = send(port, c)
        if not reply.startswith("OK"):
            raise RuntimeError(c + ": " + reply)
        return reply

    def rows(notches):
        reply = cmd("WHEEL PRO %d" % notches)
        time.sleep(0.35)   # drawn once, which holds it at the ends
        reply = cmd("WHEEL PRO 0")
        m = re.search(r"pro_rows=(-?\d+)", reply)
        return int(m.group(1)) if m else None

    def state():
        time.sleep(0.2)  # STATUS is a snapshot published on the next update.
        reply = send(port, "STATUS")
        line = next(l for l in reply.splitlines() if l.startswith("DECK 1 "))
        return dict(re.findall(r'(\w+)="?([^"\s]+)', line))

    def near_end(seconds):
        s = state()
        minutes, secs = s["pos"].split(":")
        check(abs(int(minutes) * 60 + float(secs) - (60 - seconds)) < 1,
              "before-end jump leaves %d source seconds" % seconds, s)
        check(s["active"] == "2", "jump targets live cue with another row selected", s)

    def snap(name):
        path = os.path.join(root, name + ".bmp")
        cmd("UISNAP " + path)
        end = time.time() + 10
        while time.time() < end:
            if os.path.exists(path):
                try:
                    with Image.open(path) as im:
                        return im.convert("RGB").copy()
                except OSError:
                    pass
            time.sleep(0.05)
        raise RuntimeError("no snapshot")

    def saved_rows():
        cmd("KEY Ctrl+S")
        time.sleep(0.4)
        with open(show, encoding="utf-8") as f:
            return [line.rstrip("\n").split("\t") for line in f if line.startswith("cue\t")]

    # A double-click edits a cell (since 12-17: one click selects the row).
    def edit(x, y, text):
        cmd("CLICK %d %d" % (x, y))
        cmd("CLICK %d %d" % (x, y))
        cmd("KEY Ctrl+A")
        cmd("TYPE " + text)
        cmd("KEY Return")
        time.sleep(0.2)

    try:
        for _ in range(120):
            try:
                send(port, "HELP", timeout=1.0)
                break
            except OSError:
                time.sleep(0.5)
        time.sleep(1.5)
        cmd("MASTERVOL 0")
        for n in range(40):
            cmd("PATTERN ADD full-%s" % ("red", "green", "blue", "white")[n % 4])
            cmd("STILLDUR 60")
        cmd("LAYOUT pro-player")
        cmd("SELECT 1")
        cmd("TAKE")
        time.sleep(1.0)
        before = snap("before")
        check(rows(-5) == 5, "five notches down: five rows down")
        moved = snap("moved")
        check(ImageChops.difference(before, moved).getbbox() is not None, "the list on screen moved")
        check(rows(3) == 2, "three notches up: back up three rows")
        check(rows(50) == 0, "no further than the top", rows(0))
        far = rows(-500)
        check(far is not None and 0 < far < 40, "no further than the last rows (%s)" % far)
        cmd("SELECT 2")
        cmd("TAKE")
        time.sleep(0.6)
        check(rows(0) == far, "taking a cue preserves the operator's table scroll")
        cmd("SELECT 3")
        check(send(port, "GOENDIN 12").startswith("ERR"), "invalid GOENDIN rejected")
        cmd("GOENDIN 10")
        near_end(10)
        cmd("KEY Alt+2")
        near_end(20)
        cmd("GOENDIN 30")
        near_end(30)
        cmd("ENDALL")
        stopped = state()
        # The existing STOP contract is dark and reracked; the engine labels
        # a reracked pattern Paused rather than Stopped.
        check(stopped["status"].lower() in ("stopped", "paused") and stopped["pos"] == "00:00.0",
              "END ALL reracks and stops advancing program", stopped)
        time.sleep(0.5)
        check(state()["pos"] == "00:00.0", "program stays at the start after END ALL")
        stopped_picture = snap("stopped")
        region = stopped_picture.crop((stopped_picture.width * 2 // 3,
                                       stopped_picture.height // 2,
                                       stopped_picture.width, stopped_picture.height))
        pixels = region.tobytes()
        green = sum(r < 10 and g > 240 and b < 10
                    for r, g, b in zip(pixels[0::3], pixels[1::3], pixels[2::3]))
        check(green < 100, "program monitor clears its cached green frame after END ALL", green)
        rows(500)
        cmd("SET ui_scale 1")
        time.sleep(1)
        # ONE CLICK SELECTS (James 12-17: "when you click a clip, it doesn't
        # select it, it tries to rename it"). Row 2's Title, Comment and Section
        # cells each select row 2 and open nothing: typed text lands nowhere.
        before_clicks = saved_rows()
        for label, x in (("Title", 520), ("Comment", 890), ("Section", 1220)):
            cmd("SELECT 1")
            time.sleep(0.6)   # past the double-click time from the last click
            cmd("CLICK %d 146" % x)
            check(state().get("selected") == "2", "one click on row 2's %s selects row 2" % label, state())
            time.sleep(0.6)
        typed = send(port, "TYPE should not land")
        check("no editor is open" in typed, "one click opens no editor", typed)
        check(saved_rows() == before_clicks, "and the show is unchanged")
        # Fixed 2400x1350 fixture at 1x: first row's Comment and Section cells.
        # Use real pointer/editor/key handlers (a double-click edits), then
        # inspect the saved show.
        edit_click = lambda x: (cmd("CLICK %d 118" % x), cmd("CLICK %d 118" % x))
        time.sleep(0.6)
        edit_click(890)
        cmd("TYPE Pro comment")
        cmd("KEY Return")
        time.sleep(0.6)
        edit_click(1220)
        cmd("TYPE Act I")
        cmd("KEY Return")
        cmd("KEY Ctrl+S")
        time.sleep(0.5)
        with open(show, encoding="utf-8") as f:
            saved = f.read()
        # vs+240 and 241; Illusion's rotation, the wiggle and the styles follow.
        check("\tPro comment\tAct I\t" in saved, "table metadata editors save to the cue tail")
        for label, x in (("Loop", 1627), ("Hold", 1769), ("Continue", 1948)):
            before_toggle = saved_rows()
            cmd("CLICK %d 118" % x)
            toggled = saved_rows()
            check(toggled[0] != before_toggle[0] and toggled[1:] == before_toggle[1:],
                  label + " checkbox changes only its row")
            cmd("CLICK %d 118" % x)
            check(saved_rows() == before_toggle,
                  label + " checkbox toggles back to its original state")
        original = saved_rows()
        edit(2138, 118, "2.5")
        faded = saved_rows()
        check(len(faded) == 40 and faded[0] != original[0] and faded[1:] == original[1:],
              "table fade edits only its row")
        check("2.5" in faded[0], "typed fractional fade survives save")
        edit(2138, 118, "-2")
        check(saved_rows() == faded, "negative fade is rejected without changing the show")
        cmd("KEY Escape")  # dismiss validation/editor if still open
        edit(2138, 118, "nan")
        check(saved_rows() == faded, "nonfinite fade is rejected without changing the show")
        cmd("KEY Escape")
        # A row's Take is independent of the previous selection.
        cmd("SELECT 3")
        cmd("CLICK 82 146")
        check(state()["active"] == "2", "row Take fires that row with another cue selected")
        cmd("SELECT 2")
        cmd("TAKE")
        cmd("SELECT 3")
        before_program_fade = saved_rows()
        # Use the rendered control's rect: adding preview controls may change
        # the shared monitor height, but this must still exercise real input.
        controls = cmd("PROPLAYER PROGRAM CONTROLS")
        hit = re.search(r"button=25,-?\d+,(\d+),(\d+),(\d+),(\d+)", controls)
        if not hit:
            raise RuntimeError("program fade control was not drawn")
        x, y, w, h = map(int, hit.groups())
        edit(x + w // 2, y + h // 2, "3.25")
        after_program_fade = saved_rows()
        check(after_program_fade[1] != before_program_fade[1]
              and after_program_fade[0] == before_program_fade[0]
              and after_program_fade[2:] == before_program_fade[2:],
              "program fade changes live row, not selected row")
        check("3.25" in after_program_fade[1], "program fade value survives save")
        for theme in ("dark", "virtual-boy"):
            cmd("SET theme " + theme)
            for scale in (1.0, 1.5):
                cmd("SET ui_scale " + str(scale))
                time.sleep(1)
                snap(theme + "-" + str(scale)).save(os.path.join(artifacts, theme + "-" + str(scale) + ".png"))
    finally:
        proc.terminate()
        try:
            proc.wait(timeout=15)
        except subprocess.TimeoutExpired:
            proc.kill()

    print()
    if failures:
        print("pro_player: %d of %d FAILED (run folder kept: %s)" % (failures, checks, root))
        return 1
    print("pro_player: all %d checks pass" % checks)
    return 0


if __name__ == "__main__":
    sys.exit(main())
