#!/usr/bin/env python3
"""The site's tracker video as LANES: each channel's notes falling into its player.

WHY THIS EXISTS. James, 2026-12-23, on the video with the tracker's page above
the players: "I think we need to find a better way to display the tracker",
and of the ways offered he chose "Lanes over the tiles". The page itself is too
small and too dense to read on a phone. So the notes are drawn from the song,
big: each channel has a lane over its own player, the notes travel along it and
land in the tile on the row they play, and the tile is the clip they fire.

The players sit in the middle of the frame, 1080 x 960, three across and two down. The
tune's channels (1-3) fall from the top into the upper row of players; the
drums' (4-6) rise from the bottom into the lower row. It opens on Deckboy's
own tracker page, the real one, for a moment, so the lanes are seen to be
the same notes. Captions and effect tags come from
tools/tracker_lanes_story.json, at song positions, as
tools/annotate_tracker_video.py draws them.

    python tools/record_tracker_video.py --exe build/Deckboy --out OUT --no-page [--commands mix.txt]
    python tools/lanes_tracker_video.py --players OUT/tracker-at-work-players.mp4 \\
        --timing OUT/tracker-at-work.json [--page tracker-at-work.mp4] [--commands mix.txt] --out lanes.mp4

--page is a recording with the page in its top half (record_tracker_video.py
without --no-page), for the opening. --commands is the mix the players were
recorded with: its MUSIC CELL lines are notes and effects the lanes show.
"""
import argparse
import colorsys
import json
import subprocess
import sys
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

sys.path.insert(0, str(Path(__file__).resolve().parent))
from annotate_tracker_video import AMBER, DEEP, INK, SOFT, font, position, read_song  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
W, H = 1080, 1920
FPS = 30
TILES_Y, TILES_H = 480, 960          # the players: 1080 x 960, three across, two down
LANE_ROWS = 10                       # rows of the song a lane shows ahead
OPEN_ROWS = 32                       # the real page, then the lanes from here


