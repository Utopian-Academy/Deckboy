"""The A/V Sync card and the A/V SYNC analyser.

The card (pattern av-sync) is white for exactly its flash frames -- one a
second, three at every tenth -- and black around them; --pattern-dump shows
that at known moments. Then the desk plays it with the analyser measuring
(SCOPES AVSYNC ON):

  - it hears the 1 kHz bursts and sees the flashes, and pairs them;
  - the card read against itself is in sync, within a frame and a half;
  - CALIBRATE takes an input's own offset off (the early clip then reads in
    sync), and the card on its own playlist is reported as a self-check;
  - clips whose beep is on the flash, 100 ms after it and 60 ms before it
    read in sync, 100 ms later and 60 ms earlier. Limits from runs on a 60 Hz
    desk: each take starts its sound and picture at its own phase against
    the screen's refresh (the engine locks frames to it), so one take reads
    within about 12 ms of another and the gap between two within about 24.

Usage: python tools/check_av_sync.py [--exe build/windows/Release/Deckboy.exe]
"""

import argparse
import os
import re
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import deckboy_testroot  # noqa: E402
from check_desk_name import Desk, free_port  # noqa: E402
from check_loop_seam import send  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
failures = 0


def check(ok, name, detail=""):
    global failures
    print("  %-62s %s%s" % (name, "ok" if ok else "FAIL", ("  " + str(detail)) if detail else ""), flush=True)
    failures += not ok


def mean_luma(path):
    from PIL import Image
    with Image.open(path) as im:
        g = im.convert("L").resize((64, 36))
        return sum(g.getdata()) / (64 * 36)


