"""Lip sync comes back at once after a pause in the sound.

A pause (the machine busy for a moment, a sound device glitch) stops the
sound while the picture runs on. The engine steers the picture to the sound
card's clock at no more than 0.5%, which is right for two clocks drifting
and far too slow for a step: a 70 ms freeze of the desk left the sound
+52..+59 ms late for about 7 s, at the edge of EBU R37 (60 ms late at most);
GitHub's busy runners read +62 mid-clip in check_av_sync. A step is now put
right at once.

On a clip whose beep is on its flash:
  - steady playback: lip sync stays bounded -- the engine's own error,
    sampled five times a second for ten seconds, never past 50 ms -- and no
    storm (more than one realignment a second would be the detector
    oscillating). A loaded machine does realign: its picture and sound
    clocks drift apart faster than the 0.5% steering can follow, the error
    really builds past 30 ms, and the step takes it back (30 busy cores here:
    one every 6-7 s, each at -33..-40 ms, the log's "av step" lines; a
    Windows CI runner: four in ten seconds). Without the step the same
    machine drifted to 150 ms before snapping. On a quiet machine it is 0
    (every unloaded run here, 40 s; 60 s on a real sound card, 2026-12-12) --
    proven there, not on CI;
  - the whole desk frozen for 70 ms (ntdll on Windows, SIGSTOP elsewhere):
    a realignment -- a step (av_steps), or a break (av_breaks) when a busy
    runner stretches the freeze past 150 ms and the picture is re-anchored
    without the step's hold -- and one second later the engine's own error
    (av_err_ms) under the 30 ms line that starts one -- the old steering
    still had +48 ms then; the analyser's readings within EBU R37.
    A busy machine has the sound up to 20 ms EARLY before the freeze (here
    with 8 busy loops on 4 cores: -11.7 before, +15.1 one second after, and
    rightly no step: the line was never crossed. CI, 2026-12-23: +16.0).
    The lateness adds up, so the next freeze crosses it: up to three.

Usage: python tools/check_av_step.py [--exe build/windows/Release/Deckboy.exe]
"""

import argparse
import os
import re
import signal
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from check_desk_name import free_port  # noqa: E402

FREEZES = 3
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
failures = 0


def check(ok, name, detail=""):
    global failures
    print("  %-56s %s%s" % (name, "ok" if ok else "FAIL", ("  " + str(detail)) if detail else ""), flush=True)
    failures += not ok


def freeze(pid, seconds):
    if os.name == "nt":
        import ctypes
        ntdll = ctypes.WinDLL("ntdll")
        kernel32 = ctypes.WinDLL("kernel32")
        handle = kernel32.OpenProcess(0x0800, False, pid)   # PROCESS_SUSPEND_RESUME
        ntdll.NtSuspendProcess(handle)
        time.sleep(seconds)
        ntdll.NtResumeProcess(handle)
        kernel32.CloseHandle(handle)
    else:
        os.kill(pid, signal.SIGSTOP)
        time.sleep(seconds)
        os.kill(pid, signal.SIGCONT)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--exe", default=os.path.join(ROOT, "build", "windows", "Release",
                                                  "Deckboy.exe" if os.name == "nt" else "Deckboy"))
    args = ap.parse_args()
    work = tempfile.mkdtemp(prefix="av-step-")
    clip = os.path.join(work, "matched.mov")
    subprocess.run([
        "ffmpeg", "-v", "error", "-y",
        "-f", "lavfi", "-i", "testsrc2=s=640x360:r=60:d=60",
        "-f", "lavfi", "-i", "sine=frequency=1000:sample_rate=48000:duration=60",
        "-filter_complex",
        "[0:v]drawbox=x=0:y=0:w=iw:h=ih:c=white:t=fill:enable='lt(mod(t,1),1/60)'[v];"
        "[1:a]volume=enable='gte(mod(t,1),1/60)':volume=0[a]",
        "-map", "[v]", "-map", "[a]", "-c:v", "libx264", "-pix_fmt", "yuv420p", "-c:a", "pcm_s16le", clip],
        check=True)
    os.environ["SDL_AUDIO_DRIVER"] = "dummy"
    os.environ["SDL_AUDIODRIVER"] = "dummy"
    os.environ["DECKBOY_HIDE_WINDOWS"] = "1"
    from deckboy_harness import Deckboy
    harness = argparse.Namespace(exe=os.path.abspath(args.exe), port=free_port(), keep=False, ffmpeg="")

    with Deckboy(harness, "deckboy-av-step-", extra_args=["--import", clip]) as db:
        for _ in range(120):
            if db.send("SELECT 1").strip().startswith("OK"):
                break
            time.sleep(0.25)
        for text in ("MASTERVOL 100", "OUTPUT SELECT 1", "OUTPUT ON", "SELECT 1", "TAKE", "SCOPES AVSYNC ON"):
            db.send(text)

        def engine():
            status = db.send("STATUS")
            err = re.search(r"av_err_ms=([-\d.]+)", status)
            steps = re.search(r"av_steps=(\d+)", status)
            return (float(err.group(1)) if err else 999.0), (int(steps.group(1)) if steps else -1)

        def breaks():
            found = re.search(r"av_breaks=(\d+)", db.send("STATUS"))
            return int(found.group(1)) if found else -1

        def analyser():
            reply = db.send("SCOPES AVSYNC")
            values = {k: float(v) for k, v in re.findall(r"(\w+)=([+-]?[\d.]+)", reply)}
            return values.get("median", 999.0), int(values.get("measurements", 0))

        time.sleep(4.0)   # past the take's own settling
        _, settled = engine()
        worst = 0.0
        end = time.time() + 10.0
        while time.time() < end:
            err, _ = engine()
            worst = max(worst, abs(err))
            time.sleep(0.2)
        err, steps = engine()
        check(settled >= 0 and worst <= 50, "steady playback: lip sync bounded (the engine's error)",
              "worst %.1f ms over 10 s, av_steps %d -> %d" % (worst, settled, steps))
        check(steps - settled <= 10, "steady playback: no storm of realignments",
              "%d in 10 s" % (steps - settled))
        median, count = analyser()
        check(count >= 5 and -40 <= median <= 60, "steady playback: the analyser within EBU R37", "%+.1f ms" % median)

        broke = breaks()
        before = []
        for _ in range(FREEZES):
            before.append(engine()[0])
            freeze(db.proc.pid, 0.070)
            db.send("SCOPES AVSYNC RESET")
            time.sleep(1.0)
            err, after = engine()
            broke_after = breaks()
            realigned = after >= steps + 1 or broke_after >= broke + 1
            if realigned or abs(err) > 30:
                break   # past the line and still there is a failure, however often it is frozen
        check(broke >= 0 and realigned, "a 70 ms freeze: realigned",
              "av_steps %d -> %d, av_breaks %d -> %d; freeze %d, the error before each: %s ms"
              % (steps, after, broke, broke_after, len(before), ", ".join("%+.1f" % b for b in before)))
        check(abs(err) <= 30, "one second after, the engine's error under the 30 ms line", "%+.1f ms" % err)
        # Three readings (one a second; a starved machine gives fewer, so up to 8 s).
        end = time.time() + 8.0
        median, count = analyser()
        while count < 3 and time.time() < end:
            time.sleep(0.5)
            median, count = analyser()
        check(count >= 3 and -40 <= median <= 60, "the readings after, within EBU R37",
              "%+.1f ms over %d" % (median, count))
    print("\nav step: %s" % ("all cases pass" if not failures else "%d FAILED" % failures))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
