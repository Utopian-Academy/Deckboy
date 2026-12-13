"""The desk keeps working when ffmpeg starts and then never answers.

WHY THIS EXISTS. 2026-12-13, audit finding F5: the desk asked ffmpeg for its
encoder list from the frame, with no time limit. An ffmpeg that never answered
froze the desk at launch for good (MEASURED: no command the main thread
handles was answered in 90 s; startup took 22-25 s against 3). The list is now
asked on a worker with a 15 s limit, and every "what can you do?" question to
a tool has that limit.

This starts Deckboy with ffmpeg replaced by a program that never answers
(deckboy-silent-tool, built with the tests) and checks that:
  - the desk answers commands the main thread handles, at once;
  - ENCODEFORMAT says the list is still being asked for, then, past the
    limit, that ffmpeg did not answer;
  - the startup check reports ffmpeg did not answer;
  - the desk quits promptly and leaves no stuck ffmpeg behind.

    python tools/check_stuck_media_tool.py [--exe build/Release/Deckboy.exe]
"""

import os
import shutil
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from deckboy_harness import Deckboy, parse_args  # noqa: E402

LIMIT_S = 15   # kToolQuestionTimeoutMs in native/core/subprocess.hpp


def silent_tool_beside(exe):
    name = "deckboy-silent-tool" + (".exe" if os.name == "nt" else "")
    here = os.path.dirname(exe)
    for folder in (here, os.path.join(here, ".."), os.path.join(here, "Release")):
        path = os.path.normpath(os.path.join(folder, name))
        if os.path.isfile(path):
            return path
    return ""


def running_copies(path):
    """How many processes are running the program at this exact path."""
    if os.name == "nt":
        out = subprocess.run(
            ["powershell", "-NoProfile", "-Command",
             "(Get-Process -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq '%s' }).Count"
             % path.replace("'", "''")],
            capture_output=True, text=True).stdout.strip()
        return int(out or "0")
    out = subprocess.run(["pgrep", "-f", path], capture_output=True, text=True).stdout.split()
    return len(out)


def main():
    args = parse_args(__doc__, 5898)
    fails = []

    def note(name, ok, info=""):
        print("  %-60s %s" % (name, "ok" if ok else "FAIL  " + info))
        if not ok:
            fails.append(name)

    tool = silent_tool_beside(args.exe)
    if not tool:
        print("no deckboy-silent-tool beside %s: build the tests (BUILD_TESTING)" % args.exe)
        return 1

    # A copy named ffmpeg. On Windows the pinned-tool variable wins over every
    # search location; elsewhere PATH is searched, so the folder goes first.
    stuck_dir = tempfile.mkdtemp(prefix="deckboy-stuck-ffmpeg-")
    stuck = os.path.join(stuck_dir, "ffmpeg" + (".exe" if os.name == "nt" else ""))
    shutil.copy2(tool, stuck)
    os.chmod(stuck, 0o755)
    saved_path = os.environ.get("PATH", "")
    os.environ["PATH"] = stuck_dir + os.pathsep + saved_path
    os.environ["DECKBOY_FFMPEG"] = stuck
    os.environ["SDL_AUDIO_DRIVER"] = "dummy"
    os.environ["SDL_AUDIODRIVER"] = "dummy"
    print("check: ffmpeg starts and never answers")
    print()
    try:
        started = time.time()
        with Deckboy(args, prefix="deckboy-stuck-ffmpeg-") as db:
            reply = db.send("MASTERVOL 0", timeout=10)
            note("the desk answers a main-thread command", reply.startswith("OK"), repr(reply))
            t = time.time()
            reply = db.send("ENCODEFORMAT", timeout=10)
            note("ENCODEFORMAT answers at once", time.time() - t < 5, "%.1f s" % (time.time() - t))
            note("  ... saying the list is still being asked for",
                 "still asking ffmpeg" in reply, repr(reply))

            # Past the limit (counted from launch, when the question went out).
            reply = ""
            deadline = started + LIMIT_S + 30
            while time.time() < deadline:
                reply = db.send("ENCODEFORMAT", timeout=10)
                if "did not answer" in reply:
                    break
                time.sleep(1.0)
            note("past %d s, ENCODEFORMAT says ffmpeg did not answer" % LIMIT_S,
                 "did not answer within %d s" % LIMIT_S in reply, repr(reply))
            reply = db.send("ENCODEFORMAT h264", timeout=10)
            note("  ... and a format asked for gets that reason",
                 "did not answer" in reply, repr(reply))
            reply = db.send("MASTERVOL 0", timeout=10)
            note("the desk still answers", reply.startswith("OK"), repr(reply))

            log = os.path.join(db.root, "data", "deckboy-render.log")
            line = ""
            if os.path.exists(log):
                found = [l for l in open(log, encoding="utf-8", errors="replace") if "media tools" in l]
                line = found[-1].strip() if found else ""
            note("the startup check says ffmpeg did not answer",
                 "ffmpeg: it did not answer" in line, line[:160] or "no 'media tools' line")
        stopped = time.time()
        # Deckboy's __exit__ asks it to stop and waits; any stuck child of its
        # own must be gone with it.
        left = 0
        for _ in range(20):
            left = running_copies(stuck)
            if left == 0:
                break
            time.sleep(0.25)
        note("no stuck ffmpeg is left running", left == 0, "%d still running" % left)
        del stopped
    finally:
        os.environ["PATH"] = saved_path
        os.environ.pop("DECKBOY_FFMPEG", None)
        shutil.rmtree(stuck_dir, ignore_errors=True)

    print()
    if fails:
        print("FAIL: %d check(s): %s" % (len(fails), ", ".join(fails)))
        return 1
    print("all ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