def colour(inst):
    """An instrument's own colour, as the tracker's tiles give a sound with no picture."""
    h = (inst * 0.137) % 1.0
    r, g, b = colorsys.hsv_to_rgb(h, 0.55, 0.95)
    return int(r * 255), int(g * 255), int(b * 255)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--players", required=True)
    ap.add_argument("--timing", required=True)
    ap.add_argument("--page", default=None, help="a recording with the real page in its top 960 lines, for the opening")
    ap.add_argument("--story", default=str(ROOT / "tools" / "tracker_lanes_story.json"))
    ap.add_argument("--song", default=str(ROOT / "data" / "demos" / "tracker-collage.poop"))
    ap.add_argument("--commands", default=None)
    ap.add_argument("--out", required=True)
    ap.add_argument("--ffmpeg", default="ffmpeg")
    args = ap.parse_args()

    timing = json.loads(Path(args.timing).read_text())
    story = json.loads(Path(args.story).read_text(encoding="utf-8"))
    pats, names, order = read_song(args.song, args.commands)
    order = timing.get("order") or order
    rows = {p: len(r) for p, r in pats.items()}
    lead, row_s = float(timing["lead"]), float(timing["row_seconds"])
    chname = story.get("channel_names", {})

    # Every cell along the song, with its time: (time, row index, channel, note, inst, vol, fx).
    events, k = [], 0
    for o in order:
        for r in range(rows.get(o, 64)):
            cells = pats.get(o, [])[r] if r < len(pats.get(o, [])) else []
            for ch, cell in enumerate(cells[:6], 1):
                parts = cell.split()
                if len(parts) < 4 or cell.replace(".", "").replace(" ", "") == "":
                    continue
                note, inst, vol, fx = parts[:4]
                if note == "..." and fx == "...":
                    continue
                events.append((lead + k * row_s, k, ch, note, None if inst in ("..", "  ") else int(inst, 16),
                               None if vol == ".." else int(vol, 16), None if fx == "..." else fx))
            k += 1
    total_rows = k
    end_t = lead + total_rows * row_s

    caps = [(position(c["from"], order, rows), position(c["to"], order, rows), c) for c in story["captions"]]
    tags = [(position(t["from"], order, rows), position(t["to"], order, rows), t) for t in story["tags"]]
    # who each channel's player is, row by row
    who, last = [], {c: None for c in range(1, 7)}
    for _, kk, ch, note, inst, _, _ in sorted(events, key=lambda e: e[1]):
        while len(who) < kk:
            who.append(dict(last))
        if inst and note not in ("===",):
            last[ch] = inst
    while len(who) <= total_rows:
        who.append(dict(last))

    big = font("IBMPlexSansCondensed-SemiBold.ttf", 44)
    small = font("IBMPlexSansCondensed-SemiBold.ttf", 24)
    mono = font("ShareTechMono-Regular.ttf", 26)
    title_f, text_f = font("IBMPlexSansCondensed-SemiBold.ttf", 46), font("IBMPlexSansCondensed-SemiBold.ttf", 32)
    head_f = font("IBMPlexSansCondensed-SemiBold.ttf", 28)

    lane_len = TILES_Y                      # pixels from a lane's far end to its player
    pps = lane_len / (LANE_ROWS * row_s)    # pixels a second

    def lane_geom(ch):
        """x of the lane, the y where notes land, and which way they travel (+1 down, -1 up)."""
        col = (ch - 1) % 3
        x = col * 360
        if ch <= 3:
            return x, TILES_Y, +1
        return x, TILES_Y + TILES_H, -1

    def wrap(d, text, f, width):
        words, lines, cur = text.split(), [], ""
        for w in words:
            t = (cur + " " + w).strip()
            if d.textlength(t, font=f) <= width or not cur:
                cur = t
            else:
                lines.append(cur)
                cur = w
        if cur:
            lines.append(cur)
        return lines

    def draw_lanes(img, t):
        d = ImageDraw.Draw(img, "RGBA")
        # the lanes: dark green, a line on every beat, brighter on the bar
        for ch in range(1, 7):
            x, land, way = lane_geom(ch)
            top = 0 if way > 0 else land
            d.rectangle((x, top, x + 359, top + lane_len - 1), fill=DEEP + (255,))
            d.line((x, top, x, top + lane_len), fill=(30, 70, 30, 255), width=2)
        now_row = (t - lead) / row_s
        first = int(now_row) - 2
        for kk in range(first, first + LANE_ROWS + 4):
            if kk < 0 or kk % 4:
                continue
            dy = (kk - now_row) * row_s * pps
            bar = kk % 16 == 0
            for way, land in ((+1, TILES_Y), (-1, TILES_Y + TILES_H)):
                y = land - way * dy
                if (way > 0 and 0 <= y <= land) or (way < 0 and land <= y <= H):
                    d.line((0, y, W, y), fill=(40, 95, 40, 255) if bar else (25, 60, 25, 255), width=3 if bar else 1)
        # each lane's name at its far end
        for ch in range(1, 7):
            x, land, way = lane_geom(ch)
            label = "%d %s" % (ch, chname.get(str(ch), ""))
            y = 8 if way > 0 else H - 44
            d.text((x + 14, y), label.upper(), font=head_f, fill=SOFT + (255,))
        # the notes on their way
        for (et, kk, ch, note, inst, vol, fx) in events:
            dt = et - t
            if dt < -0.12 or dt > LANE_ROWS * row_s:
                continue
            x, land, way = lane_geom(ch)
            dist = dt * pps
            if note == "===":
                if dt < 0:
                    continue   # a key-off ends at the line, it does not go into the tile
                y = land - way * dist
                d.line((x + 30, y, x + 330, y), fill=(200, 80, 80, 220), width=4)
                continue
            if note == "...":
                # an effect on its own: a small tag at the lane's side
                if fx and dt >= 0:
                    y = land - way * dist
                    d.rounded_rectangle((x + 250, y - 16, x + 346, y + 16), radius=8, fill=AMBER + (200,))
                    d.text((x + 260, y - 14), fx, font=mono, fill=(0, 0, 0, 255))
                continue
            c = colour(inst or 1)
            # landing: the block sinks into the tile and fades
            fade = 1.0 if dt >= 0 else max(0.0, 1.0 + dt / 0.12)
            hgt = 62
            y = land - way * dist
            y0, y1 = (y - hgt, y) if way > 0 else (y, y + hgt)
            alpha = int(235 * fade)
            d.rounded_rectangle((x + 14, y0, x + 346, y1), radius=12, fill=c + (alpha,))
            if vol is not None:
                d.rectangle((x + 14, y1 - 6 if way > 0 else y0, x + 14 + int(332 * vol / 64), y1 if way > 0 else y0 + 6),
                            fill=(255, 255, 255, int(150 * fade)))
            nm = names.get(inst, "%02X" % (inst or 0)) if inst else ""
            if note == "C-4" and ch >= 4:
                # a drum plays at its own speed: its name says more than C-4
                d.text((x + 28, y0 + 8), nm[:16], font=head_f if len(nm) > 12 else big, fill=(10, 20, 10, alpha))
            else:
                d.text((x + 28, y0 + 6), note, font=big, fill=(10, 20, 10, alpha))
                d.text((x + 140, y0 + 18), nm[:18], font=small, fill=(10, 20, 10, alpha))
            if fx:
                d.rounded_rectangle((x + 270, y0 + 4, x + 342, y0 + 34), radius=7, fill=(0, 0, 0, int(140 * fade)))
                d.text((x + 278, y0 + 5), fx, font=mono, fill=AMBER + (alpha,))
        # the line the notes land on
        for land in (TILES_Y, TILES_Y + TILES_H):
            d.line((0, land, W, land), fill=AMBER + (255,), width=4)

    def draw_overlay(img, t):
        d = ImageDraw.Draw(img, "RGBA")
        i = int((t - lead) / row_s) if t >= lead else 0
        i = min(i, total_rows)
        # the players' labels and the effects' tags
        active = {}
        for a, b, tg in tags:
            if a <= i <= b:
                active.setdefault(int(tg["channel"]), []).append(tg["tag"])
        now = who[min(i, len(who) - 1)]
        for ch in range(1, 7):
            col, rw = (ch - 1) % 3, (ch - 1) // 3
            x, y = col * 360, TILES_Y + rw * (TILES_H // 2)
            inst = now.get(ch)
            label = names.get(inst, "") if inst else ""
            if label:
                tl = d.textlength(label, font=small)
                ly = y + 8 if rw == 0 else y + TILES_H // 2 - 44
                d.rounded_rectangle((x + 8, ly, x + 8 + tl + 20, ly + 36), radius=9, fill=(0, 0, 0, 165))
                d.text((x + 18, ly + 4), label, font=small, fill=INK + (255,))
            if ch in active:
                d.rectangle((x + 2, y + 2, x + 357, y + TILES_H // 2 - 3), outline=AMBER + (255,), width=5)
                ty = y + 52 if rw == 0 else y + TILES_H // 2 - 88
                for tag in active[ch]:
                    tl = d.textlength(tag, font=mono)
                    d.rounded_rectangle((x + 8, ty, x + 8 + tl + 20, ty + 34), radius=9, fill=AMBER + (235,))
                    d.text((x + 18, ty + 2), tag, font=mono, fill=(0, 0, 0, 255))
                    ty += 40 if rw == 0 else -40
        # the caption: over the tune's lanes, near their top
        for a, b, c in caps:
            if a <= i <= b and not (c.get("mark") and t < lead + OPEN_ROWS * row_s and args.page):
                inner = W - 2 * 30 - 2 * 24
                tl = wrap(d, c["title"], title_f, inner)
                xl = wrap(d, c.get("text", ""), text_f, inner)
                hgt = 20 + len(tl) * 54 + (6 + len(xl) * 40 if xl else 0) + 18
                box = (30, 54, W - 30, 54 + hgt)
                d.rounded_rectangle(box, radius=16, fill=(5, 14, 5, 225), outline=SOFT + (110,), width=2)
                d.rectangle((box[0], box[1] + 16, box[0] + 8, box[3] - 16), fill=AMBER + (255,))
                y = box[1] + 16
                for ln in tl:
                    d.text((box[0] + 24, y), ln, font=title_f, fill=INK + (255,))
                    y += 54
                y += 6
                for ln in xl:
                    d.text((box[0] + 24, y), ln, font=text_f, fill=SOFT + (255,))
                    y += 40

    # the players, frame by frame, and the page for the opening
    pl = subprocess.Popen([args.ffmpeg, "-nostdin", "-v", "error", "-i", args.players, "-vf", "scale=%d:%d" % (W, TILES_H),
                           "-f", "rawvideo", "-pix_fmt", "rgb24", "-r", str(FPS), "-"], stdout=subprocess.PIPE)
    pg = None
    if args.page:
        pg = subprocess.Popen([args.ffmpeg, "-nostdin", "-v", "error", "-i", args.page, "-vf",
                               "crop=1080:960:0:0,scale=1080:960", "-f", "rawvideo", "-pix_fmt", "rgb24", "-r", str(FPS), "-"],
                              stdout=subprocess.PIPE)
    out = subprocess.Popen([args.ffmpeg, "-nostdin", "-v", "error", "-y", "-f", "rawvideo", "-pix_fmt", "rgb24",
                            "-s", "%dx%d" % (W, H), "-r", str(FPS), "-i", "-", "-i", args.players, "-map", "0:v", "-map", "1:a?",
                            "-c:v", "libx264", "-crf", "21", "-preset", "slow", "-pix_fmt", "yuv420p", "-c:a", "aac", "-b:a", "192k",
                            "-shortest", "-movflags", "+faststart", args.out], stdin=subprocess.PIPE)
    open_end = lead + OPEN_ROWS * row_s
    fade_len = 0.6
    f = 0
    page_frame = None
    while True:
        raw = pl.stdout.read(W * TILES_H * 3)
        if len(raw) < W * TILES_H * 3:
            break
        t = f / FPS
        img = Image.new("RGB", (W, H), DEEP)
        img.paste(Image.frombytes("RGB", (W, TILES_H), raw), (0, TILES_Y))
        draw_lanes(img, t)
        if pg is not None:
            praw = pg.stdout.read(1080 * 960 * 3)
            if len(praw) == 1080 * 960 * 3:
                page_frame = Image.frombytes("RGB", (1080, 960), praw)
            if page_frame is not None and t < open_end + fade_len:
                # the real page over the lanes, then gone: the same notes
                a = 1.0 if t < open_end else max(0.0, 1.0 - (t - open_end) / fade_len)
                top = page_frame.crop((0, 160, 1080, 160 + TILES_Y))
                bottom = page_frame.crop((0, 960 - (H - TILES_Y - TILES_H), 1080, 960))
                img.paste(Image.blend(img.crop((0, 0, W, TILES_Y)), top, a), (0, 0))
                img.paste(Image.blend(img.crop((0, TILES_Y + TILES_H, W, H)), bottom, a), (0, TILES_Y + TILES_H))
                if t < open_end + fade_len:
                    d = ImageDraw.Draw(img, "RGBA")
                    msg = "Deckboy's tracker" if t < open_end - 1.2 else "the same notes, as lanes"
                    tl = d.textlength(msg, font=title_f)
                    d.rounded_rectangle(((W - tl) / 2 - 24, TILES_Y - 96, (W + tl) / 2 + 24, TILES_Y - 26), radius=14,
                                        fill=AMBER + (int(235 * a),))
                    d.text(((W - tl) / 2, TILES_Y - 92), msg, font=title_f, fill=(0, 0, 0, int(255 * a)))
        draw_overlay(img, t)
        out.stdin.write(img.tobytes())
        f += 1
    out.stdin.close()
    out.wait()
    pl.wait()
    if pg is not None:
        pg.kill()
    print("wrote %s (%d frames, the song %.1f s)" % (args.out, f, end_t))
    return 0


if __name__ == "__main__":
    sys.exit(main())
