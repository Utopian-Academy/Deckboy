#!/usr/bin/env python3
"""Editable keyboard shortcuts (Settings > Control > KEYBOARD SHORTCUTS).

Keys are pressed with the KEY verb, which puts the same SDL key events on the
queue that a keyboard does. Cases:

  - Factory is in use at first, and B is BLACKOUT;
  - SET blackout F5: "My keys" is made and in use; F5 is BLACKOUT, and B
    (moved away) does nothing;
  - a key another action has MOVES: SET loop F5 leaves BLACKOUT with no key,
    and UNDO puts it back;
  - a cue's hotkey: TRIGGER KEY F7 on a cue takes F7 off the action that had it;
  - the panic key moves (SET stop_all Ctrl+K) and Ctrl+K stops every deck;
  - Esc cannot be set;
  - EXPORT, back to Factory, IMPORT: the file's keys come back as a profile;
  - after a restart: the profile in use and its keys are kept (desk settings).

    py -3 tools/check_shortcuts.py [--exe build/windows/Release/Deckboy.exe]
"""
import argparse
import os
import re
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import deckboy_testroot  # noqa: E402
from check_loop_seam import send  # noqa: E402

failures = 0


def check(ok, name, detail=""):
    global failures
    print("  %-66s %s" % (name, "ok" if ok else "FAIL  %s" % (detail,)), flush=True)
    if not ok:
        failures += 1


def field(port, key, line_prefix="DECK 1 "):
    text = send(port, "STATUS")
    line = next((l for l in text.splitlines() if l.startswith(line_prefix)), text)
    m = re.search(r'\b%s="?([^"\s]*)"?' % key, line) or re.search(r'\b%s="?([^"\s]*)"?' % key, text)
    return m.group(1) if m else None


def wait_for(fn, want, seconds=3.0):
    end = time.time() + seconds
    got = fn()
    while time.time() < end and got != want:
        time.sleep(0.1)
        got = fn()
    return got


def keys(port):
    """action -> keys text, and the profile, from SHORTCUTS LIST."""
    reply = send(port, "SHORTCUTS LIST")
    out = {}
    profile = None
    for part in reply.split(" | "):
        part = part.strip()
        if part.startswith("OK"):
            part = part.split(":", 1)[-1].strip()
        if "=" not in part:
            continue
        k, v = part.split("=", 1)
        if k == "profile":
            profile = v
        else:
            out[k] = v
    return profile, out


def press(port, key):
    send(port, "KEY " + key)
    time.sleep(0.35)


