#!/usr/bin/env python3
"""A network drive that stops answering must not stop the desk.

WHY THIS EXISTS. A share that drops out does not say "no such file": the call
that asks waits, for a minute or for good. The encoder page asked from the main
thread whether a cue's first file was still there and how much room its folder
had, so opening the page during a show could stand the whole desk still.

HOW. A small library between Deckboy and the system (LD_PRELOAD) makes every
call about one folder wait for as long as a switch file exists, in Deckboy and
in the ffmpeg it starts. The clips are imported while the "drive" is there, a
clip from the ordinary disk is put on air, and then the drive drops out. While
it is gone the page is opened, a clip on it is looked at, converted and sent
back to its original, and all that time:

  1. the show plays on, second for second;
  2. the desk answers a command its main thread has to run within half a second;
  3. the job on the dead drive fails by itself, in words, and the next one runs;
  4. when the drive is back, so is the page.

Linux only, because of how the drive is made to hang.

    python3 tools/check_encoder_silent_drive.py --exe build/Deckboy
"""

import os
import re
import shutil
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from deckboy_harness import Deckboy, find_ffmpeg, parse_args  # noqa: E402

SHIM = r"""
#define _GNU_SOURCE
#include <dirent.h>
#include <dlfcn.h>
#include <execinfo.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statfs.h>
#include <sys/statvfs.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

static void drive(const char* what, const char* path) {
  const char* folder = getenv("DEAD_DRIVE"); const char* sw = getenv("DEAD_SWITCH");
  if (!path || !folder || !sw || strncmp(path, folder, strlen(folder)) != 0) return;
  int told = 0;
  while (syscall(SYS_faccessat, AT_FDCWD, sw, F_OK) == 0) {
    if (!told && syscall(SYS_gettid) == getpid()) {
      char line[600];
      int n = snprintf(line, sizeof line, "MAIN THREAD WAITS: %s %s\n", what, path);
      if (n > 0) (void) !write(2, line, (size_t) n);
      void* at[24];
      backtrace_symbols_fd(at, backtrace(at, 24), 2);
    }
    told = 1;
    struct timespec t = {0, 50000000};
    nanosleep(&t, NULL);
  }
}
#define REAL(name) static __typeof__(&name) real; if (!real) real = (__typeof__(&name)) dlsym(RTLD_NEXT, #name)
int stat(const char* p, struct stat* s) { REAL(stat); drive("stat", p); return real(p, s); }
int lstat(const char* p, struct stat* s) { REAL(lstat); drive("lstat", p); return real(p, s); }
int stat64(const char* p, struct stat64* s) { REAL(stat64); drive("stat", p); return real(p, s); }
int lstat64(const char* p, struct stat64* s) { REAL(lstat64); drive("lstat", p); return real(p, s); }
int access(const char* p, int m) { REAL(access); drive("access", p); return real(p, m); }
int statvfs(const char* p, struct statvfs* s) { REAL(statvfs); drive("statvfs", p); return real(p, s); }
int statfs(const char* p, struct statfs* s) { REAL(statfs); drive("statfs", p); return real(p, s); }
char* realpath(const char* p, char* r) { REAL(realpath); drive("realpath", p); return real(p, r); }
ssize_t readlink(const char* p, char* b, size_t n) { REAL(readlink); drive("readlink", p); return real(p, b, n); }
DIR* opendir(const char* p) { REAL(opendir); drive("opendir", p); return real(p); }
FILE* fopen(const char* p, const char* m) { REAL(fopen); drive("fopen", p); return real(p, m); }
FILE* fopen64(const char* p, const char* m) { REAL(fopen64); drive("fopen", p); return real(p, m); }
#define OPEN(name) int name(const char* p, int f, ...) { REAL(name); mode_t m = 0; \
  if (f & (O_CREAT | O_TMPFILE)) { va_list v; va_start(v, f); m = va_arg(v, mode_t); va_end(v); } drive("open", p); return real(p, f, m); }
OPEN(open)
OPEN(open64)
int openat(int d, const char* p, int f, ...) { REAL(openat); mode_t m = 0;
  if (f & (O_CREAT | O_TMPFILE)) { va_list v; va_start(v, f); m = va_arg(v, mode_t); va_end(v); } drive("openat", p); return real(d, p, f, m); }
"""


