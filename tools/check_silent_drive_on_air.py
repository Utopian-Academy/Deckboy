#!/usr/bin/env python3
"""The clip on air is on a network drive, and the drive drops out.

WHY THIS EXISTS. A read from a share that has gone does not fail, it waits, and
nothing in the program can end it. The decoder of the clip on air sat in that
read, STOP and the next TAKE waited for the decoder, and the whole desk stood
still with every output on it (engine/guarded_file.hpp).

HOW. The library of check_encoder_silent_drive.py makes calls about one folder
wait while a switch file exists; here it holds up reads of files already open
there too. A clip from that folder goes on air, the drive drops out, and:

  1. TAKE of a clip on this computer answers within half a second, and plays;
  2. STOP of a clip on the dead drive does too, and so does a change of its sound
     track, which is refused in words;
  3. the desk closes without waiting for the drive.

Linux only, because of how the drive is made to hang.

    python3 tools/check_silent_drive_on_air.py --exe build/Deckboy
"""

import os
import shutil
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from check_encoder_silent_drive import SHIM, seconds_of  # noqa: E402
from deckboy_harness import Deckboy, find_ffmpeg, parse_args  # noqa: E402

READS = r"""
static void held(int fd) {
  const char* folder = getenv("DEAD_DRIVE"); const char* sw = getenv("DEAD_SWITCH");
  if (!folder || !sw || fd < 3 || syscall(SYS_faccessat, AT_FDCWD, sw, F_OK) != 0) return;
  char link[64], path[1024];
  snprintf(link, sizeof link, "/proc/self/fd/%d", fd);
  long n = syscall(SYS_readlinkat, AT_FDCWD, link, path, sizeof path - 1);
  if (n <= 0) return;
  path[n] = 0;
  drive("read", path);
}
ssize_t read(int fd, void* b, size_t n) { REAL(read); held(fd); return real(fd, b, n); }
ssize_t pread(int fd, void* b, size_t n, off_t o) { REAL(pread); held(fd); return real(fd, b, n, o); }
size_t fread(void* b, size_t s, size_t n, FILE* f) { REAL(fread); held(fileno(f)); return real(b, s, n, f); }
"""


def main():
    args = parse_args(__doc__.split("\n")[0], 5879)
    if not sys.platform.startswith("linux") or not shutil.which("cc"):
        print("a drive that drops out under the clip on air: needs Linux and a C compiler, skipped")
        return 0
    ffmpeg = find_ffmpeg(args.exe, args.ffmpeg)
    if not ffmpeg:
        print("no ffmpeg: this check needs one")
        return 1
    os.environ.setdefault("SDL_AUDIO_DRIVER", "dummy")
    print("check: the clip on air is on a drive that drops out")
    work = tempfile.mkdtemp(prefix="deckboy-dead-on-air-")
    share, disk, switch = os.path.join(work, "share"), os.path.join(work, "disk"), os.path.join(work, "dropped-out")
    os.makedirs(share)
    os.makedirs(disk)
    source, shim = os.path.join(work, "shim.c"), os.path.join(work, "shim.so")
    with open(source, "w") as f:
        f.write(SHIM + READS)
    subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-w", "-o", shim, source, "-ldl"], check=True)

    def make(path, seconds):
        # Big enough that a decoder cannot have read it all before the drive goes.
        subprocess.run([ffmpeg, "-v", "error", "-y", "-f", "lavfi", "-i", "testsrc2=s=1280x720:r=25", "-f", "lavfi", "-i", "sine=440",
                        "-f", "lavfi", "-i", "sine=880", "-map", "0", "-map", "1", "-map", "2", "-t", str(seconds), "-c:v", "mjpeg",
                        "-q:v", "3", "-pix_fmt", "yuvj420p", "-c:a", "pcm_s16le", path], check=True)
        return path

    away = make(os.path.join(share, "on the share.mov"), 60)
    near = make(os.path.join(disk, "near.mov"), 20)
    fails = []

    def note(name, ok, extra=""):
        print("  %-72s %s" % (name, "ok" if ok else "FAIL  " + str(extra)))
        if not ok:
            fails.append(name)

    os.environ.update(LD_PRELOAD=shim, DEAD_DRIVE=share, DEAD_SWITCH=switch, DECKBOY_TEST_NETWORK_DRIVE=share)
    app = Deckboy(args, prefix="deckboy-dead-on-air-", extra_args=["--import", away, "--import", near])
    try:
        with app:
            os.environ.pop("LD_PRELOAD", None)

            def until(what, seconds=15):
                end = time.monotonic() + seconds
                while time.monotonic() < end:
                    if what():
                        return True
                    time.sleep(0.1)
                return bool(what())

            def ask(command):
                """The reply, and how long the desk took over it and the next one."""
                began = time.monotonic()
                try:
                    reply = app.send(command)
                    app.send("DROPTEST")   # runs on the main thread, after it
                except OSError as e:
                    reply = "ERR no answer: %s" % e
                return reply, time.monotonic() - began

            def on_air(index):
                app.send("SELECT %d" % index)
                app.send("TAKE")
                return until(lambda: seconds_of(app) > 1.0)

            note("the clips are there", until(lambda: "probes=0" in app.send("DROPTEST") and "cues=2" in app.send("DROPTEST"), 30), app.send("DROPTEST"))
            note("a clip from the share plays", on_air(1))
            open(switch, "w").close()
            time.sleep(2.5)   # the queue runs dry and the decoder is in the read
            app.send("SELECT 2")
            reply, took = ask("TAKE")
            note("TAKE of another clip does not wait for the drive", took < 0.5, "%.2f s, %s" % (took, reply))
            at = seconds_of(app)
            note("and it plays", until(lambda: seconds_of(app) > at + 1.0, 5), "%.2f" % seconds_of(app))
            os.remove(switch)
            time.sleep(0.5)

            note("the drive is back: its clip plays again", on_air(1))
            open(switch, "w").close()
            time.sleep(2.5)
            reply, took = ask("AUDIOTRACK 2")
            note("another sound track is refused, and at once", took < 0.8 and reply.startswith("ERR"), "%.2f s, %s" % (took, reply))
            reply, took = ask("STOP")
            note("STOP does not wait for the drive", took < 0.5, "%.2f s, %s" % (took, reply))
            os.remove(switch)
            time.sleep(0.5)

            note("and once more", on_air(1))
            open(switch, "w").close()
            time.sleep(2.0)
            app.log.flush()
            log = open(os.path.join(app.root, "app.log"), errors="replace").read()
            note("the main thread never went to the drive", "MAIN THREAD WAITS" not in log,
                 log[max(0, log.find("MAIN THREAD WAITS")):][:1500])
            began = time.monotonic()
        note("the desk closes without waiting for it", time.monotonic() - began < 8.0, "%.1f s" % (time.monotonic() - began))
    finally:
        if os.path.exists(switch):
            os.remove(switch)
        shutil.rmtree(work, ignore_errors=True)
    for f in fails:
        print("FAIL: " + f)
    print("a drive that drops out under the clip on air: %s" % ("FAILED (%d)" % len(fails) if fails else "the desk goes on"))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
