"""Deckboy Mini and game controllers, through SDL's virtual gamepad and stick.

A virtual controller sends the same SDL events a real one does, so this runs
with no controller in the room (CI included). Mini has one fixed map:

  GAMEPAD (A at the bottom)
  - it is listed;
  - D-pad down picks the next cue; held it repeats, and stops when let go;
  - A (confirm) is GO: the picked cue goes on air;
  - the right face button is STOP;
  - D-pad right takes the cue after the one on air;
  - Back tapped does nothing; held one second, BLACKOUT.
  FLIGHT STICK
  - button 1 is GO; the hat down picks the next cue.

    python tools/check_mini_pads.py [--exe build/windows/Release/deckboy-mini.exe]
"""

import argparse
import os
import re
import socket
import subprocess
import sys
import tempfile
import time

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PORT = 5823

# SDL3's gamepad numbers
SOUTH, EAST, BACK = 0, 1, 4
DPAD_DOWN, DPAD_RIGHT = 12, 14
HAT_DOWN = 4


def send(command, timeout=5.0):
    with socket.create_connection(("127.0.0.1", PORT), timeout=timeout) as s:
        s.settimeout(timeout)
        s.sendall((command + "\n").encode())
        data = b""
        end = time.time() + timeout
        while time.time() < end:
            try:
                chunk = s.recv(65536)
            except socket.timeout:
                break
            if not chunk:
                break
            data += chunk
            if data.endswith(b"\n"):
                time.sleep(0.05)
                s.settimeout(0.2)
        return data.decode(errors="replace").strip()


def field(key):
    m = re.search(r"\b%s=(\S+)" % key, send("STATUS"))
    return m.group(1) if m else None


def wait_for(key, want, seconds=3.0):
    end = time.time() + seconds
    got = field(key)
    while time.time() < end and got != want:
        time.sleep(0.1)
        got = field(key)
    return got


def press(kind, index, hold=0.08, down=1, up=0):
    send("PADS VIRTUAL %s %d %d" % (kind, index, down))
    time.sleep(hold)
    send("PADS VIRTUAL %s %d %d" % (kind, index, up))
    time.sleep(0.25)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--exe", default=os.path.join(REPO, "build", "windows", "Release", "deckboy-mini.exe"))
    args = ap.parse_args()
    work = tempfile.mkdtemp(prefix="deckboy-mini-pads-")
    clips = []
    for n in range(6):
        path = os.path.join(work, "clip%d.wav" % (n + 1))
        subprocess.run(["ffmpeg", "-y", "-v", "error", "-f", "lavfi", "-i",
                        "anullsrc=r=48000:cl=stereo", "-t", "20", path], capture_output=True)
        clips.append(path)
    fails = []

    def note(name, ok, info=""):
        print("  %-56s %s" % (name, "ok" if ok else "FAIL  " + str(info)), flush=True)
        if not ok:
            fails.append(name)

    env = dict(os.environ)
    env.pop("NO_COLOR", None)
    proc = subprocess.Popen([os.path.abspath(args.exe), "--window", "--paused", "--plain", "--port", str(PORT)] + clips,
                            cwd=os.path.dirname(os.path.abspath(args.exe)), env=env,
                            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, stdin=subprocess.DEVNULL)
    try:
        for _ in range(60):
            try:
                send("PING", 1.0)
                break
            except OSError:
                time.sleep(0.5)
        print("check: Deckboy Mini and game controllers\n")
        send("STOP")
        send("SELECT 1")

        reply = send("PADS VIRTUAL ADD GAMEPAD")
        note("a virtual gamepad", reply.startswith("OK"), reply)
        time.sleep(0.6)
        reply = send("PADS")
        note("listed, A at the bottom", "Deckboy test gamepad (gamepad, A bottom)" in reply, reply)

        press("BUTTON", DPAD_DOWN)
        note("D-pad down picks the next cue", wait_for("selected", "2") == "2", field("selected"))
        send("PADS VIRTUAL BUTTON %d 1" % DPAD_DOWN)
        time.sleep(0.75)   # the press, then a repeat at 0.4 s and every 0.12 s
        send("PADS VIRTUAL BUTTON %d 0" % DPAD_DOWN)
        time.sleep(0.2)
        held = int(field("selected") or 0)
        note("held, it repeats (past cue 3)", held >= 4, held)
        time.sleep(0.5)
        note("and stops when let go", int(field("selected") or 0) == held, field("selected"))

        send("SELECT 2")
        press("BUTTON", SOUTH)
        note("A (confirm) is GO: cue 2 on air", wait_for("active", "2") == "2", field("active"))
        press("BUTTON", DPAD_RIGHT)
        note("D-pad right takes the cue after", wait_for("active", "3") == "3", field("active"))
        press("BUTTON", EAST)
        note("the right face button is STOP", wait_for("active", "0") == "0", field("active"))

        press("BUTTON", BACK, hold=0.2)
        note("Back tapped: no blackout", field("blackout") == "off", field("blackout"))
        press("BUTTON", BACK, hold=1.3)
        note("Back held one second: BLACKOUT", wait_for("blackout", "on") == "on", field("blackout"))
        send("BLACKOUT OFF")

        reply = send("PADS VIRTUAL REMOVE")
        time.sleep(0.6)
        note("removed, and no longer listed", reply.startswith("OK") and "test gamepad" not in send("PADS"),
             send("PADS"))

        reply = send("PADS VIRTUAL ADD")
        time.sleep(0.6)
        note("a virtual flight stick", reply.startswith("OK") and "(joystick)" in send("PADS"), send("PADS"))
        send("SELECT 1")
        press("BUTTON", 0)
        note("its button 1 is GO", wait_for("active", "1") == "1", field("active"))
        press("HAT", 0, down=HAT_DOWN, up=0)
        note("the hat down picks the next cue", wait_for("selected", "2") == "2", field("selected"))
        send("PADS VIRTUAL REMOVE")
    finally:
        try:
            send("QUIT", 2.0)
        except OSError:
            pass
        try:
            proc.wait(timeout=10)
        except subprocess.TimeoutExpired:
            proc.kill()

    print()
    if fails:
        print("mini pads: %d FAILED" % len(fails))
        return 1
    print("mini pads: all cases pass")
    return 0


if __name__ == "__main__":
    sys.exit(main())
