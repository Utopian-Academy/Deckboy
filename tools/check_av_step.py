"""Lip sync comes back at once after a pause in the sound.

A pause (the machine busy for a moment, a sound device glitch) stops the
sound while the picture runs on. The engine steers the picture to the sound
card's clock at no more than 0.5%, which is right for two clocks drifting
and far too slow for a step: a 70 ms freeze of the desk left the sound
+52..+59 ms late for about 7 s, at the edge of EBU R37 (60 ms late at most);
GitHub's busy runners read +62 mid-clip in check_av_sync. A step is now put
right at once.

On a clip whose beep is on its flash:
  - steady playback: no storm of realignments (at most 3 in 10 s). A
    detector misreading noise would realign again and again, which shows as
    stutter. A machine that really pauses realigns once per pause, and a
    busy one does pause: a Windows CI runner realigned twice in ten "steady"
    seconds, 30 busy cores here twice. On a quiet machine it is 0 (every
    unloaded run here, and 60 s on a real sound card, 2026-12-12) -- that is
    proven there, not on CI;
  - the whole desk frozen for 70 ms (ntdll on Windows, SIGSTOP elsewhere):
    a realignment, and one second later the engine's own error
    (av_err_ms) under the 30 ms line that starts one -- the old steering
    still had +48 ms then; the analyser's readings within EBU R37.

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

        def analyser():
            reply = db.send("SCOPES AVSYNC")
            values = {k: float(v) for k, v in re.findall(r"(\w+)=([+-]?[\d.]+)", reply)}
            return values.get("median", 999.0), int(values.get("measurements", 0))

        time.sleep(4.0)   # past the take's own settling
        _, settled = engine()
        time.sleep(10.0)
        err, steps = engine()
        check(settled >= 0 and steps - settled <= 3,
              "steady playback: no storm of realignments", "av_steps %d -> %d in 10 s" % (settled, steps))
        check(abs(err) <= 30, "steady playback: the engine's error under the 30 ms line", "%+.1f ms" % err)
        median, count = analyser()
        check(count >= 5 and -40 <= median <= 60, "steady playback: the analyser within EBU R37", "%+.1f ms" % median)

        freeze(db.proc.pid, 0.070)
        db.send("SCOPES AVSYNC RESET")
        time.sleep(1.0)
        err, after = engine()
        check(after >= steps + 1, "a 70 ms freeze: realigned", "av_steps %d -> %d" % (steps, after))
        check(abs(err) <= 30, "one second after, the engine's error under the 30 ms line", "%+.1f ms" % err)
        time.sleep(3.5)
        median, count = analyser()
        check(count >= 3 and -40 <= median <= 60, "the readings after, within EBU R37",
              "%+.1f ms over %d" % (median, count))
    print("\nav step: %s" % ("all cases pass" if not failures else "%d FAILED" % failures))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