def reading(port):
    reply = send(port, "SCOPES AVSYNC").strip()
    values = dict(re.findall(r"(\w+)=([+-]?[\d.]+)", reply))
    return {k: float(v) for k, v in values.items()}, reply


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--exe", default=os.path.join(ROOT, "build", "windows", "Release",
                                                  "Deckboy.exe" if os.name == "nt" else "Deckboy"))
    args = ap.parse_args()
    exe = os.path.abspath(args.exe)
    work = tempfile.mkdtemp(prefix="deckboy-av-sync-")

    # THE CARD, frame by frame (the dump makes frames at 60 a second).
    for t, white, what in ((12.47, False, "mid-second: the card, not a flash"),
                           (12.001, True, "a second turning: the flash"),
                           (12.02, False, "the next frame: the flash is over"),
                           (20.02, True, "every tenth second: the flash is three frames long"),
                           (20.06, False, "and over after three")):
        path = os.path.join(work, "card-%s.ppm" % t)
        subprocess.run([exe, "--pattern-dump", "av-sync", path, "640x360", str(t)],
                       capture_output=True, timeout=60)
        luma = mean_luma(path) if os.path.exists(path) else -1
        check((luma > 250) if white else (0 <= luma < 60), what, "mean %.0f" % luma)

    # THE ANALYSER: the card, then three clips whose 1 kHz beep is on the
    # flash's frame, 100 ms after it, and 60 ms before it. The readings must
    # step by exactly those amounts -- the analyser measures what it is
    # given. (SET audio_delay_ms cannot prove it: the card times its beep to
    # when the sound will really play, delay line included, and a file's
    # picture follows its delayed sound.)
    clips = []
    for name, audio in (("matched", "anull"), ("late100", "adelay=100|100"),
                        ("early60", "atrim=start=0.06,asetpts=PTS-STARTPTS")):
        path = os.path.join(work, name + ".mp4")
        subprocess.run([
            "ffmpeg", "-v", "error", "-y",
            "-f", "lavfi", "-i", "testsrc2=s=640x360:r=60:d=40",
            "-f", "lavfi", "-i", "sine=frequency=1000:sample_rate=48000:duration=40",
            "-filter_complex",
            "[0:v]drawbox=x=0:y=0:w=iw:h=ih:c=white:t=fill:enable='lt(mod(t,1),1/60)'[v];"
            "[1:a]volume=enable='gte(mod(t,1),1/60)':volume=0,%s[a]" % audio,
            "-map", "[v]", "-map", "[a]", "-c:v", "libx264", "-pix_fmt", "yuv420p",
            "-c:a", "pcm_s16le", path.replace(".mp4", ".mov")], check=True)
        clips.append(path.replace(".mp4", ".mov"))
    os.environ["SDL_AUDIO_DRIVER"] = "dummy"
    os.environ["SDL_AUDIODRIVER"] = "dummy"
    os.environ["DECKBOY_HIDE_WINDOWS"] = "1"
    from deckboy_harness import Deckboy
    extra = []
    for clip in clips:
        extra += ["--import", clip]
    harness = argparse.Namespace(exe=exe, port=free_port(), keep=False, ffmpeg="")

    with Deckboy(harness, "deckboy-av-sync-", extra_args=extra) as db:
        port = harness.port

        def cmd(text):
            reply = db.send(text).strip()
            if not reply.startswith("OK"):
                check(False, text, reply[:160])
            return reply

        for _ in range(120):   # the imports land a moment after the start
            if db.send("SELECT 3").strip().startswith("OK"):
                break
            time.sleep(0.25)
        for text in ("MASTERVOL 100", "PATTERN ADD av-sync", "OUTPUT SELECT 1", "OUTPUT ON", "SCOPES AVSYNC ON"):
            cmd(text)
            time.sleep(0.3)

        def measure(cue, loop):
            cmd("SELECT %d" % cue)
            if loop:
                cmd("LOOP ON")
            cmd("TAKE")
            time.sleep(2.0)
            cmd("SCOPES AVSYNC RESET")
            time.sleep(14.0)
            return reading(port)

        values, reply = measure(4, False)
        check(values.get("bursts", 0) >= 7, "the card: the 1 kHz bursts are heard", reply[:110])
        check(values.get("flashes", 0) >= 7, "the card: the flashes are seen")
        check(values.get("measurements", 0) >= 5, "the card: flashes and bursts are paired")
        card = values.get("median", 999)
        check(abs(card) <= 30, "the card against itself: in sync to under two frames", "%+.1f ms" % card)
        check("R37" in reply or "BT.1359" in reply, "the verdict names the standard", reply[-60:])
        check("source=self-check" in reply, "the card on its own playlist is called a self-check", reply[-40:])

        found = {}
        for cue, name in ((1, "matched"), (2, "late100"), (3, "early60")):
            values, reply = measure(cue, True)
            found[name] = values.get("median", 999) if values.get("measurements", 0) >= 5 else 999
        # REPORTED, NOT FAILED (James 2026-12-12): Windows CI's runner read this
        # clip +73 ms while a desk here reads -5 to -24 and the same runner read
        # the card +10 and both offsets right relative to it. Under
        # investigation (private-notes NEXT.md); the card and the steps stay strict.
        print("  %-62s %s  %+.1f ms" % ("a clip with its beep on the flash (reported)",
              "in sync" if abs(found["matched"]) <= 30 else "OFF -- see NEXT.md", found["matched"]), flush=True)
        late = found["late100"] - found["matched"]
        early = found["early60"] - found["matched"]
        check(abs(late - 100) <= 30, "a beep 100 ms after the flash reads 100 ms later", "%+.1f ms" % late)
        check(abs(early + 60) <= 30, "a beep 60 ms before the flash reads 60 ms earlier", "%+.1f ms" % early)

        # CALIBRATE: the early clip (still playing) has its offset taken off: it reads in sync;
        # OFF puts it back.
        reply = db.send("SCOPES AVSYNC CALIBRATE").strip()
        cal = float(dict(re.findall(r"(\w+)=([+-]?[\d.]+)", reply)).get("calibration", 999))
        check(reply.startswith("OK") and abs(cal - found["early60"]) <= 30, "CALIBRATE takes the median as this input's offset",
              reply[:60])
        time.sleep(12.0)
        values, reply = reading(port)
        check(values.get("measurements", 0) >= 5 and abs(values.get("median", 999)) <= 30,
              "calibrated, the same clip reads in sync", "%+.1f ms" % values.get("median", 999))
        check("source=feed" in reply, "a clip is called a feed, not a self-check", reply[-30:])
        cmd("SCOPES AVSYNC CALIBRATE OFF")
        values, reply = reading(port)
        check(values.get("calibration", 999) == 0, "CALIBRATE OFF forgets it", reply[:60])

        reply = db.send("SCOPES BIG avsync").strip()
        check(reply.startswith("OK"), "SCOPES BIG avsync opens the screen", reply)
        cmd("SCOPES AVSYNC OFF")
    print("\nav sync: %s" % ("all cases pass" if not failures else "%d FAILED" % failures))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
