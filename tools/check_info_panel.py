#!/usr/bin/env python3
"""INFO over the program monitor (the info panel).

Cases:
  - INFO lists the three columns' readings: the renderer, each playlist's
    decode, the disk, each output, the recording, each playlist's sound, MIDI,
    controllers, remote clients, phone control, OSC, timecode, followers;
  - a MIDI port that is chosen but not connected is amber, with why;
  - INFO OPEN draws the panel over the monitor (UISNAP changes, the picture
    dims), Shift+I closes it, Shift+I opens it, Esc closes it;
  - with a nearly full disk (DECKBOY_TEST_DISK_FREE_GB=1) the disk line is
    red, and the INFO button turns red while the panel is closed;
  - without it, nothing is red and the button is not.

    py -3 tools/check_info_panel.py [--exe build/windows/Release/Deckboy.exe]
"""
import argparse
import os
import re
import subprocess
import sys
import tempfile
import time

from PIL import Image, ImageChops, ImageStat

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import deckboy_testroot  # noqa: E402
from check_loop_seam import send  # noqa: E402

failures = 0


def check(ok, name, detail=""):
    global failures
    print("  %-62s %s" % (name, "ok" if ok else "FAIL  %s" % (detail,)), flush=True)
    if not ok:
        failures += 1


class Desk:
    def __init__(self, exe, root, port, show, extra_env=None):
        env = dict(os.environ, DECKBOY_ROOT=root, DECKBOY_COMPANION_PORT=str(port), DECKBOY_HIDE_WINDOWS="1",
                   DECKBOY_SURF_MOON_AGE="14.77", SDL_AUDIODRIVER="dummy")
        env.update(extra_env or {})
        self.port = port
        self.root = root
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

    def cmd(self, c):
        reply = send(self.port, c)
        if not reply.startswith("OK"):
            raise RuntimeError(c + ": " + reply)
        return reply

    def ui(self, name):
        path = os.path.join(self.root, name + ".bmp")
        if os.path.exists(path):
            os.remove(path)
        self.cmd("UISNAP " + path)
        end = time.time() + 10
        while time.time() < end:
            if os.path.exists(path):
                try:
                    with Image.open(path) as im:
                        return im.convert("RGB").copy()
                except OSError:
                    pass
            time.sleep(0.05)
        raise RuntimeError("no snapshot")

    def close(self):
        self.proc.terminate()
        try:
            self.proc.wait(timeout=15)
        except subprocess.TimeoutExpired:
            self.proc.kill()
        self.out.close()


def info(d):
    reply = d.cmd("INFO")
    head = reply.split(" | ")[0]
    lines = reply.split(" | ")[1:]
    fields = dict(re.findall(r"(\w+)=(\S+)", head))
    return fields, lines


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--exe", default=os.path.join(HERE, "..", "build", "windows", "Release", "Deckboy.exe"))
    ap.add_argument("--port", type=int, default=5790)
    args = ap.parse_args()
    exe = os.path.abspath(args.exe)
    print("check: the info panel\n")

    root = tempfile.mkdtemp(prefix="deckboy-info-")
    os.makedirs(os.path.join(root, "data"), exist_ok=True)
    deckboy_testroot.populate(root)
    show = os.path.join(root, "info.deckboy")
    with open(show, "w", encoding="utf-8") as f:
        f.write("title\tInfo\nupdate_check\t0\nmidi_device\tNo Such MIDI Port\n")

    d = Desk(exe, root, args.port, show)
    try:
        d.cmd("PATTERN ADD smpte-bars")
        d.cmd("SELECT 1")
        d.cmd("TAKE")
        time.sleep(1.0)
        fields, lines = info(d)
        text = " | ".join(lines)
        for column, label in (("picture", "Renderer="), ("picture", "Decode, playlist 1="), ("picture", "Disk free="),
                              ("outputs", "1 Output 1="), ("outputs", "Recording="), ("outputs", "Sound, playlist 1="),
                              ("control", "MIDI="), ("control", "Controllers="), ("control", "Remote clients="),
                              ("control", "Phone control="), ("control", "OSC="), ("control", "Timecode chase="),
                              ("control", "Followers=")):
            check(any(l.startswith(column) and label in l for l in lines), "%s: %s" % (column, label.rstrip("=")), text[:200])
        midi = next((l for l in lines if "MIDI=" in l), "")
        check(" warn " in " " + midi + " " and "not connected" in midi, "a MIDI port chosen but not connected is amber, with why", midi)
        check(fields.get("worst") != "bad" and fields.get("red") == "0", "nothing red, the INFO button is not red", fields)

        closed = d.ui("closed")
        d.cmd("INFO OPEN")
        time.sleep(0.5)
        opened = d.ui("open")
        changed = ImageChops.difference(closed, opened).getbbox()
        dim = ImageStat.Stat(opened.crop(changed)).mean if changed else [255]
        bright = ImageStat.Stat(closed.crop(changed)).mean if changed else [0]
        check(changed is not None and sum(dim) < sum(bright), "INFO OPEN: the panel over the monitor, the picture dimmed",
              (changed, [round(x) for x in dim], [round(x) for x in bright]))
        send(d.port, "KEY Shift+I")
        time.sleep(0.5)
        check(info(d)[0].get("open") == "0", "Shift+I closes it")
        send(d.port, "KEY Shift+I")
        time.sleep(0.5)
        check(info(d)[0].get("open") == "1", "Shift+I opens it")
        send(d.port, "KEY Escape")
        time.sleep(0.5)
        check(info(d)[0].get("open") == "0", "Esc closes it")
    finally:
        d.close()

    d = Desk(exe, root, args.port + 1, show, {"DECKBOY_TEST_DISK_FREE_GB": "1"})
    try:
        time.sleep(1.0)
        fields, lines = info(d)
        disk = next((l for l in lines if "Disk free=" in l), "")
        check(" bad " in " " + disk + " ", "a nearly full disk is red, with why", disk)
        check(fields.get("worst") == "bad" and fields.get("red") == "1", "the INFO button is red while closed", fields)
        bx, by, bw, bh = (int(v) for v in fields.get("button", "0,0,0,0").split(","))
        if bw > 0:
            button = d.ui("red").crop((bx + 2, by + 2, bx + bw - 2, by + bh - 2))
            r, g, b = ImageStat.Stat(button).mean[:3]
            check(r > g + 40 and r > b + 40, "and it is drawn red (mean %.0f,%.0f,%.0f)" % (r, g, b))
        else:
            check(False, "and it is drawn red", "no button rectangle")
        d.cmd("INFO OPEN")
        check(info(d)[0].get("red") == "0", "open, the button is not red (the panel says it)")
    finally:
        d.close()

    print()
    if failures:
        print("info panel: %d FAILED (run folder kept: %s)" % (failures, root))
        return 1
    print("info panel: all cases pass")
    return 0


if __name__ == "__main__":
    sys.exit(main())
