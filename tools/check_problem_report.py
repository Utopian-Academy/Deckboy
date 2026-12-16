#!/usr/bin/env python3
"""REPORT A PROBLEM makes the report for them (James 2026-12-16: "the process
should be automated and idiot proof").

The button writes ONE plain-text file to the Desktop -- the version, platform,
renderer and log folder, then the end of each of Deckboy's logs -- shows it
selected in the file manager, and opens the GitHub form saying to drag it in.
Before, a person had to find a hidden folder and pick two logs themselves.

With DECKBOY_TEST_NO_SHELL the browser and file manager are not opened, and
DECKBOY_TEST_DESKTOP_DIR stands in for the Desktop, so nothing appears on the
machine's screen or real Desktop.

    py -3 tools/check_problem_report.py [--exe build/windows/Release/Deckboy.exe]
"""
import argparse
import glob
import os
import re
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import deckboy_testroot  # noqa: E402
from check_loop_seam import send  # noqa: E402

failures = 0


def check(ok, name, detail=""):
    global failures
    print("  %-60s %s" % (name, "ok" if ok else "FAIL  %s" % (detail,)), flush=True)
    if not ok:
        failures += 1


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--exe", default=os.path.join(HERE, "..", "build", "windows", "Release", "Deckboy.exe"))
    ap.add_argument("--port", type=int, default=5733)
    args = ap.parse_args()
    exe = os.path.abspath(args.exe)
    print("check: REPORT A PROBLEM makes one file to share\n")

    root = tempfile.mkdtemp(prefix="deckboy-report-")
    os.makedirs(os.path.join(root, "data"), exist_ok=True)
    deckboy_testroot.populate(root)
    desktop = tempfile.mkdtemp(prefix="deckboy-report-desktop-")
    show = os.path.join(root, "report.deckboy")
    with open(show, "w", encoding="utf-8") as f:
        f.write("title\tReport\nupdate_check\t0\n")
    env = dict(os.environ, DECKBOY_ROOT=root, DECKBOY_COMPANION_PORT=str(args.port), DECKBOY_HIDE_WINDOWS="1",
               DECKBOY_TEST_NO_SHELL="1", DECKBOY_TEST_DESKTOP_DIR=desktop,
               DECKBOY_TEST_SHELL_LOG=os.path.join(root, "shell-opens.txt"))
    log = open(os.path.join(root, "app-out.txt"), "w")
    # Settings tab 4 holds the About box and the button.
    proc = subprocess.Popen([exe, show, "--settings", "4", "--ui-size", "1920", "1080"], env=env, cwd=os.path.dirname(exe),
                            stdout=log, stderr=subprocess.STDOUT)
    try:
        for _ in range(120):
            try:
                send(args.port, "HELP", timeout=1.0)
                break
            except OSError:
                time.sleep(0.5)
        time.sleep(1.5)
        # What the person did first: a camera that never sends a picture, so
        # the logs hold a real failure for the form to carry.
        send(args.port, "CAMERACUE No Such Camera For The Report Check")
        send(args.port, "SELECT 1")
        send(args.port, "TAKE")
        time.sleep(7.0)   # past the 5 s after which it says there is no picture
        where = send(args.port, "PRESS REPORT_PROBLEM").strip()
        m = re.search(r"at (\d+),(\d+) (\d+)x(\d+)", where)
        check(m is not None, "the button is on the settings page", where)
        if m:
            send(args.port, "PRESS OFF")
            x, y, w, h = (int(v) for v in m.groups())
            send(args.port, "CLICK %d %d" % (x + w // 2, y + h // 2))
            time.sleep(1.5)
        files = glob.glob(os.path.join(desktop, "Deckboy report *.txt"))
        check(len(files) == 1, "one report file on the Desktop", files)
        if files:
            text = open(files[0], encoding="utf-8", errors="replace").read()
            check("Deckboy problem report" in text and "- Deckboy: v" in text and "- Renderer: " in text,
                  "it names the version and renderer", text[:200])
            for name in ("deckboy-crash.log", "deckboy-show.log", "deckboy-render.log"):
                check("==== " + name in text, "it carries " + name)
            check(re.search(r"==== deckboy-render\.log \(the end\) ====\n(?!\(not there\))\S", text) is not None,
                  "and the render log has this session in it")
            check(os.path.getsize(files[0]) < 25 * 1024 * 1024, "small enough for a GitHub attachment",
                  os.path.getsize(files[0]))
        # The form it opens: the drag instruction and the telling log lines
        # are IN it, so Submit alone already sends something useful, and the
        # link stays short enough for a browser to open.
        opened = open(os.path.join(root, "shell-opens.txt"), encoding="utf-8").read().splitlines() \
            if os.path.exists(os.path.join(root, "shell-opens.txt")) else []
        form = [u for u in opened if "github.com/Utopian-Academy/Deckboy/issues/new" in u]
        check(len(form) == 1, "it opens the GitHub form once", opened)
        if form:
            from urllib.parse import unquote
            body = unquote(form[0].split("body=", 1)[-1])
            check("into this box" in body and "Deckboy report " in body, "the form says which file to drag in")
            check("What Deckboy's logs say most recently" in body and "No Such Camera" in body,
                  "the form carries the telling log lines (the camera that failed)", body[-600:])
            check(len(form[0]) < 8000, "and the link is short enough to open (%d characters)" % len(form[0]))
    finally:
        try:
            send(args.port, "QUIT", timeout=2.0)
        except OSError:
            pass
        try:
            proc.wait(timeout=15)
        except subprocess.TimeoutExpired:
            proc.kill()
        log.close()
    print("\nproblem report: %s" % ("all cases pass" if failures == 0 else "%d FAILED" % failures))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
