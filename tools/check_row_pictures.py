#!/usr/bin/env python3
"""Row pictures (competitor gap #6): the picture at the left of each row.

Cases, on the remote's CUEPICTURE and a snapshot of the desk:
  - a pattern draws itself (picture=pattern, ready);
  - its OWN picture from a file: copied into Thumbnails/ beside the show,
    shown on the row (a block of its colour in the playlist), UNDO back to
    the automatic one;
  - THIS FRAME on a pattern writes Thumbnails/<cue id>.png;
  - a live source (a video synth on air) gets a snapshot;
  - the desk switch (ROWS OFF) takes the pictures off the rows;
  - after a restart: the own picture and the switch are kept;
  - the desk's frame time with forty pattern rows, pictures on against off.

    py -3 tools/check_row_pictures.py [--exe build/windows/Release/Deckboy.exe]
"""
import argparse
import os
import re
import struct
import subprocess
import sys
import tempfile
import time
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import deckboy_testroot  # noqa: E402
from check_loop_seam import send  # noqa: E402
from check_cue_output import frame_ms  # noqa: E402

failures = 0


def check(ok, name, detail=""):
    global failures
    print("  %-66s %s" % (name, "ok" if ok else "FAIL  %s" % (detail,)), flush=True)
    if not ok:
        failures += 1


def write_png(path, rgb, w=96, h=54):
    raw = b"".join(b"\x00" + bytes(rgb) * w for _ in range(h))

    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF)
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) +
                chunk(b"IDAT", zlib.compress(raw)) + chunk(b"IEND", b""))


def picture(port):
    reply = send(port, "CUEPICTURE")
    m = re.search(r"picture=(\w+) ready=(\d)", reply)
    return (m.group(1), m.group(2) == "1") if m else (reply, False)


def wait_ready(port, want, seconds=8.0):
    end = time.time() + seconds
    got = picture(port)
    while time.time() < end and got != (want, True):
        time.sleep(0.25)
        got = picture(port)
    return got


def colour_block(bmp_path, rgb, region=0.2, tol=40):
    """How many pixels of this colour the left part of the desk shows, read
    from UISNAP's BMP with no imaging library (CI has none)."""
    data = open(bmp_path, "rb").read()
    if data[:2] != b"BM":
        return -1
    offset = struct.unpack_from("<I", data, 10)[0]
    w, h = struct.unpack_from("<ii", data, 18)
    bpp = struct.unpack_from("<H", data, 28)[0] // 8
    if bpp not in (3, 4):
        return -1
    stride = (w * bpp + 3) & ~3
    n = 0
    for y in range(0, abs(h), 2):
        row = offset + y * stride
        for x in range(0, int(w * region), 2):
            b, g, r = data[row + x * bpp], data[row + x * bpp + 1], data[row + x * bpp + 2]
            if abs(r - rgb[0]) <= tol and abs(g - rgb[1]) <= tol and abs(b - rgb[2]) <= tol:
                n += 1
    return n


