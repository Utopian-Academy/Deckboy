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


silent = work / "first-silent.mp4"
if not silent.exists():
    subprocess.run(["ffmpeg", "-v", "error", "-y", "-i", str(long1), "-an", "-c:v", "copy", str(silent)], check=True)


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


def sound_lag():
    # How much slower than the wall clock this machine's own sound runs, as a
    # share: 0.08 is 8% slow. A clip's picture follows its sound, so a clip that
    # nothing has disturbed falls behind by that much. MEASURED on GitHub's Mac,
    # 2027-01-01: 2.2 to 2.7 s in 30 s with sound, twice each with and without a
    # dummy device; 0.07 s at most for the same clip without its sound. A real
    # sound card keeps time, and then this is 0 and nothing is allowed for it.
    with run("undisturbed", [long1]) as db:
        begin(db, 1)
        until(lambda: deck(db)[0] == "Playing" and deck(db)[1] > 0.5, 20)
        places = []
        start = time.monotonic()
        while time.monotonic() - start < 15:
            before = time.monotonic()
            places.append((deck(db)[1], before))
            time.sleep(0.25)
    half = len(places) // 2
    early = sum(at - when for at, when in places[:half]) / half
    late = sum(at - when for at, when in places[half:]) / (len(places) - half)
    apart = sum(when for _, when in places[half:]) / (len(places) - half) - sum(when for _, when in places[:half]) / half
    lag = (early - late) / apart
    return lag if lag > 0.01 else 0.0


def on_time(name, db, began, limit, lag, cue_name):
    # Where the clip is against where it would be by now, had nothing happened:
    # `began` is when it was at 0. Behind by what the sound alone costs (`lag`)
    # is on time; anything past that, or ahead, counts.
    raw = []

    def off():
        played = time.monotonic() - began
        behind = deck(db)[1] - played
        raw.append(f"{behind:+.1f}")
        return min(0.0, behind + lag * played) if behind < 0 else behind
    stays, _ = settles(off, limit, 20)
    state, at, cue = deck(db)
    report(name, stays and state == "Playing" and cue_name in cue and abs(off()) < limit,
           (state, f"{at:.1f} s", f"due {time.monotonic() - began:.1f} s", f"sound {lag * 100:.1f}% slow", cue, " ".join(raw),
            [line for line in show_log(db).splitlines() if "moved up" in line]))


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

if not only or "1" in only:
    for kind in ("deaf", "lock"):
        print("check: a decoder that never answers" + (", and keeps its device's lock" if kind == "lock" else ""))
        with run("one-" + kind, [long1, long2], env={"DECKBOY_TEST_DECODE_WEDGE": f"60:1:{kind}"}) as db:
            begin(db, 2)
            stuck = until(lambda: "stuck from here on" in app_log(db), 30)
            report("the decoder is stuck", stuck, app_log(db)[-600:])
            slowest = 0.0
            for _ in range(20):   # what is in hand plays out, then the watchdog
                slowest = max(slowest, timed(db, "STATUS"))
                time.sleep(0.1)
            back = until(lambda: "started again there" in show_log(db), 15)
            report("the clip is started again", back, show_log(db)[-400:])
            ok, seen = plays_on(db)
            report("...where it should be by then, and plays on", ok and seen[3] > 5.0 and "first" in seen[4], seen)
            report("the desk answered all along", slowest < 1.0, f"{slowest:.2f} s")
        with run("one-keys-" + kind, [long1, long2], env={"DECKBOY_TEST_DECODE_WEDGE": f"60:3:{kind}"}) as db:
            begin(db, 2)
            until(lambda: "stuck from here on" in app_log(db), 30)
            took = {"SEEK 20": timed(db, "SEEK 20")}
            db.send("SELECT 2")
            took["TAKE"] = timed(db, "TAKE")
            until(lambda: app_log(db).count("stuck from here on") >= 2, 20)
            took["STOP"] = timed(db, "STOP")
            stopped = deck(db)[0]
            db.send("SELECT 1")
            took["TAKE again"] = timed(db, "TAKE")
            until(lambda: app_log(db).count("stuck from here on") >= 3, 20)
            report("SEEK, TAKE and STOP work on a hung clip, at once", max(took.values()) < 1.0 and stopped == "Stopped",
                   ({k: round(v, 2) for k, v in took.items()}, stopped))
            db.send("SELECT 2")
            db.send("TAKE")
            ok, seen = plays_on(db)
            report("...and the next clip plays", until(lambda: "second" in deck(db)[2], 5) and ok, seen)
            asked = time.monotonic()
            (db.work / "quit").write_text("now")
            try:
                code = db.proc.wait(20)
            except subprocess.TimeoutExpired:
                code = "still there"
            report("Deckboy closes with decoders still stuck", code == 0 and time.monotonic() - asked < 12,
                   (code, f"{time.monotonic() - asked:.1f} s", app_log(db)[-500:]))