def main():
    args = parse_args(__doc__.split("\n")[0], 5877)
    if not sys.platform.startswith("linux") or not shutil.which("cc"):
        print("a drive that stops answering: needs Linux and a C compiler, skipped")
        return 0
    ffmpeg = find_ffmpeg(args.exe, args.ffmpeg)
    if not ffmpeg:
        print("no ffmpeg: this check needs one")
        return 1
    os.environ.setdefault("SDL_AUDIO_DRIVER", "dummy")
    print("check: the encoder page, and a drive that stops answering")
    work = tempfile.mkdtemp(prefix="deckboy-silent-drive-")
    share, disk, switch = os.path.join(work, "share"), os.path.join(work, "disk"), os.path.join(work, "dropped-out")
    os.makedirs(share)
    os.makedirs(disk)
    source = os.path.join(work, "shim.c")
    open(source, "w").write(SHIM)
    shim = os.path.join(work, "shim.so")
    subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-w", "-o", shim, source, "-ldl"], check=True)

    def make(path, seconds, codec):
        subprocess.run([ffmpeg, "-v", "error", "-y", "-f", "lavfi", "-i", "testsrc2=s=640x360:r=25", "-t", str(seconds)] + codec + [path], check=True)
        return path

    light = ["-c:v", "libx264", "-preset", "ultrafast", "-pix_fmt", "yuv420p"]
    heavy = ["-c:v", "prores_ks", "-profile:v", "2", "-pix_fmt", "yuv422p10le"]
    onair = make(os.path.join(disk, "on air.mp4"), 90, light)
    away = make(os.path.join(share, "a clip on the share.mov"), 6, heavy)
    other = make(os.path.join(share, "another one there.mov"), 6, heavy)
    near = make(os.path.join(disk, "near.mp4"), 3, light)

    fails = []

    def note(name, ok, extra=""):
        print("  %-72s %s" % (name, "ok" if ok else "FAIL  " + str(extra)))
        if not ok:
            fails.append(name + " -- " + str(extra)[:300])

    os.environ.update(LD_PRELOAD=shim, DEAD_DRIVE=share, DEAD_SWITCH=switch)
    imports = ["--settings", "5"]   # the page is open all along
    for clip in (onair, away, other, near):
        imports += ["--import", clip]
    app = Deckboy(args, prefix="deckboy-silent-", extra_args=imports)
    try:
        with app:
            for name in ("LD_PRELOAD", "DEAD_DRIVE"):
                os.environ.pop(name, None)

            def until(what, seconds=15):
                end = time.monotonic() + seconds
                while time.monotonic() < end:
                    if what():
                        return True
                    time.sleep(0.1)
                return bool(what())

            slowest = [0.0, ""]

            def ask(command):
                """A command the main thread runs, and how long it took to."""
                began = time.monotonic()
                try:
                    reply = app.send(command)
                except OSError as e:
                    reply = "ERR no answer: %s" % e
                took = time.monotonic() - began
                if took > slowest[0]:
                    slowest[:] = [took, command]
                return reply

            note("the clips are there", until(lambda: "probes=0" in app.send("DROPTEST") and "cues=4" in app.send("DROPTEST"), 30), app.send("DROPTEST"))
            # One cue that has a first file on the share and plays a copy from the disk.
            app.send("SELECT 3")
            app.send("ENCODEGOAL play")
            app.send("ENCODE")
            note("a clip from the share is converted while it is there", until(lambda: "DONE ok=1 cue=copy" in app.send("STATUS ENCODER"), 60), app.send("STATUS ENCODER"))
            app.send("SELECT 1")
            app.send("TAKE")
            note("the show is on air", until(lambda: seconds_of(app) > 1.0), app.status("DECK 1", "pos"))

            open(switch, "w").close()
            began, at = time.monotonic(), seconds_of(app)
            slowest[:] = [0.0, ""]
            ask("SELECT 2")
            ask("ENCODE")
            ask("SELECT 3")
            back = ask("ENCODEBACK")
            ask("SELECT 4")
            ask("ENCODE")
            for _ in range(60):
                ask("ENCODESET")
                time.sleep(0.1)
            reply = ask("STATUS ENCODER")
            note("the job on the dead drive ends by itself, in words",
                 until(lambda: 'ok=0' in app.send("STATUS ENCODER") and "stopped answering" in app.send("STATUS ENCODER"), 10), reply)
            note("and the next one runs", until(lambda: re.search(r'ok=1 cue=\w+ name="near', ask("STATUS ENCODER")), 40), app.send("STATUS ENCODER"))
            note("the way back is not a wait", slowest[0] < 0.5 or slowest[1] != "ENCODEBACK", "%.2f s, %s" % (slowest[0], back))
            note("the desk answers within half a second", slowest[0] < 0.5, "%.2f s for %s" % tuple(slowest))
            played, passed = seconds_of(app) - at, time.monotonic() - began
            note("and the show plays on, second for second", abs(played - passed) < 1.0, "%.1f s played in %.1f s" % (played, passed))

            os.remove(switch)
            app.send("STOP")
            time.sleep(2.5)
            app.send("SELECT 2")
            app.send("ENCODE")
            note("the drive is back: its clip is converted", until(lambda: re.search(r'ok=1 cue=\w+ name="a clip', app.send("STATUS ENCODER")), 60),
                 app.send("STATUS ENCODER"))
            app.log.flush()
            log = open(os.path.join(app.root, "app.log"), errors="replace").read()
            waits = re.findall(r"MAIN THREAD WAITS: .*", log)
            note("the main thread never waited for it", not waits, sorted(set(waits))[:6])
            if waits:
                print(log[log.index("MAIN THREAD WAITS"):][:3000])
            print("  slowest answer while it was gone: %.0f ms (%s)" % (slowest[0] * 1000, slowest[1]))
    finally:
        if os.path.exists(switch):
            os.remove(switch)
        shutil.rmtree(work, ignore_errors=True)
    for f in fails:
        print("FAIL: " + f)
    print("a drive that stops answering: %s" % ("FAILED (%d)" % len(fails) if fails else "the desk goes on"))
    return 1 if fails else 0


def seconds_of(app):
    text = app.status("DECK 1", "pos") or "0"
    total = 0.0
    for part in text.split(":"):
        total = total * 60 + float(part)
    return total


if __name__ == "__main__":
    sys.exit(main())
