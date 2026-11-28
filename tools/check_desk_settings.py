#!/usr/bin/env python3
"""Desk settings: this computer's, never a show's.

The theme, language, sounds, scale, how you work, this computer's devices and
folders, network control and the hidden unlocks are kept in
<state dir>/desk-settings.deckboy, not in shows (James, 2026-11-28). Cases:

  - the first start with no desk file takes the desk's settings from the show
    it opens, so nothing on the desk changes;
  - a change is saved to the desk file within half a second, and the show
    file no longer holds it (a show setting still does);
  - NEW keeps the desk's settings; so does undoing the NEW;
  - SAVE AS MY DEFAULTS leaves the desk's settings out;
  - DESKSETTINGS RESET puts them back to factory and leaves the show alone;
  - a restart into an old show that carries other desk settings (theme,
    sounds, network control) keeps the desk's.

    py -3 tools/check_desk_settings.py [--exe build/windows/Release/Deckboy.exe]
"""
import argparse
import os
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


def get(port, key):
    reply = send(port, "GET " + key)
    return reply.split(" = ", 1)[1].strip() if " = " in reply else reply


def read(path):
    try:
        with open(path, encoding="utf-8") as f:
            return f.read()
    except OSError:
        return ""


def has_line(text, key, value=None):
    for line in text.splitlines():
        k, _, v = line.partition("\t")
        if k == key and (value is None or v == value):
            return True
    return False


