#!/usr/bin/env python3
"""Prof. Video's moustache, on the site's drawings of him.

The drawings came without it. The originals stay as they were in art/zine/;
this paints the installer art's moustache (generate_platform_art.py) on a copy
and saves the copy where the site and the Pocket zine load it from. Run it
again after changing an original or the moustache. Needs Pillow.
"""
from pathlib import Path

from PIL import Image, ImageDraw

from generate_platform_art import HAIR, MOUSTACHE

ROOT = Path(__file__).resolve().parents[1]

# Where the moustache starts, and how many of the file's pixels one of its own is.
FACES = {
    "prof-video-explaining.png": (101, 127, 2.0),
    "cover.png": (394, 134, 2.0),
    "back.png": (362, 158, 2.0),
    "p3-add.png": (112, 189, 3.0),
    "p5-tbar.png": (234, 163, 2.6),
    "p7-move.png": (261, 217, 3.5),
}


def main():
    for name, (left, top, unit) in FACES.items():
        art = Image.open(ROOT / "art/zine" / name).convert("RGBA")
        pen = ImageDraw.Draw(art)
        for r, row in enumerate(MOUSTACHE):
            for c, mark in enumerate(row):
                if mark in HAIR:
                    x0, y0 = round(left + c * unit), round(top + r * unit)
                    x1, y1 = round(left + (c + 1) * unit) - 1, round(top + (r + 1) * unit) - 1
                    pen.rectangle((x0, y0, x1, y1), fill=HAIR[mark] + (255,))
        art.save(ROOT / "docs/images/zine" / name, optimize=True)
        print("painted", name)


if __name__ == "__main__":
    main()
