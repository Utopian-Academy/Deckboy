#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Actual GPU output after resizing an SDL offscreen window.

SDL 3.4.18's hidden offscreen GPU backing buffer can keep its old extent
after resize, despite reporting the new dimensions. Exercise a private real
Desk with its normal hidden-measurement setting. The offscreen video driver
has no physical desktop; other drivers must not run this regression.

    SDL_VIDEODRIVER=offscreen SDL_GPU_DRIVER=vulkan \
      DECKBOY_OUTPUT_RENDERER=gpu python3 tools/check_offscreen_gpu_resize.py \
      --exe build/Deckboy --work build/offscreen-resize

The graphics device, image cue, real output window and OUTSNAP are used.
No renderer fallback or wrong-size capture qualifies.
"""
import argparse
import os
from pathlib import Path
import struct
import time

from check_gpu_sources import read_bmp
from example_show_runtime import Runtime

PROBES = [
    (.10, .10, (255, 0, 0)),
    (.90, .10, (0, 255, 0)),
    (.10, .90, (0, 0, 255)),
    (.90, .90, (255, 255, 0)),
    (.50, .50, (255, 0, 255)),
    (.35, .35, (0, 0, 0)),
    (.65, .65, (0, 0, 0)),
]


def make_image(path):
    width, height = 640, 360
    pixels = bytearray()
    for y in reversed(range(height)):  # bottom-up BGR BMP
        for x in range(width):
            r, g, b = (0, 0, 0)
            if x < width//4 and y < height//4:
                r = 255
            elif x >= width*3//4 and y < height//4:
                g = 255
            elif x < width//4 and y >= height*3//4:
                b = 255
            elif x >= width*3//4 and y >= height*3//4:
                r = g = 255
            elif .42*width <= x < .58*width and .40*height <= y < .60*height:
                r = b = 255
            pixels.extend((b, g, r))
    path.write_bytes(
        b"BM" + struct.pack("<IHHI", 54 + len(pixels), 0, 0, 54) +
        struct.pack("<IiiHHIIiiII", 40, width, height, 1, 24, 0,
                    len(pixels), 0, 0, 0, 0) + pixels)


def assert_output(db, work, label, wanted_width, wanted_height):
    path = db.snapshot(work / (label + ".bmp"), output=True)
    width, height, rgb = read_bmp(path)
    assert (width, height) == (wanted_width, wanted_height), (
        label, "wrong raster", width, height)
    failures = []
    for xf, yf, wanted in PROBES:
        x, y = int(xf * width), int(yf * height)
        index = (y*width+x)*3
        seen = tuple(rgb[index:index+3])
        ok = all(abs(a-b) <= 3 for a, b in zip(seen, wanted))
        print(label, (x, y), seen, "expected", wanted,
              "ok" if ok else "FAIL", flush=True)
        if not ok:
            failures.append((x, y, seen, wanted))
    assert not failures, (label, "incorrect pixels", failures)


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--exe", required=True, type=Path)
    ap.add_argument("--work", required=True, type=Path)
    args = ap.parse_args()
    if os.environ.get("SDL_VIDEODRIVER") != "offscreen":
        raise RuntimeError("this regression requires SDL_VIDEODRIVER=offscreen")
    if os.environ.get("DECKBOY_OUTPUT_RENDERER") != "gpu" or os.environ.get("SDL_GPU_DRIVER") != "vulkan":
        raise RuntimeError("this regression requires GPU output with SDL_GPU_DRIVER=vulkan")
    work = args.work.resolve()
    work.mkdir(parents=True, exist_ok=False)
    show, picture = work/"test.deckboy", work/"probe.bmp"
    show.write_text("update_check\t0\nui_sounds\t0\n", encoding="utf-8")
    make_image(picture)
    with Runtime(args.exe, work/"app", show, extra=("--import", str(picture))) as db:
        db.commands("DECK 1", "SELECT 1", "OUTPUT SELECT 1", "OUTPUT ON",
                    "VIDEO 640X360", "TAKE")
        time.sleep(1.5)
        assert_output(db, work, "before", 640, 360)
        for label, width, height in [
            ("upsize", 1920, 1080), ("downsize", 640, 360),
            ("second-upsize", 1920, 1080)]:
            db.send(f"VIDEO {width}X{height}")
            time.sleep(1.5)
            assert_output(db, work, label, width, height)
    log = (work/"app"/"app.log").read_text(errors="replace")
    assert "renderer: vulkan" in log and "could not be created, falling back" not in log, (
        "GPU renderer was not actually used")
    print("Actual offscreen GPU output preserved all 28 exact colour probes through resize.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
