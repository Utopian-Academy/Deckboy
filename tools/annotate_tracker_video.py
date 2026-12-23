#!/usr/bin/env python3
"""Notes over the site's tracker video: what is happening, as it happens.

WHY THIS EXISTS. James, 2026-12-23, on the video of Deckboy Collage with the
tracker's page above the players: "Maybe some sweet info graphs over it
explaining what is happening?" The video is recorded again whenever the page,
the song or its mix changes (tools/record_tracker_video.py), so the notes are
not drawn on one recording by hand: they are written against the SONG, at
ORDER:ROW positions (tools/tracker_video_story.json), and this places them on
any recording from the timing file the recorder writes beside it.

What it draws, in Deckboy's own colours (the tracker's dark green, its light
green ink, the amber of a hit):

  * a caption at the foot of the tracker's page: what this part of the song
    shows, a title and a line;
  * on every player's tile, small in its top corner, its channel and the
    player it is now (the instrument that channel last played);
  * on a channel whose effect is doing something, a tag under that label and
    an amber outline round the tile, for as long as it lasts.

They keep to the corners and the page, off the players' faces and hands, and
are sized to be read on a phone at the video's own 1080 x 1920.

    python tools/annotate_tracker_video.py --video tracker-at-work.mp4 \\
        [--timing tracker-at-work.json] [--story tools/tracker_video_story.json] \\
        [--song data/demos/tracker-collage.poop] [--commands mix.txt] --out explained.mp4

--commands is the same mix file the recording was made with: its MUSIC CELL
lines change which player a channel has, so the labels follow them.
"""
import argparse
import json
import re
import subprocess
import sys
import tempfile
import zipfile
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parents[1]
FONTS = ROOT / "data" / "fonts"
DEEP = (11, 26, 11)
INK = (214, 255, 214)
SOFT = (150, 215, 150)
AMBER = (255, 176, 0)


def font(name, size):
    try:
        return ImageFont.truetype(str(FONTS / name), size)
    except OSError:
        return ImageFont.load_default()


def position(text, order, rows):
    """ORDER:ROW (hex) to a row index counted through the song; END is the last."""
    total = sum(rows[o] for o in order)
    if text.upper() == "END":
        return total + 64   # past the end: the tail
    o, r = (int(v, 16) for v in text.split(":"))
    return sum(rows[order[k]] for k in range(min(o, len(order)))) + r


