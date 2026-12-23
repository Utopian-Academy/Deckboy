#!/usr/bin/env python3
"""The site's tracker video, filmed from Deckboy itself: page, mixer and players.

WHY THIS EXISTS. James, 2026-12-23, on the drawn lanes version: "Too much info
graphic. It makes it look like that's what the software looks like", then "I
don't mind it being shown momentarily to help visualize what's happening for
people who don't know what a tracker is". So everything that looks like an
interface here is the real app, filmed: the tracker's page framed close enough
to read on a phone, moved to the drums' channels when they matter, and Deckboy's
own mixer when an effect comes in. The lanes appear once, for a bar or two near
the start, laid over the real page as an explanation. The players are the
song's own render, untouched. The captions name features, not the moment:
James, 2026-12-23, "I don't like the text in the video. Why in the world would
you say the last hit?", then "Actual, really feature descriptive text would
help". Each is laid over the top of the app's picture, on a dark band only as
tall as its words, while that picture shows the feature; there is no strip
between the app and the players, so nothing is left black when no line is up.

HOW. As tools/record_tracker_video.py does: the song is played at a quarter of
its tempo while the desk is pictured, once for each view (the tune's channels,
the drums', the mixer), and each picture is filed under the row the desk was
hearing; laid one a row at the real tempo, they move as the desk does at full
speed. The shots are chosen by song position in tools/tracker_film.json.

    python tools/film_tracker_video.py --exe build/Deckboy --out OUT [--commands mix.txt] [--sound mix.mp4]

--sound takes the sound from another render of the same song (a mix with
plugins made on another computer, for example); it must start as the song does.
"""
import argparse
import colorsys
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
from example_show_runtime import Runtime  # noqa: E402
from annotate_tracker_video import AMBER, font, position, read_song  # noqa: E402

SLOW_BPM, SLOW_SPEED = 32, 12   # a row lasts about a second, longer than a snapshot takes, so every row is pictured
PHASE_S = 0.06  # how long into each row it is pictured
W = 1080
TOP_H, PLAYERS_H = 960, 960


def music(db):
    return dict(re.findall(r'(\w+)=("[^"]*"|\S+)', db.send("MUSIC")))