if not only or "2" in only:
    print("check: ten hangs in a row, each let go after six seconds")
    with run("ten", [long1, long2], env={"DECKBOY_TEST_DECODE_WEDGE": "15:10:deaf=6"}) as db:
        begin(db, 2)
        sizes, cue = [], 1
        for hang in range(1, 11):
            if not until(lambda: app_log(db).count("stuck from here on") >= hang, 25):
                break
            # A new clip each time, or the third hang of one clip ends it.
            cue = 3 - cue
            db.send(f"SELECT {cue}")
            db.send("TAKE")
            sizes.append(rss_mb(db.proc.pid))
            time.sleep(1.5)   # no more than four at once
        hangs = app_log(db).count("stuck from here on")
        report("ten hangs", hangs == 10, hangs)
        time.sleep(8)
        ok, seen = plays_on(db)
        report("the show plays on after them", ok, seen)
        last = rss_mb(db.proc.pid)
        report("the memory did not grow with them", last < max(sizes[:3] or [1e9]) + 60,
               [round(s) for s in sizes] + [round(last)])
        report("no pass of the main loop stood still", "stall: a frame took" not in app_log(db),
               [l for l in app_log(db).splitlines() if "stall:" in l][:4])

if not only or "3" in only:
    print("check: more hangs than Deckboy will leave behind")
    with run("full", [long1, long2], env={"DECKBOY_TEST_DECODE_WEDGE": "10:50:deaf"}) as db:
        begin(db, 2)
        cue = 1
        for _ in range(12):
            if "clips decode without the card" in show_log(db):
                break
            until(lambda n=app_log(db).count("stuck from here on"): app_log(db).count("stuck from here on") > n, 6)
            cue = 3 - cue
            db.send(f"SELECT {cue}")
            db.send("TAKE")
        report("it stops leaving them, and says so", "clips decode without the card" in show_log(db), show_log(db)[-500:])
        db.send("SELECT 1")
        db.send("TAKE")
        time.sleep(3)
        ok, seen = plays_on(db, 4.0)
        report("clips play without the card", ok, (seen, app_log(db)[-300:]))
        (db.work / "quit").write_text("now")
        try:
            code = db.proc.wait(20)
        except subprocess.TimeoutExpired:
            code = "still there"
        report("Deckboy closes, exit 0", code == 0, (code, app_log(db)[-400:]))


def compare(a, b):
    """How much of two desk pictures differs, a clip's own picture aside."""
    size = 480 * 270 * 3
    raw = [subprocess.run(["ffmpeg", "-v", "error", "-i", str(p), "-vf", "scale=480:270", "-f", "rawvideo", "-pix_fmt", "rgb24",
                           "-"], capture_output=True).stdout for p in (a, b)]
    if any(len(r) != size for r in raw):
        return 1.0
    return sum(1 for x, y in zip(*raw) if abs(x - y) > 40) / size