class Desk:
    def __init__(self, exe, root, show, port):
        self.port = port
        env = dict(os.environ, DECKBOY_ROOT=root, DECKBOY_COMPANION_PORT=str(port), DECKBOY_HIDE_WINDOWS="1",
                   DECKBOY_SURF_MOON_AGE="14.77")
        self.out = open(os.path.join(root, "log-%d.txt" % int(time.time() * 1000)), "w")
        self.proc = subprocess.Popen([exe, show], env=env, cwd=os.path.dirname(exe),
                                     stdout=self.out, stderr=subprocess.STDOUT)
        for _ in range(120):
            try:
                send(port, "HELP", timeout=1.0)
                break
            except OSError:
                time.sleep(0.5)
        time.sleep(1.0)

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
    ap.add_argument("--port", type=int, default=5648)
    args = ap.parse_args()
    exe = os.path.abspath(args.exe)
    print("check: desk settings\n")

    root = tempfile.mkdtemp(prefix="deckboy-desk-settings-")
    os.makedirs(os.path.join(root, "data"), exist_ok=True)
    deckboy_testroot.populate(root)
    show_a = os.path.join(root, "a.deckboy")
    with open(show_a, "w", encoding="utf-8") as f:
        f.write("title\tShow A\ntheme\tarcade\nui_sounds\t0\ngo_guard_ms\t300\njump_mode\tload\n"
                "update_check\t0\n")
    port = args.port

    def desk_file():
        for p in (os.path.join(root, "data", "desk-settings.deckboy"), os.path.join(root, "desk-settings.deckboy")):
            if os.path.exists(p):
                return p
        return ""

    def defaults_file():
        for p in (os.path.join(root, "data", "defaults.deckboy"), os.path.join(root, "defaults.deckboy")):
            if os.path.exists(p):
                return p
        return ""

    desk = Desk(exe, root, show_a, port)
    try:
        # 1. First start: the desk's settings come from the show it opens.
        check(get(port, "theme") == "arcade" and get(port, "ui_sounds") == "0" and get(port, "go_guard_ms") == "300",
              "first start: the desk takes the open show's settings",
              (get(port, "theme"), get(port, "ui_sounds"), get(port, "go_guard_ms")))
        time.sleep(0.6)
        check(has_line(read(desk_file()), "theme", "arcade"), "and keeps them in desk-settings.deckboy", desk_file())

        # 2. A change is the desk's: saved there, not in the show.
        for cmd in ("SET theme aurora", "SET ui_sounds 1", "SET jump_mode trigger"):
            reply = send(port, cmd)
            check(reply.startswith("OK"), cmd, reply)
        time.sleep(1.2)
        text = read(desk_file())
        check(has_line(text, "theme", "aurora") and has_line(text, "ui_sounds", "1"),
              "a desk change is saved to the desk file", text[:200])
        check(not has_line(text, "jump_mode"), "a show setting is not in the desk file")
        show_text = read(show_a)
        check(not has_line(show_text, "theme") and not has_line(show_text, "ui_sounds")
              and not has_line(show_text, "go_guard_ms"),
              "the show file no longer holds desk settings", [l for l in show_text.splitlines()
                                                              if l.split("\t")[0] in ("theme", "ui_sounds")])
        check(has_line(show_text, "jump_mode", "trigger"), "a show setting is still in the show file")

        # 3. NEW keeps the desk; so does undoing it.
        send(port, "SET jump_mode load")
        time.sleep(0.5)
        if not send(port, "NEWSHOW").startswith("OK"):   # the guard asks twice only for unsaved or live
            send(port, "NEWSHOW")
        time.sleep(1.0)
        check(get(port, "theme") == "aurora" and get(port, "ui_sounds") == "1" and get(port, "go_guard_ms") == "300",
              "NEW keeps the desk's settings", (get(port, "theme"), get(port, "ui_sounds")))
        check(get(port, "jump_mode") == "trigger", "and starts the show's from factory", get(port, "jump_mode"))
        reply = send(port, "UNDO")
        time.sleep(1.0)
        check(get(port, "jump_mode") == "load" and get(port, "theme") == "aurora",
              "undoing NEW brings the show back, not the old desk", (reply, get(port, "jump_mode"),
                                                                     get(port, "theme")))

        # 4. My defaults are show settings only.
        reply = send(port, "DEFAULTS SAVE")
        time.sleep(0.5)
        text = read(defaults_file())
        check(reply.startswith("OK") and text and not has_line(text, "theme") and has_line(text, "jump_mode"),
              "SAVE AS MY DEFAULTS leaves the desk's settings out", (reply, defaults_file()))
        send(port, "DEFAULTS FORGET")

        # 5. RESET: factory for the desk, the show untouched.
        reply = send(port, "DESKSETTINGS RESET")
        time.sleep(0.8)
        check(reply.startswith("OK") and get(port, "theme") == "gameboy" and get(port, "go_guard_ms") == "0",
              "DESKSETTINGS RESET: factory desk settings", (reply, get(port, "theme"), get(port, "go_guard_ms")))
        check(get(port, "jump_mode") == "load", "and the show is not changed", get(port, "jump_mode"))
        check(has_line(read(desk_file()), "theme", "gameboy"), "and the desk file says so")
        status = send(port, "DESKSETTINGS")
        check(status.startswith("OK") and "theme=gameboy" in status, "DESKSETTINGS STATUS", status)
        for cmd in ("SET theme aurora", "SET ui_sounds 0"):
            send(port, cmd)
        time.sleep(0.8)
    finally:
        desk.close()

    # 6. A restart into an old show with other desk settings keeps the desk's.
    show_b = os.path.join(root, "b.deckboy")
    with open(show_b, "w", encoding="utf-8") as f:
        f.write("title\tShow B\ntheme\tblueprint\nui_sounds\t1\nallow_remote_network\t1\njump_mode\tload\n"
                "update_check\t0\n")
    desk = Desk(exe, root, show_b, port + 1)
    try:
        port = port + 1
        check(get(port, "theme") == "aurora" and get(port, "ui_sounds") == "0"
              and get(port, "allow_remote_network") == "0",
              "an old show opened at start does not change the desk",
              (get(port, "theme"), get(port, "ui_sounds"), get(port, "allow_remote_network")))
        check(get(port, "jump_mode") == "load", "but its show settings are read", get(port, "jump_mode"))
    finally:
        desk.close()

    # 7. The ordinary first start: no show named, the desk reopens the last
    # one it had open, and its settings become the desk's.
    root2 = tempfile.mkdtemp(prefix="deckboy-desk-settings-last-")
    os.makedirs(os.path.join(root2, "data"), exist_ok=True)
    deckboy_testroot.populate(root2)
    show_c = os.path.join(root2, "c.deckboy")
    with open(show_c, "w", encoding="utf-8") as f:
        f.write("title\tShow C\ntheme\tbubblegum\nui_sounds\t0\nupdate_check\t0\n")
    for folder in (os.path.join(root2, "data"), root2):
        with open(os.path.join(folder, "last_project.txt"), "w", encoding="utf-8") as f:
            f.write(show_c + "\n")
    env = dict(os.environ, DECKBOY_ROOT=root2, DECKBOY_COMPANION_PORT=str(port + 1), DECKBOY_HIDE_WINDOWS="1",
               DECKBOY_SURF_MOON_AGE="14.77")
    out = open(os.path.join(root2, "log.txt"), "w")
    proc = subprocess.Popen([exe], env=env, cwd=os.path.dirname(exe), stdout=out, stderr=subprocess.STDOUT)
    try:
        for _ in range(120):
            try:
                send(port + 1, "HELP", timeout=1.0)
                break
            except OSError:
                time.sleep(0.5)
        time.sleep(1.0)
        check(get(port + 1, "title") == "Show C", "a start with no show named reopens the last one",
              get(port + 1, "title"))
        check(get(port + 1, "theme") == "bubblegum" and get(port + 1, "ui_sounds") == "0",
              "and on a first start its settings become the desk's",
              (get(port + 1, "theme"), get(port + 1, "ui_sounds")))
    finally:
        proc.terminate()
        try:
            proc.wait(timeout=15)
        except subprocess.TimeoutExpired:
            proc.kill()
        out.close()

    print()
    if failures:
        print("desk settings: %d FAILED (run folder kept: %s)" % (failures, root))
        return 1
    print("desk settings: all cases pass")
    return 0


if __name__ == "__main__":
    sys.exit(main())
