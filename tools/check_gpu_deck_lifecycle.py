#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Actual Desk output identity through live playlist removal and undo/redo.

Run with a real output renderer: DECKBOY_OUTPUT_RENDERER=gpu and
SDL_GPU_DRIVER=vulkan (including software Vulkan for correctness, not pacing).
An optical cue is paused at a deterministic position and its output pixels
must not change when its playlist moves across occupied deck indices.
"""
import argparse
import hashlib
import os
from pathlib import Path
import re
import struct
import tempfile
import time

from example_show_runtime import Runtime


def pixels(path):
    data = path.read_bytes()
    if data[:2] != b"BM" or len(data) < 54:
        raise AssertionError("output snapshot is not BMP")
    offset, = struct.unpack_from("<I", data, 10)
    width, height = struct.unpack_from("<ii", data, 18)
    bits, = struct.unpack_from("<H", data, 28)
    if width <= 0 or height == 0 or bits not in (24, 32):
        raise AssertionError(f"unexpected BMP format {width}x{height}/{bits}")
    stride = ((width * bits + 31) // 32) * 4
    raster = bytearray()
    for row in range(abs(height)):
        line = data[offset + row * stride:offset + (row + 1) * stride]
        if len(line) != stride:
            raise AssertionError("truncated output snapshot")
        for x in range(width):
            raster.extend(line[x * (bits // 8):x * (bits // 8) + 3])
    return width, height, bytes(raster)


def stable_picture(db, work, label):
    previous = None
    for i in range(15):
        frame = pixels(db.snapshot(work / f"{label}-{i}.bmp", output=True))
        if previous == frame:
            print(label, frame[:2], hashlib.sha256(frame[2]).hexdigest(), flush=True)
            return frame
        previous = frame
        time.sleep(.2)
    raise AssertionError(f"{label}: paused output never became stable")


def is_gpu_active(db):
    status = db.send("STATUS")
    return any("optical_queue_guard=on" in line and
               int(re.search(r"optical_submitted=(\d+)", line).group(1)) > 0
               for line in status.splitlines() if re.search(r"optical_submitted=(\d+)", line))


def assert_route(db, deck):
    reply = db.send("OUTPUT DECK")
    if not re.search(rf"\bdeck {deck}\b", reply, re.I):
        raise AssertionError(f"output route should follow deck {deck}: {reply}")


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--exe", required=True, type=Path)
    args = ap.parse_args()
    with tempfile.TemporaryDirectory(prefix="deckboy-gpu-lifecycle-") as temp:
        work = Path(temp)
        show = work / "source.deckboy"
        show.write_text("title\tGPU lifecycle\nupdate_check\t0\nui_sounds\t0\n", encoding="utf8")
        env = {"DECKBOY_CPU_SOURCES": None, "DECKBOY_OUTPUT_RENDERER": os.environ.get("DECKBOY_OUTPUT_RENDERER", "gpu")}
        with Runtime(args.exe, work / "desk", show, env=env) as db:
            db.commands("DECK 1", "PATTERN ADD full-red", "TAKE", "DECKADD", "DECK 2",
                        "PATTERN ADD optical-lab", "OUTPUT ON", "VIDEO 640x360", "OUTPUT DECK 2", "TAKE")
            deadline = time.monotonic() + 15
            while not is_gpu_active(db) and time.monotonic() < deadline:
                time.sleep(.2)
            if not is_gpu_active(db):
                raise AssertionError("no actual optical GPU submission (CPU fallback is not a pass)")
            db.commands("PAUSE", "SEEK 1.25")
            time.sleep(.5)
            reference = stable_picture(db, work, "baseline")
            if len(set(reference[2])) < 16:
                raise AssertionError("baseline is not the expected optical picture")
            for label, command, route in (("remove", "DECKREMOVE 1", 1), ("undo", "UNDO", 2), ("redo", "REDO", 1)):
                db.send(command)
                assert_route(db, route)
                if stable_picture(db, work, label) != reference:
                    raise AssertionError(f"{label}: output no longer carries the same paused optical pixels")
            print("Actual Desk optical owner identity: removal/undo/redo and output routing passed.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
