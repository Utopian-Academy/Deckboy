"""Pocket's A/V SYNC (MENU > OUTPUT > A/V SYNC), on a desktop Pocket.

The A/V Sync card added on Pocket has its sound on; taken and measured
(AVSYNC ON) it reads in sync and calls itself a self-check; CALIBRATE takes
the median as the input's own offset and CALIBRATE OFF forgets it; the page
opens (VIEW MENU AVSYNC) and draws.

The room measurement (a CAMERA cue: the camera's picture and the phone's
microphone) needs a phone: it is not run here.

Usage: python tools/check_pocket_av_sync.py [--exe build/windows/Release/deckboy-pocket.exe]
"""

import argparse
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from check_loop_seam import send  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
failures = 0


def check(ok, name, detail=""):
    global failures
    print("  %-56s %s%s" % (name, "ok" if ok else "FAIL", ("  " + str(detail)) if detail else ""), flush=True)
    failures += not ok


def values(reply):
    return {k: float(v) for k, v in re.findall(r"(\w+)=([+-]?[\d.]+)", reply)}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--exe", default=os.path.join(ROOT, "build", "windows", "Release",
                                                  "deckboy-pocket.exe" if os.name == "nt" else "deckboy-pocket"))
    args = ap.parse_args()
    home = tempfile.mkdtemp(prefix="pocket-av-sync-")
    port = 5811
    env = dict(os.environ, DECKBOY_POCKET_HOME=home, DECKBOY_POCKET_PORT=str(port), DECKBOY_POCKET_WINDOW="480x1040",
               SDL_AUDIO_DRIVER="dummy", SDL_AUDIODRIVER="dummy")
    proc = subprocess.Popen([os.path.abspath(args.exe)], env=env, cwd=ROOT, stdout=subprocess.DEVNULL,
                            stderr=subprocess.DEVNULL)

    def cmd(text):
        return send(port, text).strip()

    try:
        for _ in range(80):
            try:
                send(port, "PING", timeout=1.0)
                break
            except OSError:
                time.sleep(0.5)
        time.sleep(1.5)
        check(cmd("ADD av-sync").startswith("OK"), "ADD av-sync")
        deck = [line for line in cmd("STATUS").splitlines() if line.startswith("DECK 1")][0]
        cues = deck.split("cues=")[1].split()[0]
        check(cmd("TAKE " + cues).startswith("OK"), "the card is taken")
        check(cmd("AVSYNC").startswith("ERR"), "closed, AVSYNC says how to open it")
        cmd("AVSYNC ON")
        time.sleep(12)
        reply = cmd("AVSYNC")
        v = values(reply)
        check(v.get("bursts", 0) >= 8 and v.get("flashes", 0) >= 8, "the card's flashes and bursts arrive", reply[:110])
        check(v.get("measurements", 0) >= 6 and abs(v.get("median", 999)) <= 30, "in sync, to under two frames",
              "%+.1f ms" % v.get("median", 999))
        check("source=self-check" in reply, "the card on Pocket is a self-check", reply[-30:])
        reply = cmd("AVSYNC CALIBRATE")
        check(reply.startswith("OK"), "CALIBRATE", reply)
        cal = values(cmd("AVSYNC")).get("calibration", 999)
        check(abs(cal - v.get("median", 0)) <= 30, "the calibration is the median it had", "%+.1f ms" % cal)
        cmd("AVSYNC CALIBRATE OFF")
        check(values(cmd("AVSYNC")).get("calibration", 999) == 0, "CALIBRATE OFF forgets it")
        check(cmd("VIEW MENU AVSYNC").startswith("OK"), "VIEW MENU AVSYNC opens the page")
        time.sleep(1.0)
        cmd("SNAP avsync-page.bmp")
        time.sleep(1.0)
        found = [os.path.join(dp, "avsync-page.bmp") for dp, _, fs in os.walk(home) if "avsync-page.bmp" in fs]
        check(bool(found) and os.path.getsize(found[0]) > 1000, "the page draws (SNAP)")
    finally:
        proc.terminate()
        try:
            proc.wait(10)
        except subprocess.TimeoutExpired:
            proc.kill()
        shutil.rmtree(home, ignore_errors=True)
    print("\npocket av sync: %s" % ("all cases pass" if not failures else "%d FAILED" % failures))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