def read_song(path, commands):
    """Each pattern's cells, from the .poop, with the mix file's MUSIC CELL lines on top; the instruments' names."""
    pats, names, order = {}, {}, []
    with zipfile.ZipFile(path) as z:
        for name in z.namelist():
            m = re.match(r"patterns/([0-9A-Fa-f]{2})\.txt$", name)
            if m:
                rows = []
                for ln in z.read(name).decode("utf-8", "replace").splitlines():
                    mm = re.match(r"([0-9A-F]{2}) \| (.*)", ln.strip())
                    if mm:
                        rows.append([c.strip() for c in mm.group(2).split("|")])
                pats[int(m.group(1), 16)] = rows
        song = z.read("song.txt").decode("utf-8", "replace")
        n = 0
        for ln in song.splitlines():
            if ln.startswith("TURD"):
                n += 1
                nm = re.search(r";name=([^;]*)", ln)
                names[n] = (nm.group(1) if nm else "").replace("%3B", ";").replace("%3D", "=").replace("%25", "%")
            m = re.match(r"order=([0-9A-Fa-f ]+)", ln.strip())
            if m:
                order = [int(v, 16) for v in m.group(1).split()]
    if commands:
        for ln in Path(commands).read_text(encoding="utf-8").splitlines():
            w = ln.split()
            if w[:2] == ["MUSIC", "CELL"] and len(w) >= 9:
                p, r, ch = int(w[2], 16), int(w[3], 16), int(w[4])
                rows = pats.setdefault(p, [["... .. .. ..."] * 6 for _ in range(64)])
                rows[r][ch - 1] = " ".join(w[5:9])
            elif w[:2] == ["MUSIC", "ORDER"]:
                order = [int(v, 16) for v in w[2:]]
            elif w[:3] == ["MUSIC", "PATTERN", "ADD"]:
                pats[max(pats) + 1] = [["... .. .. ..."] * 6 for _ in range(int(w[3]) if len(w) > 3 else 64)]
    return pats, names, order


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--video", required=True)
    ap.add_argument("--timing", default=None, help="the recorder's .json (default: beside the video)")
    ap.add_argument("--story", default=str(ROOT / "tools" / "tracker_video_story.json"))
    ap.add_argument("--song", default=str(ROOT / "data" / "demos" / "tracker-collage.poop"))
    ap.add_argument("--commands", default=None)
    ap.add_argument("--out", required=True)
    ap.add_argument("--ffmpeg", default="ffmpeg")
    args = ap.parse_args()

    timing = json.loads(Path(args.timing or Path(args.video).with_suffix(".json")).read_text())
    story = json.loads(Path(args.story).read_text(encoding="utf-8"))
    pats, names, order = read_song(args.song, args.commands)
    order = timing.get("order") or order
    rows = {p: len(r) for p, r in pats.items()}
    for p in order:
        rows.setdefault(p, 64)
    W, H = timing.get("size", [1080, 1920])
    px, py, pw, ph = timing.get("players", [0, 960, 1080, 960])
    nch = max(len(r[0]) for r in pats.values() if r)
    # the tiles as the render lays them out: three across, two down for six
    # channels in a landscape box (Engine::gridFor)
    cols = 3 if nch > 4 else 2 if nch > 1 else 1
    if nch <= 3:
        cols = nch
    grid_rows = (nch + cols - 1) // cols
    tw, th = pw // cols, ph // grid_rows
    tiles = {c + 1: (px + (c % cols) * tw, py + (c // cols) * th, tw, th) for c in range(nch)}

    # who each channel's player is at every row: the instrument it last played
    who, last = [], {c: None for c in range(1, nch + 1)}
    for o in order:
        for r in range(rows[o]):
            cells = pats.get(o, [])[r] if r < len(pats.get(o, [])) else []
            for c, cell in enumerate(cells[:nch], 1):
                parts = cell.split()
                if len(parts) >= 2 and re.match(r"[0-9A-Fa-f]{2}$", parts[1]) and parts[0] not in ("...", "==="):
                    last[c] = int(parts[1], 16)
            who.append(dict(last))
    total = len(who)

    caps = [(position(c["from"], order, rows), position(c["to"], order, rows), c) for c in story["captions"]]
    tags = [(position(t["from"], order, rows), position(t["to"], order, rows), t) for t in story["tags"]]
    chname = story.get("channel_names", {})

    title_f, text_f = font("IBMPlexSansCondensed-SemiBold.ttf", 50), font("IBMPlexSansCondensed-SemiBold.ttf", 36)
    label_f, tag_f = font("IBMPlexSansCondensed-SemiBold.ttf", 28), font("ShareTechMono-Regular.ttf", 28)

    def wrap(draw, text, f, width):
        words, lines, cur = text.split(), [], ""
        for w in words:
            t = (cur + " " + w).strip()
            if draw.textlength(t, font=f) <= width or not cur:
                cur = t
            else:
                lines.append(cur)
                cur = w
        if cur:
            lines.append(cur)
        return lines

    def frame(i):
        img = Image.new("RGBA", (W, H), (0, 0, 0, 0))
        d = ImageDraw.Draw(img)
        # the caption, at the foot of the page
        for a, b, c in caps:
            if a <= i <= b and c.get("mark") == "row" and band:
                # the row being heard, ringed
                d.rounded_rectangle((14, band[0] - 6, W - 14, band[1] + 6), radius=8, outline=AMBER + (255,), width=5)
                tag = c.get("mark_text", "playing now")
                tl = d.textlength(tag, font=tag_f)
                d.rounded_rectangle((W - 30 - tl - 24, band[0] - 52, W - 30, band[0] - 12), radius=10, fill=AMBER + (235,))
                d.text((W - 30 - tl - 12, band[0] - 47), tag, font=tag_f, fill=(0, 0, 0, 255))
            if a <= i <= b:
                inner = W - 2 * 40 - 2 * 28
                tl = wrap(d, c["title"], title_f, inner)
                xl = wrap(d, c.get("text", ""), text_f, inner)
                hgt = 26 + len(tl) * 58 + (8 + len(xl) * 44 if xl else 0) + 22
                box = (40, py - 24 - hgt, W - 40, py - 24)
                d.rounded_rectangle(box, radius=18, fill=DEEP + (232,), outline=SOFT + (120,), width=2)
                d.rectangle((box[0], box[1] + 18, box[0] + 8, box[3] - 18), fill=AMBER + (255,))
                y = box[1] + 22
                for ln in tl:
                    d.text((box[0] + 28, y), ln, font=title_f, fill=INK + (255,))
                    y += 58
                y += 8
                for ln in xl:
                    d.text((box[0] + 28, y), ln, font=text_f, fill=SOFT + (255,))
                    y += 44
        # the tiles: channel and player, top left; an effect's tag under them
        now = who[min(i, total - 1)]
        active = {}
        for a, b, t in tags:
            if a <= i <= b:
                active.setdefault(int(t["channel"]), []).append(t["tag"])
        for c, (x, y, w, h) in tiles.items():
            inst = now.get(c)
            label = "%d %s" % (c, chname.get(str(c), ""))
            if inst:
                label += " · " + names.get(inst, "%02X" % inst)
            tl = d.textlength(label, font=label_f)
            d.rounded_rectangle((x + 10, y + 10, x + 10 + tl + 24, y + 10 + 42), radius=10, fill=(0, 0, 0, 165))
            d.text((x + 22, y + 14), label, font=label_f, fill=INK + (255,))
            if c in active:
                d.rectangle((x + 2, y + 2, x + w - 3, y + h - 3), outline=AMBER + (255,), width=5)
                ty = y + 58
                for tag in active[c]:
                    tl2 = d.textlength(tag, font=tag_f)
                    d.rounded_rectangle((x + 10, ty, x + 10 + tl2 + 24, ty + 40), radius=10, fill=AMBER + (235,))
                    d.text((x + 22, ty + 5), tag, font=tag_f, fill=(0, 0, 0, 255))
                    ty += 46
        return img

    lead, row_s = float(timing["lead"]), float(timing["row_seconds"])
    # Where the page's playing row is: the band the tracker lights, found in
    # a frame of the recording (the page scrolls; that row stays put).
    band = None
    grab = subprocess.run([args.ffmpeg, "-nostdin", "-v", "error", "-ss", "%.3f" % (lead + 8 * row_s), "-i", args.video,
                           "-frames:v", "1", "-f", "rawvideo", "-pix_fmt", "rgb24", "-"], capture_output=True).stdout
    if len(grab) >= W * H * 3:
        lit = []
        for y in range(0, py):
            xs = range(W // 5, W * 4 // 5, 16)
            r = sum(grab[(y * W + x) * 3] for x in xs) / len(xs)
            if r > 60:
                lit.append(y)
        if lit:
            # the longest run of lit lines
            runs, cur = [], [lit[0]]
            for y in lit[1:]:
                if y == cur[-1] + 1:
                    cur.append(y)
                else:
                    runs.append(cur)
                    cur = [y]
            runs.append(cur)
            best = max(runs, key=len)
            if len(best) >= 12:
                band = (best[0], best[-1])
    with tempfile.TemporaryDirectory(prefix="deckboy-annotate-") as tmp:
        tmp = Path(tmp)
        frames, listing, prev, start = [], [], None, 0
        sig = lambda i: (tuple(n for n, (a, b, _) in enumerate(caps) if a <= i <= b),
                         tuple(sorted(who[min(i, total - 1)].items())),
                         tuple(n for n, (a, b, _) in enumerate(tags) if a <= i <= b))
        # one picture for each run of rows that look the same, the last
        # carried past the song's end for its tail
        for i in range(total + 1):
            s = sig(i) if i < total else None
            if s != prev:
                if prev is not None:
                    frames.append((start, i))
                prev, start = s, i
        listing_lines = []
        for k, (a, b) in enumerate(frames):
            png = tmp / ("o%04d.png" % k)
            frame(a if a < total else total - 1).save(png)
            dur = (b - a) * row_s + (lead if k == 0 else 0.0)
            if k == len(frames) - 1:
                dur += 10.0   # the tail, and more: the video decides where it ends
            listing_lines.append("file '%s'\nduration %.6f\n" % (png, dur))
        listing_lines.append(listing_lines[-1].split("\n")[0] + "\n")
        (tmp / "overlay.txt").write_text("".join(listing_lines))
        print("%d overlay pictures for %d rows" % (len(frames), total))
        subprocess.run([args.ffmpeg, "-nostdin", "-loglevel", "error", "-y", "-i", args.video,
                        "-f", "concat", "-safe", "0", "-i", str(tmp / "overlay.txt"),
                        "-filter_complex", "[1:v]fps=30,format=rgba[o];[0:v][o]overlay=0:0:shortest=0:eof_action=pass,format=yuv420p[v]",
                        "-map", "[v]", "-map", "0:a?", "-c:v", "libx264", "-crf", "21", "-preset", "slow",
                        "-c:a", "copy", "-movflags", "+faststart", "-shortest", args.out], check=True)
    print("wrote %s" % args.out)
    return 0


if __name__ == "__main__":
    sys.exit(main())