def where(a, b):
    """Which ninths of the desk (left to right, top down) two pictures differ in, and by how much of each."""
    raw = [subprocess.run(["ffmpeg", "-v", "error", "-i", str(p), "-vf", "scale=480:270", "-f", "rawvideo", "-pix_fmt", "gray",
                           "-"], capture_output=True).stdout for p in (a, b)]
    if any(len(r) != 480 * 270 for r in raw):
        return "no picture"
    parts = [0] * 9
    for i, (x, y) in enumerate(zip(*raw)):
        parts[i // 480 // 90 * 3 + i % 480 // 160] += abs(x - y) > 40
    return " ".join(f"{p / 14400:.2f}" for p in parts)


def settled(db, name):
    """A picture of the desk once nothing on it moves any more: row pictures and the
    strip come from workers, which take their time on a loaded machine."""
    last = db.snapshot(work / f"{name}-0.bmp")
    for i in range(1, 25):
        time.sleep(1.0)
        now = db.snapshot(work / f"{name}-{i}.bmp")
        if compare(last, now) < 0.001:
            return now
        last = now
    return last


if not only or "4" in only:
    print("check: the card is reset under a playing show")
    with run("reset", [long1, long2], env={"DECKBOY_TEST_CARD_RESET": "14,20"}) as db:
        begin(db, 2)
        db.send("SEEK 5")
        db.send("PAUSE")
        time.sleep(3.0)   # row pictures, the strip
        before = settled(db, "desk-before")
        db.send("PLAY")
        report("reset once", until(lambda: show_log(db).count("drawing again") >= 1, 40), show_log(db)[-400:])
        ok, still, seen = goes_on(db)
        report("the clip goes on", ok, (f"still for {still:.1f} s", seen))
        report("reset again", until(lambda: show_log(db).count("drawing again") >= 2, 40), show_log(db)[-400:])
        ok, again, seen = goes_on(db)
        report("...and on", ok, (f"still for {again:.1f} s", seen))
        print(f"  the clip stood still for {still:.1f} and {again:.1f} s")
        db.send("SEEK 5")
        db.send("PAUSE")
        # The desk says "The graphics card was reset." for six and a half
        # seconds, over its picture: longer than that.
        time.sleep(8.0)
        after = settled(db, "desk-after")
        differs = compare(before, after)
        report("the desk is the same picture as before", differs < 0.02, f"{differs:.3f} differs, by ninths: {where(before, after)}")
        picture = db.snapshot(work / "output-after.bmp", output=True)
        report("the output has its picture", picture.stat().st_size > 1000 and compare(picture, before) > 0.05)
        times = [int(t) for t in re.findall(r"rebuilt in (\d+) ms", show_log(db))]
        report("made again quickly", bool(times) and max(times) < 5000, times)
        print("  " + "\n  ".join(l for l in show_log(db).splitlines() if "CARD-RESET" in l))


def took_over(db, turn=1, seconds=60):
    if not until(lambda: len(started_again(db)) >= turn, seconds):
        return 0
    pid = started_again(db)[turn - 1]
    until(lambda: "the show goes on" in show_log(db) and db.send("PING"), 45)
    return pid


if not only or "5" in only:
    how = "driver"
    print("check: the output's own drawing hangs")
    lag = sound_lag()
    print(f"  (this machine's sound runs {lag * 100:.1f}% slow)", flush=True)
    report("its sound is near enough to time a clip by", lag < 0.15, f"{lag * 100:.1f}% slow")
    with run("draw", [long1, short, long2], env={**WATCH, "DECKBOY_TEST_DRAW_WEDGE": f"12:{how}"}) as db:
        begin(db, 3)
        old = db.proc.pid
        # Where the clip itself is at a known moment, not when TAKE was sent: a
        # slow machine takes a second or more to open it, and that second was
        # counted against the Deckboy that came after (a Mac runner, 2027-01-01:
        # 34.8 s, "due" 37.2).
        until(lambda: deck(db)[0] == "Playing" and deck(db)[1] > 0.5, 8)
        began = time.monotonic() - deck(db)[1]
        pid = took_over(db)
        report("Deckboy is started again", bool(pid), render_log(db)[-600:])
        if pid:
            # It starts where it should be when its file is opened, and is moved up
            # by what the opening took once it plays (catchUpAfterHang).
            on_time("the clip is on again, where it would be by now", db, began, 1.0, lag, "first")
            report("its output is on", "OUTPUT 1" in db.send("STATUS") and re.search(r"OUTPUT 1 .*?(enabled=1|=on|health=(Live|Recovering|Armed))",
                   db.send("STATUS")), [l for l in db.send("STATUS").splitlines() if l.startswith("OUTPUT 1")])
            report("the old one is gone", until(lambda: not alive(old), 12))
            report("...for the reason it gave", "has not come back" in render_log(db), render_log(db)[-300:])
            ok, seen = plays_on(db)
            report("it plays on", ok, seen)
            end(pid)
    # Without sound there is one clock only, the wall's, and no allowance. And a
    # machine on which every file takes a second and a half to open, as the
    # slowest Macs here do: it is moved up once it plays, twice at most.
    slow = {"DECKBOY_TEST_INPROC_OPEN_DELAY_MS": "1500"}
    for name, clip, limit, extra in (("a clip without sound is on time to half a second", silent, 0.5, {}),
                                     ("...with files that open slowly, too", silent, 0.5, slow),
                                     ("a clip with sound, and files that open slowly", long1, 1.0, slow)):
        with run("draw-late", [clip], env={**WATCH, "DECKBOY_TEST_DRAW_WEDGE": f"14:{how}", **extra}) as db:
            begin(db, 1)
            until(lambda: deck(db)[0] == "Playing" and deck(db)[1] > 0.5, 12)
            began = time.monotonic() - deck(db)[1]
            pid = took_over(db)
            if pid:
                on_time(name, db, began, limit, lag if clip is long1 else 0.0, "first")
                end(pid)
            else:
                report(name, False, "Deckboy did not start again")
    with run("draw-next", [short, long2], env={**WATCH, "DECKBOY_TEST_DRAW_WEDGE": f"14:{how}"}) as db:
        begin(db, 2)
        db.send("ENDACTION NEXT")
        pid = took_over(db)
        time.sleep(1.0)
        state, at, cue = deck(db) if pid else ("", 0, "")
        report("a clip that would have ended has gone on to the next", state == "Playing" and "second" in cue, (state, at, cue))
        if pid:
            end(pid)
    with run("draw-paused", [long1], env={**WATCH, "DECKBOY_TEST_DRAW_WEDGE": f"14:{how}"}) as db:
        begin(db, 1)
        db.send("SEEK 30")
        db.send("PAUSE")
        pid = took_over(db)
        time.sleep(1.0)
        state, at, cue = deck(db) if pid else ("", 0, "")
        report("a paused clip is where it was, and paused", state == "Paused" and abs(at - 30) < 0.5, (state, at, cue))
        if pid:
            end(pid)

if not only or "6" in only:
    print("check: a healthy show is left alone")
    for name, env in (("slow", {"DECKBOY_TEST_DRAW_WEDGE": "10:sleep=1.8"}), ("loop", {"DECKBOY_TEST_LOOP_HOLD": "10:6000"})):
        with run("healthy-" + name, [long1], env={**WATCH, **env}) as db:
            begin(db, 1)
            until(lambda: "test: the" in app_log(db), 30)
            time.sleep(8)
            ok, seen = plays_on(db)
            report("a frame that is only slow" if name == "slow" else "a load that takes six seconds",
                   ok and db.proc.poll() is None and not started_again(db), (seen, render_log(db)[-300:]))
    with run("healthy-held", [long1], env=WATCH) as db:
        begin(db, 1)
        time.sleep(3)
        for _ in range(3):
            hold(db.proc.pid, True)
            time.sleep(4)
            hold(db.proc.pid, False)
            time.sleep(1)
        ok, seen = plays_on(db)
        report("a process that was held and let go", ok and db.proc.poll() is None and not started_again(db),
               (seen, render_log(db)[-300:]))
    if WINDOWS:
        with run("healthy-elsewhere", [long1], env={**WATCH, "DECKBOY_TEST_DRAW_WEDGE": "10:sleep=12"}) as db:
            begin(db, 1)
            until(lambda: "test: the" in app_log(db), 30)
            time.sleep(14)
            ok, seen = plays_on(db)
            report("a drawing held up by something else than the driver", ok and not started_again(db),
                   (seen, render_log(db)[-300:]))

if not only or "7" in only:
    print("check: it does not go round and round")
    with run("round", [long1], env={**WATCH, "DECKBOY_TEST_DRAW_WEDGE": "12:driver again"}) as db:
        begin(db, 1)
        last = 0
        for turn in (1, 2, 3):
            last = took_over(db, turn, 70)
            report(f"started again, time {turn}", bool(last), render_log(db)[-400:])
            if not last:
                break
        if last:
            said = until(lambda: "so not again" in render_log(db), 40)
            report("the fourth time it stays as it is, and says so", said and len(started_again(db)) == 3, render_log(db)[-400:])
        for pid in started_again(db):
            end(pid)

print()
print(f"{len(failures)} FAILED" if failures else "all ok")
if not args.keep and not failures:
    shutil.rmtree(work, ignore_errors=True)
sys.exit(1 if failures else 0)
