#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Deckboy Pocket and game controllers, through SDL's virtual gamepad and stick.

Runs the desktop build of Pocket (deckboy-pocket, DECKBOY_BUILD_POCKET=ON) with
its own state folder and the demo list, on a private desktop on Windows so no
window appears. A virtual controller sends the same SDL events a real one
does. Pocket has one fixed map:

  GAMEPAD (A at the bottom)
  - it is listed;
  - D-pad down picks the next cue; held it repeats, and stops when let go;
  - A (confirm) is GO: the picked cue goes on air;
  - the right face button is STOP;
  - Back tapped does nothing; held one second, BLACK.
  FLIGHT STICK
  - button 1 is GO; the hat down picks the next cue.

Pocket's remote port is fixed (5510): nothing else may be using it.

    python tools/check_pocket_pads.py [--exe build/windows/Release/deckboy-pocket.exe]
"""

import argparse
import ctypes
import os
import re
import socket
import subprocess
import sys
import tempfile
import time

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PORT = 5510

SOUTH, EAST, BACK = 0, 1, 4
DPAD_DOWN = 12
HAT_DOWN = 4


def send(command, timeout=5.0):
    with socket.create_connection(("127.0.0.1", PORT), timeout=timeout) as s:
        s.settimeout(timeout)
        s.sendall((command + "\n").encode())
        data = b""
        while True:
            try:
                chunk = s.recv(65536)
            except socket.timeout:
                break
            if not chunk:
                break
            data += chunk
            if data.endswith(b"\n"):
                s.settimeout(0.3)
        return data.decode(errors="replace").strip()


def field(key):
    m = re.search(r"\b%s=(\S+)" % key, send("STATUS"))
    return m.group(1).strip('"') if m else None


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
    ap.add_argument("--exe", default=os.path.join(REPO, "build", "windows", "Release", "deckboy-pocket.exe"))
    args = ap.parse_args()
    try:
        with socket.create_connection(("127.0.0.1", PORT), timeout=0.5):
            print("check_pocket_pads: something already answers on port %d; close it first" % PORT)
            return 2
    except OSError:
        pass

    work = tempfile.mkdtemp(prefix="deckboy-pocket-pads-")
    # DECKBOY_POCKET_HOME, not DECKBOY_STATE_DIR: desktop Pocket sets the
    # latter from its own folder, so this check ran on the operator's desktop
    # Pocket list and wrote the demo list over it (again 2026-12-13).
    env = dict(os.environ, DECKBOY_POCKET_HOME=work, DECKBOY_POCKET_DEMO="1",
               SDL_AUDIODRIVER="dummy")
    kwargs = {}
    desktop = None
    user32 = None
    if os.name == "nt":
        user32 = ctypes.WinDLL("user32", use_last_error=True)
        user32.CreateDesktopW.restype = ctypes.c_void_p
        user32.CreateDesktopW.argtypes = [ctypes.c_wchar_p, ctypes.c_void_p, ctypes.c_void_p,
                                          ctypes.c_uint, ctypes.c_uint, ctypes.c_void_p]
        user32.CloseDesktop.argtypes = [ctypes.c_void_p]
        name = "DeckboyPocketPads"
        desktop = user32.CreateDesktopW(name, None, None, 0, 0x1FF, None)
        if desktop:
            startup = subprocess.STARTUPINFO()
            startup.lpDesktop = "WinSta0\\" + name
            kwargs.update(startupinfo=startup)
    log = open(os.path.join(work, "pocket.log"), "w")
    proc = subprocess.Popen([os.path.abspath(args.exe)], cwd=REPO, env=env, stdout=log, stderr=log, **kwargs)
    fails = []

    def note(name, ok, info=""):
        print("  %-56s %s" % (name, "ok" if ok else "FAIL  " + str(info)), flush=True)
        if not ok:
            fails.append(name)

    try:
        for _ in range(120):
            try:
                send("STATUS", 1.0)
                break
            except OSError:
                if proc.poll() is not None:
                    print("Pocket exited; log: %s" % os.path.join(work, "pocket.log"))
                    return 1
                time.sleep(0.5)
        print("check: Deckboy Pocket and game controllers\n")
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
        time.sleep(0.75)
        send("PADS VIRTUAL BUTTON %d 0" % DPAD_DOWN)
        time.sleep(0.2)
        held = int(field("selected") or 0)
        note("held, it repeats (past cue 3)", held >= 4, held)
        time.sleep(0.5)
        note("and stops when let go", int(field("selected") or 0) == held, field("selected"))

        send("SELECT 2")
        press("BUTTON", SOUTH)
        note("A (confirm) is GO: cue 2 on air", wait_for("active", "2") == "2", field("active"))
        press("BUTTON", EAST)
        note("the right face button is STOP", wait_for("active", "0") == "0", field("active"))

        press("BUTTON", BACK, hold=0.2)
        note("Back tapped: no black", field("blackout") == "off", field("blackout"))
        press("BUTTON", BACK, hold=1.3)
        note("Back held one second: BLACK", wait_for("blackout", "on") == "on", field("blackout"))
        send("BLACK OFF")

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
        send("SELECT 1")
        press("HAT", 0, down=HAT_DOWN, up=0)
        note("the hat down picks the next cue", wait_for("selected", "2") == "2", field("selected"))
        send("PADS VIRTUAL REMOVE")
    finally:
        proc.terminate()
        try:
            proc.wait(timeout=10)
        except subprocess.TimeoutExpired:
            proc.kill()
        log.close()
        if desktop:
            user32.CloseDesktop(desktop)

    print()
    if fails:
        print("pocket pads: %d FAILED (log: %s)" % (len(fails), os.path.join(work, "pocket.log")))
        return 1
    print("pocket pads: all cases pass")
    return 0


if __name__ == "__main__":
    sys.exit(main())