class Desk:
    def __init__(self, exe, root, port, show):
        env = dict(os.environ, DECKBOY_ROOT=root, DECKBOY_COMPANION_PORT=str(port), DECKBOY_HIDE_WINDOWS="1",
                   DECKBOY_SURF_MOON_AGE="14.77")
        self.out = open(os.path.join(root, "log-%d.txt" % int(time.time() * 1000)), "w")
        self.proc = subprocess.Popen([exe, show], env=env, cwd=os.path.dirname(exe), stdout=self.out,
                                     stderr=subprocess.STDOUT)
        for _ in range(120):
            try:
                send(port, "HELP", timeout=1.0)
                break
            except OSError:
                time.sleep(0.5)
        time.sleep(1.5)
        send(port, "MASTERVOL 0")

    def close(self):
        self.proc.terminate()
        try:
            self.proc.wait(timeout=15)
        except subprocess.TimeoutExpired:
            self.proc.kill()
        self.out.close()


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--exe", default=os.path.join(HERE, "..", "build", "windows", "Release", "Deckboy.exe"))
    ap.add_argument("--port", type=int, default=5750)
    args = ap.parse_args()
    exe = os.path.abspath(args.exe)
    print("check: editable keyboard shortcuts\n")

    root = tempfile.mkdtemp(prefix="deckboy-shortcuts-")
    os.makedirs(os.path.join(root, "data"), exist_ok=True)
    deckboy_testroot.populate(root)
    show = os.path.join(root, "keys.deckboy")
    with open(show, "w", encoding="utf-8") as f:
        f.write("title\tKeys\nupdate_check\t0\n")
    port = args.port
    exported = os.path.join(root, "Stage keys.txt")

    desk = Desk(exe, root, port, show)
    try:
        for c in ("PATTERN ADD full-red", "PATTERN ADD full-green", "PATTERN ADD full-blue", "TRANSITION CUT"):
            send(port, c)
        send(port, "SELECT 1")

        profile, k = keys(port)
        check(profile == "Factory" and k.get("blackout") == "B", "Factory at first; B is BLACKOUT", (profile, k.get("blackout")))
        press(port, "B")
        check(wait_for(lambda: field(port, "blackout"), "on") == "on", "B: blackout on", field(port, "blackout"))
        press(port, "B")
        check(wait_for(lambda: field(port, "blackout"), "off") == "off", "B again: off", field(port, "blackout"))

        reply = send(port, "SHORTCUTS SET blackout 1 F5")
        profile, k = keys(port)
        check(reply.startswith("OK") and profile == "My keys" and k.get("blackout") == "F5",
              "SET blackout F5: \"My keys\" made and in use", (reply, profile, k.get("blackout")))
        press(port, "F5")
        check(wait_for(lambda: field(port, "blackout"), "on") == "on", "F5 is BLACKOUT now", field(port, "blackout"))
        press(port, "B")
        time.sleep(0.3)
        check(field(port, "blackout") == "on", "B, moved away, does nothing", field(port, "blackout"))
        press(port, "F5")
        check(wait_for(lambda: field(port, "blackout"), "off") == "off", "F5 again: off", field(port, "blackout"))

        reply = send(port, "SHORTCUTS SET loop 1 F5")
        profile, k = keys(port)
        check("moved here" in reply and k.get("loop") == "F5" and k.get("blackout") == "",
              "a key another action has MOVES (BLACKOUT left with none)", (reply, k.get("loop"), k.get("blackout")))
        send(port, "UNDO")
        time.sleep(0.3)
        profile, k = keys(port)
        check(k.get("blackout") == "F5" and k.get("loop") == "L", "UNDO puts it back", (k.get("blackout"), k.get("loop")))

        send(port, "SHORTCUTS SET jump_live 2 F7")
        send(port, "SELECT 2")
        reply = send(port, "TRIGGER KEY F7")
        profile, k = keys(port)
        check(reply.startswith("OK") and "F7" not in k.get("jump_live", ""),
              "a cue's hotkey takes F7 off the action that had it", (reply, k.get("jump_live")))

        reply = send(port, "SHORTCUTS SET stop_all 1 Ctrl+K")
        clip = os.path.join(root, "clip.mp4")
        subprocess.run(["ffmpeg", "-y", "-v", "error", "-f", "lavfi", "-i", "testsrc2=size=320x180:rate=25:duration=30",
                        "-pix_fmt", "yuv420p", clip], capture_output=True)
        listing = os.path.join(root, "drop.txt")   # DROPTEST reads a list of files
        with open(listing, "w", encoding="utf-8") as f:
            f.write(clip + "\n")
        send(port, "DROPTEST " + listing)
        time.sleep(1.5)
        send(port, "SELECT 4")
        send(port, "TAKE")
        send(port, "PLAY")
        check(wait_for(lambda: field(port, "status"), "Playing", 6.0) == "Playing", "a clip playing", field(port, "status"))
        press(port, "Ctrl+K")
        check(wait_for(lambda: field(port, "status") != "Playing", True), "the panic key, moved to Ctrl+K, stops every deck",
              field(port, "status"))

        reply = send(port, "SHORTCUTS SET take 1 Escape")
        check(reply.startswith("ERR"), "Esc cannot be set", reply)

        reply = send(port, 'SHORTCUTS EXPORT %s' % exported)
        text = open(exported, encoding="utf-8").read() if os.path.exists(exported) else ""
        check(reply.startswith("OK") and "blackout\tF5" in text, "EXPORT writes a readable file", reply)
        send(port, "SHORTCUTS PROFILE FACTORY")
        profile, k = keys(port)
        check(profile == "Factory" and k.get("blackout") == "B", "PROFILE FACTORY: B is BLACKOUT again", (profile, k.get("blackout")))
        reply = send(port, 'SHORTCUTS IMPORT %s' % exported)
        profile, k = keys(port)
        check(reply.startswith("OK") and profile == "Stage keys" and k.get("blackout") == "F5",
              "IMPORT: the file's keys as a profile named after it", (reply, profile, k.get("blackout")))
        time.sleep(1.0)   # the autosave
    finally:
        desk.close()

    desk = Desk(exe, root, port + 1, show)
    try:
        profile, k = keys(port + 1)
        check(profile == "Stage keys" and k.get("blackout") == "F5", "after a restart: the profile and its keys kept",
              (profile, k.get("blackout")))
    finally:
        desk.close()

    print()
    if failures:
        print("shortcuts: %d FAILED (run folder kept: %s)" % (failures, root))
        return 1
    print("shortcuts: all cases pass")
    return 0


if __name__ == "__main__":
    sys.exit(main())