class Desk:
    def __init__(self, exe, root, port, show):
        env = dict(os.environ, DECKBOY_ROOT=root, DECKBOY_COMPANION_PORT=str(port), DECKBOY_HIDE_WINDOWS="1",
                   DECKBOY_SURF_MOON_AGE="14.77")
        self.out = open(os.path.join(root, "log-%d.txt" % int(time.time() * 1000)), "w")
        # 1920x1080: the default layout, its playlist narrow, so its rows compact.
        self.proc = subprocess.Popen([exe, show, "--ui-size", "1920", "1080"], env=env, cwd=os.path.dirname(exe), stdout=self.out,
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
    ap.add_argument("--port", type=int, default=5712)
    args = ap.parse_args()
    exe = os.path.abspath(args.exe)
    print("check: row pictures\n")

    root = tempfile.mkdtemp(prefix="deckboy-pictures-")
    os.makedirs(os.path.join(root, "data"), exist_ok=True)
    deckboy_testroot.populate(root)
    folder = os.path.join(root, "show")
    os.makedirs(folder)
    show = os.path.join(folder, "pictures.deckboy")
    with open(show, "w", encoding="utf-8") as f:
        f.write("title\tPictures\nupdate_check\t0\n")
    blue_png = os.path.join(root, "blue.png")
    write_png(blue_png, (0, 0, 255))
    port = args.port
    own_path = None

    desk = Desk(exe, root, port, show)
    try:
        send(port, "PATTERN ADD full-red")
        send(port, "SELECT 1")
        check(wait_ready(port, "pattern") == ("pattern", True), "a pattern draws itself", picture(port))

        # Its own picture, from a file.
        reply = send(port, "CUEPICTURE FILE " + blue_png)
        m = re.search(r"path=(.+)$", reply.strip())
        own_path = m.group(1) if m else ""
        check(reply.startswith("OK") and os.path.normcase(os.path.dirname(own_path)) ==
              os.path.normcase(os.path.join(folder, "Thumbnails")) and os.path.isfile(own_path),
              "FILE: copied into Thumbnails/ beside the show", reply)
        check(wait_ready(port, "own") == ("own", True), "the row shows its own picture", picture(port))
        snap = os.path.join(root, "own.bmp")
        send(port, "UISNAP " + snap)
        time.sleep(1.0)
        blue = colour_block(snap, (0, 0, 255)) if os.path.exists(snap) else 0
        check(blue > 200, "a blue block in the playlist (%d pixels)" % blue)
        send(port, "UNDO")
        time.sleep(0.5)
        check(picture(port)[0] == "pattern", "UNDO: back to the automatic picture", picture(port))
        send(port, "REDO")
        time.sleep(0.5)
        check(picture(port)[0] == "own", "REDO: its own again", picture(port))

        # THIS FRAME, on a pattern.
        send(port, "PATTERN ADD full-green")
        send(port, "SELECT 2")
        reply = send(port, "CUEPICTURE FRAME")
        m = re.search(r"path=(.+)$", reply.strip())
        frame_path = m.group(1) if m else ""
        check(reply.startswith("OK") and frame_path.endswith(".png") and os.path.isfile(frame_path),
              "FRAME: the pattern written as Thumbnails/<cue>.png", reply)
        check(send(port, "CUEPICTURE AUTO").startswith("OK") and picture(port)[0] == "pattern",
              "AUTO: the automatic picture again", picture(port))

        # A live source's snapshot: a video synth on air.
        reply = send(port, "SYNTH ADD")
        check(reply.startswith("OK"), "SYNTH ADD", reply)
        send(port, "SELECT 3")
        send(port, "TAKE")
        check(wait_ready(port, "snapshot", 10.0) == ("snapshot", True), "a live source: its snapshot",
              picture(port))

        # The desk switch.
        reply = send(port, "CUEPICTURE ROWS OFF")
        check("rows=off" in reply, "ROWS OFF", reply)
        send(port, "SELECT 1")
        time.sleep(0.6)
        send(port, "UISNAP " + snap)
        time.sleep(1.0)
        blue = colour_block(snap, (0, 0, 255)) if os.path.exists(snap) else -1
        check(blue < 20, "with the switch off, no picture on the rows (%d blue pixels)" % blue)
        time.sleep(1.0)   # the autosave
    finally:
        desk.close()

    # A LIVE SOURCE KEEPS ITS PICTURE. Each snapshot (every 3 s) used to add
    # another copy of its key to the 64-entry eviction order; from the 64th,
    # 192 s on air, every upload evicted itself and the row blinked blank.
    # DECKBOY_TEST_SNAPSHOT_MS=40 reaches 64 refreshes in a few seconds.
    os.environ["DECKBOY_TEST_SNAPSHOT_MS"] = "40"
    live_root = tempfile.mkdtemp(prefix="deckboy-pictures-live-")
    os.makedirs(os.path.join(live_root, "data"), exist_ok=True)
    deckboy_testroot.populate(live_root)
    live_show = os.path.join(live_root, "live.deckboy")
    with open(live_show, "w", encoding="utf-8") as f:
        f.write("title\tLive\nupdate_check\t0\n")
    desk = Desk(exe, live_root, port + 2, live_show)
    try:
        send(port + 2, "SYNTH ADD")
        send(port + 2, "PATTERN ADD full-red")
        send(port + 2, "SELECT 1")
        send(port + 2, "TAKE")
        worst = None
        for _ in range(24):
            time.sleep(0.5)
            reply = send(port + 2, "CUEPICTURE")
            m = re.search(r"row_textures=(\d+) row_order=(\d+)", reply)
            if m and (worst is None or int(m.group(2)) - int(m.group(1)) > worst[1] - worst[0]):
                worst = (int(m.group(1)), int(m.group(2)))
        check(worst is not None and worst[1] == worst[0],
              "a live source refreshed 100+ times: one eviction entry per row picture", worst)
        check(picture(port + 2) == ("snapshot", True), "and its snapshot still there", picture(port + 2))
    finally:
        desk.close()
        del os.environ["DECKBOY_TEST_SNAPSHOT_MS"]

    desk = Desk(exe, root, port + 1, show)
    try:
        send(port + 1, "SELECT 1")
        reply = send(port + 1, "CUEPICTURE")
        check("picture=own" in reply and "rows=off" in reply and own_path and own_path in reply,
              "after a restart: its own picture and the switch kept", reply)
        send(port + 1, "CUEPICTURE ROWS ON")
        # Frame time: forty pattern rows, pictures on against off.
        for i in range(38):
            send(port + 1, "PATTERN ADD full-" + ("red", "green", "blue", "white")[i % 4])
        send(port + 1, "SELECT 1")
        # OFF BEFORE AND AFTER ON, judged against their mean: one ON window
        # against one OFF window charged a runner's drift to the pictures
        # (Windows CI on d72588f2: on 17.5, off 16.3 ms; here 16.7 and 16.7,
        # three runs out of three). The crew pages check does the same.
        # Three times over, and the middle one of each: on a slow runner one
        # window is off by as much as is allowed here (5afe3632: on 20.4, off
        # 18.5 and 18.7 ms; here the cost came out anywhere from 0 to 2.4).
        ons, offs = [], []
        send(port + 1, "CUEPICTURE ROWS ON")
        time.sleep(4.0)   # every row's picture drawn
        for _ in range(3):
            send(port + 1, "CUEPICTURE ROWS OFF")
            time.sleep(1.0)
            offs.append(frame_ms(port + 1))
            send(port + 1, "CUEPICTURE ROWS ON")
            time.sleep(1.0)
            ons.append(frame_ms(port + 1))
        send(port + 1, "CUEPICTURE ROWS OFF")
        time.sleep(1.0)
        offs.append(frame_ms(port + 1))
        on = sorted(ons)[1] if None not in ons else None
        # Each ON against the OFF before and after it, as drift demands.
        off = sorted((offs[i] + offs[i + 1]) / 2 for i in range(3))[1] if None not in offs else None
        cost = sorted(ons[i] - (offs[i] + offs[i + 1]) / 2 for i in range(3))[1] if on is not None and off is not None else None
        print("  frame time: pictures on %s ms, off %s ms" % (" ".join("%.1f" % (v or -1) for v in ons),
                                                              " ".join("%.1f" % (v or -1) for v in offs)))
        check(cost is not None and cost <= 1.0,
              "pictures cost no frame time (on %.1f, off %.1f ms)" % (on or -1, off or -1))
    finally:
        desk.close()

    print()
    if failures:
        print("row pictures: %d FAILED (run folder kept: %s)" % (failures, root))
        return 1
    print("row pictures: all cases pass")
    return 0


if __name__ == "__main__":
    sys.exit(main())
