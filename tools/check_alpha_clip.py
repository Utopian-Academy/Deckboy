#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Deckboy Contributors
"""A clip with an alpha channel keeps it, on every system.

James, 2026-12-20: "these glow and alpha fixes will work if someone drops in a
4444 clip or png with alpha?" -- and "Gpu 444 Mac maybe?". A ProRes 4444 clip
decodes on a Mac's VideoToolbox, which keeps the alpha (ffmpeg asks it for
AYUV64); a hardware decode that ever lost it reopens in software
(libav_decoder.cpp, alphaLost). Elsewhere such a clip decodes in software.

The clip made here is a white disc whose see-through part carries a loud
GREEN in its colour. With the alpha kept, the output around the disc is
black (nothing behind it); a decode that dropped the alpha shows the green.
Then the same with a QuickTime Animation clip, and a PNG with alpha.

    python3 tools/check_alpha_clip.py --exe build/linux/Deckboy
"""
import argparse
import struct
import subprocess
import sys
import tempfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
from example_show_runtime import Runtime  # noqa: E402

SEED = "update_check\t0\nui_sounds\t0\nui_scale\t1.0\n"
fails = []


def note(name, ok, info=""):
    print("  %-62s %s" % (name, "ok" if ok else "FAIL  " + str(info)), flush=True)
    if not ok:
        fails.append(name)


def read_bmp(path):
    data = Path(path).read_bytes()
    offset = struct.unpack_from("<I", data, 10)[0]
    width, height = struct.unpack_from("<ii", data, 18)
    bpp = struct.unpack_from("<H", data, 28)[0] // 8
    stride = (width * bpp + 3) & ~3
    flipped = height > 0
    height = abs(height)

    def pixel(x, y):
        row = (height - 1 - y) if flipped else y
        i = offset + row * stride + x * bpp
        return data[i + 2], data[i + 1], data[i]
    return width, height, pixel


def centre_of(path):
    w, h, px = read_bmp(path)
    return px(w // 2, h // 2)


def say_when_it_came(db, snap):
    status = db.send("STATUS")
    print("    nothing after 2 s. The desk says: " + " | ".join(
        line for line in str(status).replace("\\n", "\n").splitlines()
        if line.startswith(("DECK 1", "output 1", "OUTPUT 1")))[:600], flush=True)
    begun = time.monotonic()
    while time.monotonic() - begun < 15:
        db.snapshot(snap, output=True)
        if min(centre_of(snap)) > 150:
            print("    the disc came %.1f s later" % (time.monotonic() - begun), flush=True)
            return
        time.sleep(0.3)
    print("    and none in the 15 s after that", flush=True)


def make_sources(folder):
    """The disc: white inside, alpha 0 and green outside, as RGBA frames."""
    raw = folder / "disc.rgba"
    w, h = 320, 180
    frame = bytearray()
    for y in range(h):
        for x in range(w):
            inside = (x - 160) ** 2 + (y - 90) ** 2 < 60 ** 2
            frame += bytes((255, 255, 255, 255)) if inside else bytes((0, 255, 0, 0))
    raw.write_bytes(bytes(frame) * 25)
    src = ["-f", "rawvideo", "-pix_fmt", "rgba", "-s", f"{w}x{h}", "-r", "25", "-i", str(raw)]
    made = {}
    for name, args in (("ProRes 4444", ["-c:v", "prores_ks", "-profile:v", "4444", "-pix_fmt", "yuva444p10le"]),
                       ("QuickTime Animation", ["-c:v", "qtrle", "-pix_fmt", "argb"])):
        out = folder / ("disc-" + name.split()[0].lower() + ".mov")
        subprocess.run(["ffmpeg", "-y", "-v", "error", *src, *args, str(out)], check=True)
        made[name] = out
    png = folder / "disc.png"
    subprocess.run(["ffmpeg", "-y", "-v", "error", *src, "-frames:v", "1", str(png)], check=True)
    made["PNG"] = png
    return made


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--exe", required=True)
    args = ap.parse_args()
    work = Path(tempfile.mkdtemp(prefix="deckboy-alpha-clip-"))
    print("check: a clip with an alpha channel keeps it\n")
    sources = make_sources(work)
    for name, path in sources.items():
        folder = work / ("run-" + path.stem)
        folder.mkdir()
        show = folder / "show.deckboy"
        show.write_text(SEED, encoding="utf8")
        with Runtime(args.exe, folder / "run", show, extra=("--import", str(path))) as db:
            db.commands("SELECT 1", "LOOP ON", "TAKE", "OUTPUT ON", "VIDEO 640x360")
            time.sleep(2.0)
            snap = folder / "out.bmp"
            db.snapshot(snap, output=True)
            # Still a failure when the disc is not up by now; what follows only
            # says which one it is: a late first picture, or none at all.
            if min(centre_of(snap)) <= 150:
                say_when_it_came(db, folder / "late.bmp")
        w, h, px = read_bmp(snap)
        corner = px(w // 12, h // 2)          # outside the disc
        centre = px(w // 2, h // 2)          # inside it
        note(f"{name}: the disc is there", min(centre) > 150, centre)
        note(f"{name}: around it is clear, not the green it carries", corner[1] < 60, corner)
    print()
    print("%d FAILED" % len(fails) if fails else "all ok")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
