#!/usr/bin/env python3
"""A graphics driver that never answers must not take the show with it.

A pretend driver, on any machine, hangs in each of the places a real one can:

  1. A CLIP'S DECODER, in a call that ignores every stop. The desk goes on
     answering, TAKE, STOP and SEEK work meanwhile, and the clip starts again
     where it should be. Once with the decoder's device locked as well.
  2. Ten of those in a row: each time the clip comes back, and the memory does
     not grow with them.
  3. More than Deckboy will leave hanging: clips play without the card, the
     operator is told, and Deckboy still closes, by itself and with exit 0.
  4. THE CARD IS RESET by Windows (pretended: everything drawn is thrown away
     and made again). The clip goes on, and the desk is the same picture after.
  5. THE OUTPUT'S OWN DRAWING. A watcher starts Deckboy again: the same show,
     its output on, the clip where it would be by then, a paused one where it
     was. A clip that would have ended meanwhile has gone on to the next.
  6. The watcher leaves a healthy show alone: a slow frame, a process that was
     held and let go again (a sleeping computer, a debugger) and, on Windows, a
     drawing held up by something that is not the driver.
  7. It cannot go round and round: the third time in half an hour Deckboy draws
     without the card, and after that it stays as it is.

  python tools/check_driver_hang.py --exe build/Release/Deckboy.exe
"""
import argparse
import os
import re
import shutil
import signal
import subprocess
import sys
import tempfile
import time
from pathlib import Path

from example_show_runtime import Runtime

ap = argparse.ArgumentParser()
ap.add_argument("--exe", required=True)
ap.add_argument("--keep", help="a folder to work in and leave behind")
ap.add_argument("--only", default="", help="cases to run, e.g. 1,3")
args = ap.parse_args()
only = {c for c in args.only.split(",") if c}
work = Path(args.keep or tempfile.mkdtemp(prefix="deckboy-driver-hang-"))
work.mkdir(parents=True, exist_ok=True)
failures = []
WINDOWS = os.name == "nt"


def report(name, ok, detail=""):
    print(f"  {name:<72} {'ok' if ok else 'FAIL  ' + str(detail)}", flush=True)
    if not ok:
        failures.append(name)


def make(name, seconds, hz):
    path = work / name
    if not path.exists():
        for codec in (["-c:v", "libx264", "-preset", "ultrafast", "-g", "25"], ["-c:v", "mpeg4", "-q:v", "4"]):
            if subprocess.run(["ffmpeg", "-v", "error", "-y", "-f", "lavfi", "-i", f"testsrc2=s=960x540:r=25:d={seconds}",
                               "-f", "lavfi", "-i", f"sine=f={hz}:r=48000:d={seconds}", "-pix_fmt", "yuv420p", *codec,
                               "-c:a", "aac", "-shortest", str(path)]).returncode == 0:
                break
        else:
            raise RuntimeError("ffmpeg could not make " + name)
    return path


long1, long2, short = make("first.mp4", 90, 440), make("second.mp4", 90, 660), make("brief.mp4", 9, 550)


def deck(db):
    line = next(l for l in db.send("STATUS").splitlines() if l.startswith("DECK 1"))

    def get(key):
        found = re.search(r"\s" + key + r'=("[^"]*"|\S*)', line)
        return found[1].strip('"') if found else ""
    minutes, seconds = get("pos").split(":")
    return get("status"), int(minutes) * 60 + float(seconds), get("cue")


def text(db, name):
    file = db.work / name
    return file.read_text(encoding="utf8", errors="replace") if file.exists() else ""


def app_log(db):
    return text(db, "app.log")


def show_log(db):
    return text(db, "state/deckboy-show.log")


def render_log(db):
    return text(db, "state/deckboy-render.log")


def settles(off, limit, seconds, hold=3.0):
    # `off` stays within `limit` for `hold` seconds on end, within `seconds`. One
    # reading is not enough: a clip that is taken up again has a clock that runs
    # before its first picture, and is on time in passing, then late.
    end = time.monotonic() + seconds
    since, readings = None, []
    while time.monotonic() < end:
        try:
            value = off()
        except (OSError, RuntimeError, StopIteration, ValueError):
            since = None
            time.sleep(0.1)
            continue
        now = time.monotonic()
        readings.append(f"{value:+.1f}")
        if abs(value) >= limit:
            since = None
        elif since is None:
            since = now
        elif now - since >= hold:
            return True, readings
        time.sleep(0.1)
    return False, readings


def until(what, seconds, every=0.1):
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        try:
            if what():
                return True
        except (OSError, RuntimeError, StopIteration, ValueError):
            pass
        time.sleep(every)
    return False


def run(name, clips, env=None, extra=()):
    root = work / name
    shutil.rmtree(root, ignore_errors=True)
    file = work / f"{name}.deckboy"
    file.write_text("update_check\t0\nui_sounds\t0\n", encoding="utf8")
    imports = []
    for clip in clips:
        imports += ["--import", str(clip)]
    env = {"DECKBOY_TEST_QUIT_FILE": str(root / "quit"), **(env or {})}
    if WINDOWS:
        env.setdefault("DECKBOY_OUTPUT_RENDERER", None)
        env.setdefault("DECKBOY_EGRESS_READBACK", None)
    return Runtime(args.exe, root, file, env=env, extra=(*imports, *extra))