def wait_file(path, seconds=10.0):
    deadline = time.monotonic() + seconds
    while time.monotonic() < deadline:
        if path.exists() and path.stat().st_size > 1000:
            time.sleep(0.15)
            return True
        time.sleep(0.05)
    return False


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--exe", required=True)
    ap.add_argument("--out", default="tracker-film")
    ap.add_argument("--song", default=str(ROOT / "data" / "demos" / "tracker-collage.poop"))
    ap.add_argument("--commands", default=None)
    ap.add_argument("--sound", default=None)
    ap.add_argument("--film", default=str(ROOT / "tools" / "tracker_film.json"))
    ap.add_argument("--ui-scale", default="1.5")
    ap.add_argument("--players", default=None, help="a players render to use instead of making one")
    ap.add_argument("--clips", default=None, help="the folder of the film file's filmed clips (a view with \"clip\")")
    ap.add_argument("--frames", default=None, help="keep the views' pictures here, and film again only a view whose setup or crop changed")
    args = ap.parse_args()
    from PIL import Image, ImageDraw

    film = json.loads(Path(args.film).read_text(encoding="utf-8"))
    out = Path(args.out).resolve()
    out.mkdir(parents=True, exist_ok=True)
    ffmpeg = shutil.which("ffmpeg")
    work = Path(tempfile.mkdtemp(prefix="deckboy-tracker-film-"))
    frames = Path(args.frames) if args.frames else work / "frames"
    frames.mkdir(parents=True, exist_ok=True)
    try:
        folder = work / "show"
        folder.mkdir()
        show = folder / "show.deckboy"
        show.write_text("update_check\t0\nui_sounds\t0\nui_scale\t%s\n" % args.ui_scale, encoding="utf8")
        seen = {}
        with Runtime(os.path.abspath(args.exe), folder / "run", show) as db:
            time.sleep(1.0)
            db.send("MUSIC IMPORT %s" % args.song)
            db.send("DASH TRACKER")
            db.send("TRACKER MODE MUSIC")
            deadline = time.monotonic() + 60
            while time.monotonic() < deadline:
                m = re.search(r"loaded=(\d+) failed=(\d+) of (\d+)", db.send("MUSIC LOADED"))
                if m and int(m.group(1)) + int(m.group(2)) == int(m.group(3)):
                    break
                time.sleep(0.5)
            if args.commands:
                for line in Path(args.commands).read_text(encoding="utf-8").splitlines():
                    if line.strip() and not line.lstrip().startswith("#"):
                        reply = db.send(line.strip())
                        if not reply.startswith("OK"):
                            print("  %s -> %s" % (line.strip(), reply))
            st = music(db)
            bpm, speed = int(st.get("bpm", "145")), int(st.get("speed", "6"))
            players = Path(args.players) if args.players else out / "players.mp4"
            if not args.players:
                db.send("MUSIC SHAPE FILL")
                if players.exists():
                    players.unlink()
                db.send("MUSIC RENDER %s 0 %dx%d" % (players, W, PLAYERS_H))
                deadline = time.monotonic() + 300
                while time.monotonic() < deadline and 'render="rendered' not in db.send("MUSIC"):
                    time.sleep(0.5)
                db.send("MUSIC SHAPE 916")
            db.send("MUSIC BPM %d" % SLOW_BPM)
            db.send("MUSIC SPEED %d" % SLOW_SPEED)
            n = 0
            # one pass for each view the film uses
            for view in film["views"]:
                name, setup = view["name"], view.get("setup", [])
                if "clip" in view:
                    continue   # filmed elsewhere: see below
                stamp = frames / (name + ".view.json")
                if args.frames and stamp.exists() and json.loads(stamp.read_text()) == dict(view, slow_bpm=SLOW_BPM, slow_speed=SLOW_SPEED, phase=PHASE_S) and any(frames.glob(name + "_*.png")):
                    seen[name] = {True: True}
                    continue
                for old in frames.glob(name + "_*.png"):
                    old.unlink()
                db.send("MUSIC VIEW PATTERN")
                for cmd in setup:
                    db.send(cmd)
                time.sleep(0.4)
                seen[name] = {}
                db.send("MUSIC PLAY SONG")
                # each row is pictured the same short time after it starts, so meters and moving knobs
                # stand where they stand that long into the row at the real tempo, not wherever the
                # snapshot happened to fall in a row that lasts a second here
                last_order, prev = -1, None
                while True:
                    at = music(db)
                    if at.get("state") == "stopped" or "row" not in at or "order" not in at:
                        if at.get("state") == "stopped":
                            break
                        time.sleep(0.005)
                        continue
                    pos = (int(at["order"], 16), int(at["row"], 16))
                    if pos == prev:
                        time.sleep(0.005)
                        continue
                    if pos[0] < last_order:
                        break
                    prev, last_order = pos, pos[0]
                    time.sleep(PHASE_S)
                    bmp = frames / ("f%05d.bmp" % n)
                    db.send("UISNAP %s" % bmp)
                    if not wait_file(bmp, 5.0):
                        break
                    if pos not in seen[name]:
                        img = Image.open(bmp)
                        w, h = img.size
                        c = view["crop"]
                        img = img.crop((int(c[0] * w), int(c[1] * h), int(c[2] * w), int(c[3] * h)))
                        img.convert("RGB").resize((W, TOP_H), Image.LANCZOS).save(frames / ("%s_%03d_%02d.png" % (name, pos[0], pos[1])))
                        seen[name][pos] = True
                    bmp.unlink()
                    n += 1
                db.send("MUSIC STOP")
                time.sleep(0.5)
                stamp.write_text(json.dumps(dict(view, slow_bpm=SLOW_BPM, slow_speed=SLOW_SPEED, phase=PHASE_S)))
            db.send("MUSIC VIEW PATTERN")
            db.send("MUSIC BPM %d" % bpm)
            db.send("MUSIC SPEED %d" % speed)

        # the song's rows, in order, and which view and caption each gets
        pats, names, order = read_song(args.song, args.commands)
        rows = {p: len(r) for p, r in pats.items()}
        order = [o for o in order if o in rows] or order

        # a view filmed elsewhere (the mixer with VST3s, on a computer that has them): a clip at the real tempo,
        # silent, starting at the song position "clip_from"; each row gets the frame the clip shows at its time
        for view in film["views"]:
            if "clip" not in view:
                continue
            name = view["name"]
            clip = Path(args.clips or ".") / view["clip"]
            seen[name] = {}
            if not clip.exists():
                print("  no %s: the shots of view %s show the first view instead" % (clip, name))
                continue
            dump = work / ("clip_" + name)
            dump.mkdir()
            subprocess.run([ffmpeg, "-nostdin", "-loglevel", "error", "-i", str(clip), "-vf", "fps=60", str(dump / "c%05d.png")], check=True)
            got = sorted(dump.glob("c*.png"))
            start = position(view["clip_from"], order, rows)
            flat = [(o, r) for o in order for r in range(rows.get(o, 64))]
            real_row = speed * 2.5 / bpm
            for i, (o, r) in enumerate(flat[start:]):
                f = int(round(i * real_row * 60))
                if f >= len(got):
                    break
                img = Image.open(got[f])
                w, h = img.size
                c = view["crop"]
                img = img.crop((int(c[0] * w), int(c[1] * h), int(c[2] * w), int(c[3] * h)))
                img.convert("RGB").resize((W, TOP_H), Image.LANCZOS).save(frames / ("%s_%03d_%02d.png" % (name, o, r)))
                seen[name][(o, r)] = True
        total = sum(rows.get(o, 64) for o in order)
        shots = [(position(s["from"], order, rows), position(s["to"], order, rows), s) for s in film["shots"]]
        caps = [(position(c["from"], order, rows), position(c["to"], order, rows), c["text"]) for c in film.get("captions", [])]
        lanes = film.get("lanes")
        lanes_at = (position(lanes["from"], order, rows), position(lanes["to"], order, rows)) if lanes else (1, 0)
        row_s = speed * 2.5 / bpm
        probe = subprocess.run([ffmpeg, "-nostdin", "-i", str(players), "-af", "silencedetect=n=-45dB:d=0.02", "-f", "null", "-"],
                               capture_output=True, text=True).stderr
        m = re.search(r"silence_end: ([\d.]+)", probe)
        lead = float(m.group(1)) if m and float(m.group(1)) < 1.0 else 0.0

        cap_f = font("IBMPlexSansCondensed-SemiBold.ttf", 48)
        big = font("IBMPlexSansCondensed-SemiBold.ttf", 44)
        small = font("IBMPlexSansCondensed-SemiBold.ttf", 24)
        kpos = []
        for o in order:
            for r in range(rows.get(o, 64)):
                kpos.append((o, r))
        last_pic = {}

        def picture(view, k):
            o, r = kpos[min(k, len(kpos) - 1)]
            p = frames / ("%s_%03d_%02d.png" % (view, o, r))
            if p.exists():
                last_pic[view] = p
            return last_pic.get(view) or next(iter(sorted(frames.glob(view + "_*.png"))), None)

        def lanes_overlay(img, k):
            """The lanes, once: over the real page, dimmed, each column's coming notes as blocks falling to its player."""
            dim = Image.new("RGBA", img.size, (0, 0, 0, 150))
            img.alpha_composite(dim)
            d = ImageDraw.Draw(img)
            per = TOP_H / 14.0
            for ch, (x0, x1) in enumerate(film["lanes"]["columns"], 1):
                d.rounded_rectangle((x0, 4, x1, TOP_H - 4), radius=10, outline=AMBER + (220,), width=3)
                for j in range(0, 14):
                    kk = k + j
                    if kk >= len(kpos):
                        break
                    o, r = kpos[kk]
                    cell = pats.get(o, [])[r][ch - 1] if r < len(pats.get(o, [])) else "..."
                    parts = cell.split()
                    if len(parts) < 2 or parts[0] in ("...", "===") or not re.match(r"[0-9A-Fa-f]{2}$", parts[1]):
                        continue
                    inst = int(parts[1], 16)
                    hh = (inst * 0.137) % 1.0
                    rr, gg, bb = colorsys.hsv_to_rgb(hh, 0.55, 0.95)
                    y1 = TOP_H - 10 - j * per
                    d.rounded_rectangle((x0 + 10, y1 - 56, x1 - 10, y1), radius=10, fill=(int(rr * 255), int(gg * 255), int(bb * 255), 235))
                    d.text((x0 + 22, y1 - 52), parts[0], font=big, fill=(10, 20, 10, 255))
                    d.text((x0 + 116, y1 - 40), names.get(inst, "")[:16], font=small, fill=(10, 20, 10, 255))
                cx = (x0 + x1) // 2
                d.polygon([(cx - 22, TOP_H - 40), (cx + 22, TOP_H - 40), (cx, TOP_H - 4)], fill=AMBER + (235,))

        listing = []
        prev, start = None, 0
        sig_of = []
        for k in range(total):
            view = next((s["view"] for a, b, s in shots if a <= k <= b), film["views"][0]["name"])
            cap = next((t for a, b, t in caps if a <= k <= b), "")
            in_lanes = lanes_at[0] <= k <= lanes_at[1]
            pic = picture(view, k)
            sig = (str(pic), cap, k if in_lanes else -1)
            sig_of.append(sig)
        # one picture for each run of rows that look the same
        k = 0
        n_out = 0
        while k < total:
            j = k
            while j + 1 < total and sig_of[j + 1] == sig_of[k]:
                j += 1
            pic, cap, lk = sig_of[k]
            img = Image.new("RGBA", (W, TOP_H), (0, 0, 0, 255))
            if pic and pic != "None":
                img.paste(Image.open(pic).convert("RGBA"), (0, 0))
            if lk >= 0:
                lanes_overlay(img, lk)
            d = ImageDraw.Draw(img)
            if cap:
                # a dark band over the top of the picture, as tall as the words, which wrap to two lines at most
                words = cap.split()
                lines = [cap]
                if d.textlength(cap, font=cap_f) > W - 80:
                    # two lines of about the same width, never one word left alone
                    cut = min(range(1, len(words)), key=lambda i: max(d.textlength(" ".join(words[:i]), font=cap_f),
                                                                     d.textlength(" ".join(words[i:]), font=cap_f)))
                    lines = [" ".join(words[:cut]), " ".join(words[cut:])]
                band = Image.new("RGBA", (W, 24 + 58 * len(lines)), (0, 0, 0, 205))
                img.alpha_composite(band, (0, 0))
                d = ImageDraw.Draw(img)
                for i, t in enumerate(lines):
                    tw = d.textlength(t, font=cap_f)
                    d.text(((W - tw) / 2, 10 + 58 * i), t, font=cap_f, fill=(255, 255, 255, 255))
            p = work / ("o%05d.png" % n_out)
            img.convert("RGB").save(p)
            dur = (j - k + 1) * row_s + (lead if k == 0 else 0.0)
            listing.append("file '%s'\nduration %.6f\n" % (p, dur))
            n_out += 1
            k = j + 1
        listing[-1] = listing[-1].replace("duration ", "duration 1") if False else listing[-1]
        last_line = listing[-1].split("\n")[0]
        listing.append("%s\nduration 5.0\n%s\n" % (last_line, last_line))   # the tail: the last picture held
        (work / "top.txt").write_text("".join(listing))
        top = work / "top.mp4"
        subprocess.run([ffmpeg, "-nostdin", "-loglevel", "error", "-y", "-f", "concat", "-safe", "0", "-i", str(work / "top.txt"),
                        "-vf", "fps=30,format=yuv420p", "-c:v", "libx264", "-crf", "18", str(top)], check=True)
        sound = args.sound or str(players)
        final = out / "tracker-film.mp4"
        subprocess.run([ffmpeg, "-nostdin", "-loglevel", "error", "-y", "-i", str(top), "-i", str(players), "-i", sound,
                        "-filter_complex", "[0:v][1:v]vstack=2,format=yuv420p[v]", "-map", "[v]", "-map", "2:a",
                        "-shortest", "-c:v", "libx264", "-crf", "22", "-preset", "slow", "-c:a", "aac", "-b:a", "192k",
                        "-movflags", "+faststart", str(final)], check=True)
        print("wrote %s (%d pictures; %s)" % (final, n_out, ", ".join("%s %d rows" % (v, len(s)) for v, s in seen.items())))
        return 0
    finally:
        shutil.rmtree(work, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main())
