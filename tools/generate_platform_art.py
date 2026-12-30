#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Every icon and installer picture, drawn from Deckboy's own art.

Run it from anywhere (it needs Pillow and numpy) and commit what it writes:

    python3 tools/generate_platform_art.py

Packaging uses the checked-in files, so no build needs an image library.

What it draws from, and changes nothing in:
  art/windows/icons/deckboy_app_master.png   the painted cartridge
  docs/images/zine/cover.png, back.png       Dr. Pixel, Deckboy and Prof. Video, who
                                             gets his moustache here (MOUSTACHE)
  data/PressStart2P.ttf                      the lettering

Sizes: art/PLATFORM_ART.md.
"""
import argparse
import io
import struct
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageEnhance, ImageFilter, ImageFont

ROOT = Path(__file__).resolve().parent.parent
APP_ID = "io.github.utopian_academy.Deckboy"

# The cartridge's own colours.
INK, BODY, LIGHT = (9, 27, 12), (126, 151, 65), (218, 227, 112)
MID, SCREEN = (73, 104, 33), (39, 75, 23)
PLAY, AMBER = (184, 235, 30), (255, 180, 24)
# The site's: the wordmark's yellow, the motto's cream and the heart.
YELLOW, CREAM, PINK = (252, 254, 31), (243, 253, 202), (255, 153, 171)
SHADOW = (10, 28, 11)
CLEAR = (0, 0, 0, 0)

NEAREST, LANCZOS = Image.Resampling.NEAREST, Image.Resampling.LANCZOS


def canvas(w, h, colour=CLEAR):
    return Image.new("RGBA", (w, h), colour)


def rect(img, colour, x, y, w, h):
    if w > 0 and h > 0:
        img.paste(tuple(colour[:3]) + (255,), (x, y, x + w, y + h))


def over(img, art, x, y):
    img.alpha_composite(art, (max(0, x), max(0, y)), (max(0, -x), max(0, -y)))


def master():
    return Image.open(ROOT / "art/windows/icons/deckboy_app_master.png").convert("RGBA")


# ── The icons ───────────────────────────────────────────────────────────────

def stair(img, x, y, half, colour):
    """A play triangle whose edge is one clean stair, `half` steps to its point."""
    for r in range(2 * half + 1):
        rect(img, colour, x, y + r, min(r, 2 * half - r) + 1, 1)


def small(n):
    """16 and 24 pixels: the cartridge on its own grid. Its notch, label,
    screen, amber tally and play mark, and nothing that could not be read."""
    img = canvas(n, n)
    if n == 16:
        for c, *box in ((INK, 2, 3, 13, 12), (INK, 4, 1, 9, 14), (BODY, 3, 3, 11, 11), (BODY, 4, 2, 8, 2),
                        (LIGHT, 4, 2, 8, 1), (LIGHT, 3, 4, 1, 9), (MID, 5, 3, 6, 1), (INK, 4, 5, 9, 7),
                        (SCREEN, 5, 6, 7, 5), (INK, 10, 13, 3, 1), (AMBER, 11, 6, 1, 1)):
            rect(img, c, *box)
        stair(img, 7, 6, 2, PLAY)
        return img
    for c, *box in ((INK, 2, 4, 20, 18), (INK, 4, 2, 17, 20), (BODY, 3, 5, 18, 16), (BODY, 5, 3, 15, 3),
                    (LIGHT, 5, 3, 15, 1), (LIGHT, 3, 5, 1, 15), (MID, 5, 5, 14, 2), (INK, 4, 8, 16, 11),
                    (SCREEN, 5, 9, 14, 9), (INK, 17, 21, 3, 1), (AMBER, 17, 10, 1, 1)):
        rect(img, c, *box)
    stair(img, 10, 10, 3, PLAY)
    return img


def cartridge(n, margin=0.0):
    """The painted cartridge, whole, on an n by n square."""
    art = master()
    art = art.crop(art.getchannel("A").point(lambda a: 255 * (a > 40)).getbbox())
    room = n * (1 - 2 * margin)
    k = room / max(art.size)
    art = art.resize((max(1, round(art.width * k)), max(1, round(art.height * k))), LANCZOS)
    if n <= 64:   # small sizes lose the painted edges first
        alpha = art.getchannel("A")
        art = ImageEnhance.Brightness(art.convert("RGB")).enhance(1.12)
        art = art.filter(ImageFilter.UnsharpMask(1, 90 if n <= 32 else 60, 0)).convert("RGBA")
        art.putalpha(alpha)
    img = canvas(n, n)
    over(img, art, (n - art.width) // 2, (n - art.height) // 2)
    return img


def app(n):
    return small(n) if n < 32 else cartridge(n, .02 if n < 128 else .04)


def show(n):
    """A show file: a folded page with the cartridge on it."""
    img, u = canvas(n, n), max(1, round(n / 24))
    left, top, right, bottom, fold = round(n * .1), 0, round(n * .9), n, round(n * .26)

    def page(colour, i):
        for y in range(top + i, bottom - i):
            rect(img, colour, left + i, y, min(right - i, right - fold + y - top) - left - i, 1)
    page(INK, 0)
    page(LIGHT, u)
    for y in range(fold):   # the corner, folded over
        rect(img, INK if y >= fold - u else MID, right - fold, top + y, y + 1, 1)
    if n < 32:              # a screen with a play mark is all there is room for
        x, y, w, h, half = (4, 7, 8, 7, 2) if n == 16 else (6, 11, 12, 10, 3)
        rect(img, INK, x, y, w, h)
        stair(img, x + (w - half) // 2, y + (h - 2 * half) // 2, half, PLAY)
        return img
    size = round((right - left) * .8)
    over(img, cartridge(size), (left + right - size) // 2, bottom - size - round(n * .06))
    return img


def mac(n):
    """Apple's icon grid: an 824 body on 1024, with the system's soft corner."""
    if n == 16:
        img = canvas(16, 16)
        for c, *box in ((SCREEN, 2, 1, 12, 14), (SCREEN, 1, 2, 14, 12), (LIGHT, 4, 2, 8, 1), (BODY, 3, 3, 10, 10),
                        (INK, 4, 5, 8, 7), (AMBER, 11, 5, 1, 1)):
            rect(img, c, *box)
        stair(img, 7, 6, 2, PLAY)
        return img
    y, x = np.mgrid[0:1024, 0:1024].astype(float)
    body = (np.abs((x - 512) / 412) ** 4.5 + np.abs((y - 512) / 412) ** 4.5) ** (1 / 4.5)
    fall = (np.abs((x - 512) / 412) ** 4.5 + np.abs((y - 526) / 412) ** 4.5) ** (1 / 4.5)
    out = np.zeros((1024, 1024, 4), np.uint8)
    out[..., 3] = 42 * np.clip((1.065 - fall) / .065, 0, 1)
    on = body <= 1
    out[on] = np.stack([48 + ((924 - y) * .02).astype(int), 73 + ((924 - y) * .035).astype(int),
                        np.full_like(y, 27).astype(int), np.full_like(y, 255).astype(int)], -1)[on]
    big = Image.fromarray(out)
    if n <= 64:
        img, size = big.resize((n, n), LANCZOS), round(n * .72)
        over(img, cartridge(size), (n - size) // 2, (n - size) // 2)
        return img
    over(big, cartridge(716), 154, 154)
    return big.resize((n, n), LANCZOS)


# ── What is being drawn ─────────────────────────────────────────────────────

def save(img, relative):
    path = ROOT / relative
    path.parent.mkdir(parents=True, exist_ok=True)
    if relative.startswith("data/icons/"):
        # BITMAPV4HEADER carries explicit alpha masks for SDL_LoadBMP.
        w, h = img.size
        pixels = img.transpose(Image.Transpose.FLIP_TOP_BOTTOM).tobytes("raw", "BGRA")
        head = struct.pack("<HIII", 0x4D42, 122 + len(pixels), 0, 122)
        head += struct.pack("<IiiHHIIiiII", 108, w, h, 1, 32, 3, len(pixels), 0, 0, 0, 0)
        head += struct.pack("<IIIII", 0xFF0000, 0xFF00, 0xFF, 0xFF000000, 0x73524742) + bytes(48)
        path.write_bytes(head + pixels)
    else:
        img.save(path, optimize=True)
    return img


def ico(relative, draw):
    sizes, chunks = (16, 24, 32, 48, 64, 128, 256), []
    for n in sizes:
        buf = io.BytesIO()
        draw(n).save(buf, "PNG", optimize=True)
        chunks.append(buf.getvalue())
    out, offset = struct.pack("<HHH", 0, 1, len(sizes)), 6 + 16 * len(sizes)
    for n, data in zip(sizes, chunks):
        out += struct.pack("<BBBBHHII", n % 256, n % 256, 0, 0, 1, 32, len(data), offset)
        offset += len(data)
    (ROOT / relative).write_bytes(out + b"".join(chunks))


def icons():
    for n in (16, 24, 32, 48, 64, 128, 256, 512):
        save(app(n), f"art/linux/hicolor/{n}x{n}/apps/{APP_ID}.png")
        save(show(n), f"art/linux/hicolor/{n}x{n}/mimetypes/application-x-deckboy-show.png")
        if n in (32, 48, 64, 128):
            save(app(n), f"data/icons/deckboy-{n}.bmp")
    save(app(512), f"tools/flatpak/{APP_ID}.png")
    ico("art/windows/icons/deckboy_app.ico", app)
    ico("art/windows/icons/deckboy_show.ico", show)
    for n in (16, 32, 64, 128, 256, 512, 1024):
        save(mac(n), f"art/macos/icons/deckboy-{n}.png")
        save(show(n), f"art/macos/icons/show-{n}.png")
    layer = canvas(1024, 1024)
    over(layer, cartridge(852), 86, 86)
    save(layer, "art/macos/Deckboy.icon/Assets/cartridge.png")


# ── The installers ──────────────────────────────────────────────────────────

FONTS = {}


def font(name, size):
    if (name, size) not in FONTS:
        FONTS[name, size] = ImageFont.truetype(str(ROOT / "data" / name), size)
    return FONTS[name, size]


def text_width(words, k):
    return len(words) * 8 * k


def text(img, words, x, y, k, colour, shadow=SHADOW):
    """Press Start 2P on its own grid: 8k pixels to a letter, never blurred."""
    draw = ImageDraw.Draw(img)
    draw.fontmode = "1"
    face = font("PressStart2P.ttf", 8 * k)
    if shadow:
        draw.text((x + k, y + k), words, font=face, fill=shadow + (255,), features=["-liga"])
    draw.text((x, y), words, font=face, fill=colour + (255,), features=["-liga"])


HEART = (".##.##.", "#..#..#", "#.....#", ".#...#.", "..#.#..", "...#...")


def heart(img, x, y, k):
    for r, row in enumerate(HEART):
        for c, on in enumerate(row):
            if on == "#":
                rect(img, PINK, x + c * k, y + r * k, k, k)


def lcd(w, h, pitch, light=(.5, .45), reach=.75):
    """A dark dot-matrix screen, lit from behind at one point."""
    y, x = np.mgrid[0:h, 0:w].astype(float)
    far = np.hypot((x / w - light[0]) * w, (y / h - light[1]) * h) / (reach * max(w, h))
    glow = (1 - np.clip(far, 0, 1)) ** 1.4
    dark, lit = np.array([10, 30, 12.]), np.array([40, 84, 24.])
    out = dark + (lit - dark) * glow[..., None]
    line = max(1, pitch // 4)
    out[(x % pitch < line) | (y % pitch < line)] *= .74
    return Image.fromarray(out.round().astype(np.uint8)).convert("RGBA")


SONG = ("A-3", "", "", "E-4", "", "", "D-4", "", "", "C-4", "", "A-3", "", "", "", "B-3", "",
        "D-4", "", "F-4", "", "", "D-4", "", "", "B-3", "", "", "D-4", "", "", "")


def tracker(img, x, y, rows, size, first=0, strength=1.0):
    """Rows of Deckboy's own music tracker, behind everything else."""
    face = font("fonts/LiberationMono-Regular.ttf", size)
    step, wide = round(size * 1.25), round(face.getlength("00 A-3 01 40"))
    over_art = canvas(img.width, img.height)
    draw = ImageDraw.Draw(over_art)
    for r in range(rows):
        n, top = first + r, y + r * step
        note = SONG[n % len(SONG)]
        if n % 4 == 0:
            draw.rectangle((x - size // 2, top - 1, x + wide + size // 2, top + step - 2), fill=(90, 130, 50, round(38 * strength)))
        draw.text((x, top), "%02X" % n, font=face, fill=(110, 150, 60, round(70 * strength)))
        draw.text((x + face.getlength("00 "), top), (note + " 01 40") if note else "... .. ..", font=face,
                  fill=(130, 175, 75, round((120 if note else 60) * strength)))
    img.alpha_composite(over_art)


# Prof. Video's moustache, which the zine's drawings leave out: full, dark, and
# turned down a little at the ends. One mark is one of the drawing's own pixels,
# two of the file's: # hair, + hair in the light, - skin over the old smile's
# corners. Drawn at under half size it would blur into the smile, so there he
# has the second one: heavier, with no light in it and less of the teeth.
# He faces the same way in both drawings; only the place differs.
MOUSTACHE = ("--.....####.####...----",
             "---..####++###++####---",
             "--.####++#######++####.",
             ".######################",
             "#####..............####",
             "###.................###",
             ".#...................#.")
MOUSTACHE_SMALL = ("--....######.######----",
                   "---.################---",
                   "--.##################..",
                   ".######################",
                   "#######################",
                   "#####.............#####",
                   ".###...............###.")
HAIR = {"#": (40, 16, 24), "+": (150, 66, 36), "-": (253, 208, 115)}
HIS_LIP = {"cover.png": (394, 134), "back.png": (362, 158)}


def zine(name, scale=1.0):
    art = Image.open(ROOT / "docs/images/zine" / name).convert("RGBA")
    left, top = HIS_LIP[name]
    for r, row in enumerate(MOUSTACHE_SMALL if scale < .5 else MOUSTACHE):
        for c, mark in enumerate(row):
            if mark in HAIR:
                rect(art, HAIR[mark], left + c * 2, top + r * 2, 2, 2)
    return art


def friends(name, height=None, width=None):
    left, top, right, low = zine(name).getchannel("A").point(lambda a: 255 * (a > 40)).getbbox()
    k = height / (low - top) if height else width / (right - left)
    art = zine(name, k).crop((left, top, right, low))
    return art.resize((round(art.width * k), round(art.height * k)), LANCZOS)


def deckboy_alone():
    """Deckboy off the cover, down to where he stands behind the phone's edge."""
    art = Image.open(ROOT / "docs/images/zine/cover.png").convert("RGBA").crop((168, 8, 348, 208))
    a = np.array(art)
    todo, seen = [(90, 90)], np.zeros(a.shape[:2], bool)
    while todo:
        x, y = todo.pop()
        if 0 <= x < a.shape[1] and 0 <= y < a.shape[0] and not seen[y, x] and a[y, x, 3] > 90:
            seen[y, x] = True
            todo += [(x + 1, y), (x - 1, y), (x, y + 1), (x, y - 1)]
    a[~seen] = 0
    art = Image.fromarray(a)
    return art.crop(art.getbbox())


def wizard(w, h):
    """The tall picture on the last page: they wave, and it is ready to play."""
    s = w / 202
    img = lcd(w, h, max(3, round(3 * s)), (.5, .55), .8)
    size = round(9 * s)
    k = max(1, int(w * .88 // 56))
    text(img, "DECKBOY", (w - text_width("DECKBOY", k) + k) // 2, round(30 * s), k, YELLOW)
    m = max(1, int(w * .905 // text_width("Seize the means", 1)))
    top = round(30 * s) + 8 * k + round(14 * s)
    for i, words in enumerate(("Seize the means", "of playback")):
        x = (w - text_width(words, m) - (12 * m if i else 0)) // 2
        text(img, words, x, top + i * 13 * m, m, CREAM)
        if i:
            heart(img, x + text_width(words, m) + 4 * m, top + 13 * m + m, m)
    art = friends("back.png", width=round(w * .95))
    floor = round(h * .845)
    step, low = round(size * 1.25), top + 26 * m + round(8 * s)
    tracker(img, round(18 * s), low, (floor - low) // step, size, 0, .7)
    # The row the tracker is playing is the floor they stand on.
    rect(img, (99, 125, 50), 0, floor - round(9 * s), w, round(17 * s))
    rect(img, (150, 178, 84), 0, floor - round(9 * s), w, max(1, round(s)))
    over(img, art, (w - art.width) // 2, floor - art.height)
    words = "READY TO PLAY"
    x, y = (w - text_width(words, m)) // 2, floor + round(27 * s)
    text(img, words, x, y, m, PLAY)
    return img


def wizard_small(whole):
    """The square at the top of every page: Deckboy, looking out of his tile.
    Setup sets it hard in the corner, so the room around it is in the picture."""
    room = round(whole * .1)
    n = whole - room
    img = lcd(n, n, max(2, round(n / 24)), (.5, .5), .7)
    art = deckboy_alone()
    k = n * .95 / art.width
    art = art.resize((round(art.width * k), round(art.height * k)), LANCZOS)
    over(img, art, (n - art.width) // 2, round(n * .1))
    corner = Image.new("L", (n * 4, n * 4), 0)
    ImageDraw.Draw(corner).rounded_rectangle((0, 0, 4 * n - 1, 4 * n - 1), 4 * n * .14, 255)
    img.putalpha(corner.resize((n, n), LANCZOS))
    out = canvas(whole, whole)
    over(out, img, 0, room)
    return out


def banner(w, h, s):
    """The three of them, the name and the motto, on the dot-matrix screen."""
    img = lcd(w, h, max(3, round(3 * s)), (.3, .5), .55)
    size = round(9 * s)
    tracker(img, w - round(80 * s), round(-3 * s), round(h / (size * 1.25)) + 2, size, 0, .8)
    art = friends("cover.png", height=round(h * .93))
    left = round(w * .035)
    over(img, art, left, h - art.height - round(h * .02))
    x = left + art.width + round(22 * s)
    k = max(1, int(4.9 * s + .5))
    m = min(56 * k // text_width("Seize the means", 1), max(1, round(1.65 * s)))
    lines = ("Seize the means", "of playback")
    gap = round(16 * s)
    y = (h - (8 * k + gap + 8 * m + 13 * m * (len(lines) - 1))) // 2
    text(img, "DECKBOY", x, y, k, YELLOW)
    for i, words in enumerate(lines):
        top = y + 8 * k + gap + i * 13 * m
        text(img, words, x, top, m, CREAM)
    heart(img, x + text_width(words, m) + 5 * m, top + m, m)
    return img


def scene(w, h):
    """The Installing and downloading pages: a screen in the space those two
    leave under the progress bar and the Stop button (206 to 376 of 432 at 100
    percent), clear everywhere else."""
    s, img = w / 596, canvas(w, h)
    box = (round(20 * s), round(208 * s), round(576 * s), round(374 * s))
    bw, bh, big = box[2] - box[0], box[3] - box[1], 4
    for inset, art in ((0, canvas(bw, bh, INK + (255,))), (max(1, round(2 * s)), None)):
        cw, ch = bw - 2 * inset, bh - 2 * inset
        art = art or banner(cw, ch, .92 * s)
        corner = Image.new("L", (cw * big, ch * big), 0)
        ImageDraw.Draw(corner).rounded_rectangle((0, 0, cw * big - 1, ch * big - 1), (8 * s - inset) * big, 255)
        art.putalpha(corner.resize((cw, ch), LANCZOS))
        over(img, art, box[0] + inset, box[1] + inset)
    return img


# The Mac window: tools/dmg_settings.py puts the icons where these are.
DMG_SIZE = (640, 524)
DMG_APP, DMG_FOLDER, DMG_README = (170, 264), (470, 264), (540, 408)


def dmg():
    """The disk image's window, at two pixels to a point. The Finder writes the
    icons' names in black in light and dark alike, so they stand on a lit
    screen; the three of them are above it, on the dark one."""
    w, h = DMG_SIZE[0] * 2, DMG_SIZE[1] * 2
    top = 168 * 2
    img = canvas(w, h)
    y, x = np.mgrid[0:h, 0:w].astype(float)
    far = np.hypot(x - w / 2, y - 264 * 2) / 760
    lit = np.array([226, 235, 142.]) + (np.array([178, 197, 84.]) - np.array([226, 235, 142.])) * np.clip(far, 0, 1)[..., None]
    lit[(x % 8 < 2) | (y % 8 < 2)] *= .965
    img = Image.fromarray(lit.round().astype(np.uint8)).convert("RGBA")
    img.paste(banner(w, top, 2), (0, 0))
    rect(img, INK, 0, top, w, 8)
    words = "Drag Deckboy to Applications"
    text(img, words, (w - text_width(words, 4)) // 2, top + 40, 4, INK, None)
    for i, colour in enumerate(((139, 160, 62), (106, 134, 47), (66, 98, 30))):   # three steps to the right
        for r in range(9):
            rect(img, colour, w // 2 - 80 + i * 52 + min(r, 8 - r) * 8, DMG_APP[1] * 2 - 36 + r * 8, 24, 8)
    line = 350 * 2
    for dot in range(32 * 2, w - 32 * 2, 16):
        rect(img, (106, 134, 47), dot, line, 8, 4)
    for i, words in enumerate(("macOS won't open it?", "README.txt has the fix.")):
        text(img, words, 40 * 2, DMG_README[1] * 2 - 34 + i * 44, 3, INK if i == 0 else MID, None)
    return img


def pocket_themed(n):
    """Pocket's icon where Android recolours it to match the wallpaper. Only the
    shape counts there, so the cartridge's screen and slots are cut out."""
    big = 432
    shape = Image.new("L", (big, big), 0)
    d = ImageDraw.Draw(shape)
    x, y, u = 128, 121, 7                      # inside Android's safe circle
    d.rectangle((x + 2 * u, y, x + 24 * u, y + 27 * u - 1), fill=255)
    d.rectangle((x, y + 3 * u, x + 25 * u - 1, y + 27 * u - 1), fill=255)
    d.rectangle((x + 5 * u, y + 2 * u, x + 20 * u - 1, y + 4 * u - 1), fill=0)
    d.rectangle((x + 3 * u, y + 7 * u, x + 22 * u - 1, y + 22 * u - 1), fill=0)
    for r in range(11):
        d.rectangle((x + 9 * u, y + (9 + r) * u, x + (9 + 2 * min(r, 10 - r) + 1) * u - 1, y + (10 + r) * u - 1), fill=255)
    d.rectangle((x + 19 * u, y + 8 * u, x + 21 * u - 1, y + 10 * u - 1), fill=255)
    for i in range(3):
        d.rectangle((x + (3 + 2 * i) * u, y + 24 * u, x + (4 + 2 * i) * u - 1, y + 26 * u - 1), fill=0)
    d.rectangle((x + 16 * u, y + 24 * u, x + 22 * u - 1, y + 25 * u - 1), fill=0)
    img = Image.new("RGBA", (big, big), (255, 255, 255, 255))
    img.putalpha(shape)
    return img.resize((n, n), Image.Resampling.BOX)


def pocket():
    for name, n in (("m", 108), ("h", 162), ("xh", 216), ("xxh", 324), ("xxxh", 432)):
        folder, size = f"android/app/src/main/res/mipmap-{name}dpi/", round(n * .48)
        front = canvas(n, n)
        over(front, cartridge(size), (n - size) // 2, (n - size) // 2)
        save(front, folder + "ic_launcher_foreground.png")
        save(pocket_themed(n), folder + "ic_launcher_monochrome.png")


def installers():
    # Inno Setup 6.6 and later, at 100, 125, 150, 175, 200, 225 and 250 percent.
    for w, h in ((202, 386), (269, 515), (336, 643), (403, 772), (430, 824), (498, 953), (534, 1022)):
        save(wizard(w, h).convert("RGB"), f"art/windows/installer/wizard-{w}.png")
    for n in (58, 77, 97, 116, 124, 143, 159):
        save(wizard_small(n), f"art/windows/installer/small-{n}.png")
    for w, h in ((596, 432), (796, 576), (994, 720), (1193, 864), (1272, 922), (1471, 1066), (1630, 1148)):
        save(scene(w, h), f"art/windows/installer/scene-{w}.png")
    big = save(dmg().convert("RGB"), "art/macos/dmg-background@2x.png")
    plain = big.resize(DMG_SIZE, Image.Resampling.BOX)
    plain.paste(banner(DMG_SIZE[0], 168, 1).convert("RGB"), (0, 0))   # drawn for this size, not halved
    save(plain, "art/macos/dmg-background.png")
    for n in (16, 32, 64, 128, 256, 512, 1024):   # the disk itself is the cartridge
        save(small(16) if n == 16 else cartridge(n, .05), f"art/macos/icons/disk-{n}.png")


if __name__ == "__main__":
    argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter).parse_args()
    icons()
    installers()
    pocket()
    print("Drew the icons and the installers' pictures.")