def begin(db, count, output=True):
    if not until(lambda: db.send(f"SELECT {count}"), 60):
        raise RuntimeError("the clips were never read: " + app_log(db)[-1500:])
    time.sleep(1.0)
    if output:
        db.send("OUTPUT ON")
    db.send("SELECT 1")
    db.send("TAKE")


def timed(db, command):
    asked = time.monotonic()
    db.send(command)
    return time.monotonic() - asked


def plays_on(db, seconds=2.0):
    state, first, _ = deck(db)
    time.sleep(seconds)
    after, last, cue = deck(db)
    return state == after == "Playing" and last - first > seconds * 0.7, (state, first, after, last, cue)


def goes_on(db, within=5.0):
    """How long the clip stood still from now, and whether it plays on after.

    It is read again from the last whole picture before its place, up to eight
    seconds of clip back: a build machine without a card takes a few seconds."""
    asked = time.monotonic()
    _, first, _ = deck(db)
    moved = until(lambda: deck(db)[1] - first > 0.2, within, 0.05)
    still = time.monotonic() - asked
    ok, seen = plays_on(db)
    return moved and ok, still, seen


def rss_mb(pid):
    if WINDOWS:
        import ctypes
        from ctypes import wintypes

        class Counters(ctypes.Structure):
            _fields_ = [("cb", wintypes.DWORD), ("faults", wintypes.DWORD)] + [
                (n, ctypes.c_size_t) for n in ("peak", "now", "a", "b", "c", "d", "page", "peakpage")]
        kernel = ctypes.WinDLL("kernel32")
        kernel.OpenProcess.restype = ctypes.c_void_p
        kernel.K32GetProcessMemoryInfo.argtypes = [ctypes.c_void_p, ctypes.c_void_p, wintypes.DWORD]
        kernel.CloseHandle.argtypes = [ctypes.c_void_p]
        handle = kernel.OpenProcess(0x1010, False, pid)
        counters = Counters(cb=ctypes.sizeof(Counters))
        kernel.K32GetProcessMemoryInfo(handle, ctypes.byref(counters), counters.cb)
        kernel.CloseHandle(handle)
        return counters.now / 1048576
    if sys.platform == "darwin":
        return int(subprocess.run(["ps", "-o", "rss=", "-p", str(pid)], capture_output=True, text=True).stdout or 0) / 1024
    return int(re.search(r"VmRSS:\s+(\d+)", Path(f"/proc/{pid}/status").read_text())[1]) / 1024


def alive(pid):
    if WINDOWS:
        out = subprocess.run(["tasklist", "/FI", f"PID eq {pid}", "/NH"], capture_output=True, text=True).stdout
        return str(pid) in out
    try:
        os.kill(pid, 0)
        return "Z" not in subprocess.run(["ps", "-o", "stat=", "-p", str(pid)], capture_output=True, text=True).stdout
    except OSError:
        return False


def end(pid):
    if WINDOWS:
        subprocess.run(["taskkill", "/F", "/PID", str(pid)], capture_output=True)
    else:
        try:
            os.kill(pid, signal.SIGKILL)
        except OSError:
            pass


def started_again(db):
    """The processes that took over, in turn."""
    return [int(p) for p in re.findall(r"started again after a hang \(process (\d+)\)", render_log(db))]


def hold(pid, on):
    """Stop a whole process, as sleep or a debugger does, or let it go."""
    if WINDOWS:
        import ctypes
        kernel, nt = ctypes.WinDLL("kernel32"), ctypes.WinDLL("ntdll")
        kernel.OpenProcess.restype = ctypes.c_void_p
        kernel.CloseHandle.argtypes = [ctypes.c_void_p]
        handle = kernel.OpenProcess(0x0800, False, pid)
        for call in (nt.NtSuspendProcess, nt.NtResumeProcess):
            call.argtypes = [ctypes.c_void_p]
        (nt.NtSuspendProcess if on else nt.NtResumeProcess)(handle)
        kernel.CloseHandle(handle)
    else:
        os.kill(pid, signal.SIGSTOP if on else signal.SIGCONT)


WATCH = {"DECKBOY_HANG_RESTART": "1", "DECKBOY_HANG_RESTART_MS": "2500"}


mute = work / "mute.mp4"
subprocess.run(["ffmpeg", "-v", "error", "-y", "-i", str(long1), "-an", "-c:v", "copy", str(mute)], check=True)
for name, clip, env in (("with its sound", long1, {}), ("with its sound, nothing listening", long1, {"SDL_AUDIO_DRIVER": "dummy"}),
                        ("a clip with no sound", mute, {})) * 2:
    with run("control", [clip], env=env) as db:
        begin(db, 1)
        until(lambda: deck(db)[0] == "Playing" and deck(db)[1] > 0.5, 20)
        t0 = time.monotonic()
        began = t0 - deck(db)[1]
        out = []
        while time.monotonic() - t0 < 30:
            st, at, _ = deck(db)
            now = time.monotonic()
            out.append(f"{now - t0:.0f}:{at - (now - began):+.2f}")
            time.sleep(1.0)
        print("CONTROL", name, " ".join(out), flush=True)
        print("  ", [l for l in app_log(db).splitlines() if "av break" in l or "audio" in l.lower()][:14], flush=True)
