#!/usr/bin/env python3
"""A video of the music tracker at work: the pattern scrolling, and the players.

WHY THIS EXISTS. James, 2026-12-22, on the site's Deckboy Collage video: "It
would be nice if it actually showed the tracker and how it works as well ...
rather than only the output". So the video shows Deckboy's own tracker page,
the notes passing the playing row, above what those notes play: the output,
one film clip a channel. Both halves come from the real app: the page from
its UI snapshot, the players and the sound from its MUSIC RENDER.

HOW. A UI snapshot is too slow to keep up with the song at its tempo, so the
song is played at a quarter of the speed while the page is pictured, and each
picture is filed under the row the desk was hearing when it was taken. The
page only changes from row to row, so laying one picture a row at the song's
real tempo gives the page as it looks at full speed, in step with the render's
sound. Run it again whenever the tracker's page changes:

    python tools/record_tracker_video.py --exe build/Deckboy --out build/tracker-music

    --song      the .poop to play (default: data/demos/tracker-collage.poop)
    --crop      the page's part of the desk, as fractions x0,y0,x1,y1 of the
                UI snapshot (default: the pattern, its row numbers and first
                three channels at the desk's default size)
    --commands  a file of remote commands sent once the song is loaded, one a
                line (a mix: MUSIC FX, SEND, KNOB, CELL ...); # starts a note
    --players   the players' size, WxH (default 1080x960)
    --no-page   only the players and the timing file: for a video that draws
                its own picture of the notes (tools/lanes_tracker_video.py)

Writes tracker-at-work.mp4 (1080 x 1920: the page above, the players below),
tracker-at-work-page.png, a whole-desk picture to check the crop against, and
tracker-at-work.json: where each row of the song falls in the video, for
tools/annotate_tracker_video.py to put its notes on.
"""
import argparse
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

SEED = "update_check\t0\nui_sounds\t0\nui_scale\t1.0\n"
SLOW = 4    # the song is pictured at a quarter of its tempo


def write_timing(out, players, ffmpeg, song, bpm, speed, row_s, size, lead=None):
    """Where each row of the song falls in the video, for the notes drawn over it."""
    if lead is None:
        probe = subprocess.run([ffmpeg, "-nostdin", "-i", str(players), "-af", "silencedetect=n=-45dB:d=0.02",
                                "-f", "null", "-"], capture_output=True, text=True).stderr
        m = re.search(r"silence_end: ([\d.]+)", probe)
        lead = float(m.group(1)) if m and float(m.group(1)) < 1.0 else 0.0
    pw, ph = (int(v) for v in size.lower().split("x"))
    (out / "tracker-at-work.json").write_text(json.dumps({
        "lead": lead, "row_seconds": row_s, "bpm": bpm, "speed": speed,
        "rows": [len(p) for p in song["patterns"]], "order": song["order"],
        "views": {"drums": "rows 32-63 of the middle patterns", "tune": "the rest"},
        "size": [pw, 960 + ph], "page": [0, 0, pw, 960], "players": [0, 960, pw, ph],
        "players_file": str(players)}, indent=1))


def music(db):
    reply = db.send("MUSIC")
    return dict(re.findall(r'(\w+)=("[^"]*"|\S+)', reply))


def wait_file(path, seconds=20.0, min_size=1000):
    deadline = time.monotonic() + seconds
    last = -1
    while time.monotonic() < deadline:
        if path.exists() and path.stat().st_size >= min_size:
            size = path.stat().st_size
            if size == last:
                return True
            last = size
        time.sleep(0.05)
    return False


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--exe", required=True)
    ap.add_argument("--out", default="tracker-music")
    ap.add_argument("--song", default=str(ROOT / "data" / "demos" / "tracker-collage.poop"))
    ap.add_argument("--crop", default="0.288,0.314,0.512,0.745")
    ap.add_argument("--commands", default=None)
    ap.add_argument("--players", default="1080x960", help="the players' render, WxH")
    ap.add_argument("--no-page", action="store_true", help="the players and the timing only, no page")
    args = ap.parse_args()
    from PIL import Image
    out = Path(args.out).resolve()
    out.mkdir(parents=True, exist_ok=True)
    ffmpeg = shutil.which("ffmpeg")
    crop = [float(v) for v in args.crop.split(",")]
    work = Path(tempfile.mkdtemp(prefix="deckboy-tracker-video-"))
    try:
        folder = work / "show"
        folder.mkdir()
        show = folder / "show.deckboy"
        show.write_text(SEED, encoding="utf8")
        frames = work / "frames"
        frames.mkdir()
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
                    line = line.split("#", 1)[0].strip() if not line.lstrip().startswith("MUSIC CELL") else line.strip()
                    if not line:
                        continue
                    reply = db.send(line)
                    if not reply.startswith("OK"):
                        print("  %s -> %s" % (line, reply))
            # The order as it is now, and each pattern's rows from the file
            # (a pattern the commands added has the default 64).
            m = re.search(r"order=([0-9A-Fa-f ]+)", db.send("MUSIC SONG"))
            db_song = {"order": [int(x, 16) for x in m.group(1).split()] if m else [], "patterns": []}
            with zipfile.ZipFile(args.song) as z:
                for name in sorted(n for n in z.namelist() if re.match(r"patterns/[0-9A-Fa-f]{2}\.txt$", n)):
                    db_song["patterns"].append([ln for ln in z.read(name).decode("utf-8", "replace").splitlines()
                                                if re.match(r"[0-9A-F]{2} \|", ln)])
            while len(db_song["patterns"]) <= max(db_song["order"] or [0]):
                db_song["patterns"].append([""] * 64)
            st = music(db)
            bpm = int(st.get("bpm", "145"))
            speed = int(st.get("speed", "6"))
            # The players and the sound, at the song's own tempo, filling a
            # 1080 x 960 frame (three across, two down).
            db.send("MUSIC SHAPE FILL")
            players = out / "tracker-at-work-players.mp4"
            if players.exists():
                players.unlink()
            db.send("MUSIC RENDER %s 0 %s" % (players, args.players))
            deadline = time.monotonic() + 300
            while time.monotonic() < deadline and 'render="rendered' not in db.send("MUSIC"):
                time.sleep(0.5)
            db.send("MUSIC SHAPE 916")
            if args.no_page:
                row_s = speed * 2.5 / bpm
                write_timing(out, players, ffmpeg, db_song, bpm, speed, row_s, args.players)
                return 0
            # The page, a picture at a time, at a quarter of the tempo.
            db.send("MUSIC BPM %d" % max(32, bpm // SLOW))
            db.send("UISNAP %s" % (out / "tracker-at-work-page.bmp"))
            wait_file(out / "tracker-at-work-page.bmp")
            Image.open(out / "tracker-at-work-page.bmp").save(out / "tracker-at-work-page.png")
            (out / "tracker-at-work-page.bmp").unlink()
            seen = {"tune": {}, "drums": {}}
            n = 0
            # Two passes: the tune's channels (1-3), then the drums' (4-6),
            # brought into view by moving the cursor to the last channel.
            for view, tabs in (("tune", 0), ("drums", 5)):
                for _ in range(tabs):
                    db.send("KEY Tab")
                db.send("MUSIC PLAY SONG")
                last_order = -1
                while True:
                    bmp = frames / ("f%05d.bmp" % n)
                    before = music(db)
                    db.send("UISNAP %s" % bmp)
                    if not wait_file(bmp, 5.0):
                        break
                    after = music(db)
                    if before.get("state") == "stopped" or after.get("state") == "stopped":
                        bmp.unlink()
                        break
                    # The row the picture shows: the one heard as it was asked
                    # for, unless the song moved on while it was taken.
                    at = before if before.get("row") == after.get("row") else after
                    if "row" in at and "order" in at:
                        order, row = int(at["order"], 16), int(at["row"], 16)
                        if order < last_order:
                            bmp.unlink()
                            break   # the song looped round
                        last_order = order
                        key = (order, row)
                        if key not in seen[view]:
                            img = Image.open(bmp)
                            w, h = img.size
                            img.crop((int(crop[0] * w), int(crop[1] * h), int(crop[2] * w), int(crop[3] * h))).save(
                                frames / ("%s_r%03d_%02d.png" % (view, order, row)))
                            seen[view][key] = True
                    bmp.unlink()
                    n += 1
                db.send("MUSIC STOP")
                time.sleep(0.5)
            db.send("MUSIC BPM %d" % bpm)
        if not seen["tune"]:
            print("no pictures of the page")
            return 1
        print("pictured %d rows of the tune and %d of the drums from %d snapshots" %
              (len(seen["tune"]), len(seen["drums"]), n))
        # One picture a row at the real tempo; a row missed keeps the one before.
        # The page shows the tune's channels, and in the middle patterns the
        # drums' for their second half (James: "It should show the drums too,
        # maybe switching back and forth").
        row_s = speed * 2.5 / bpm
        last = max(seen["tune"])
        listing = work / "page.txt"
        lines = []
        prev = {"tune": min(seen["tune"]), "drums": min(seen["drums"]) if seen["drums"] else None}
        for order in range(0, last[0] + 1):
            for row in range(64):
                if (order, row) > last:
                    break
                for view in ("tune", "drums"):
                    if (order, row) in seen[view]:
                        prev[view] = (order, row)
                view = "drums" if seen["drums"] and 0 < order < last[0] and row >= 32 else "tune"
                lines.append("file '%s'\nduration %.6f\n" % (frames / ("%s_r%03d_%02d.png" % ((view,) + prev[view])), row_s))
        lines.append(lines[-1].split("\n")[0] + "\n")
        listing.write_text("".join(lines))
        page = work / "page.mp4"
        subprocess.run([ffmpeg, "-nostdin", "-loglevel", "error", "-y", "-f", "concat", "-safe", "0", "-i", str(listing),
                        "-vf", "fps=30,scale=1080:960:force_original_aspect_ratio=decrease:flags=lanczos,"
                               "pad=1080:960:(ow-iw)/2:(oh-ih)/2:color=0x0b1a0b",
                        "-pix_fmt", "yuv420p", "-c:v", "libx264", "-crf", "20", str(page)], check=True)
        # The render's sound starts with its pre-roll; the page starts at row 00.
        # Line them up by the render's first sound.
        probe = subprocess.run([ffmpeg, "-nostdin", "-i", str(players), "-af",
                                "silencedetect=n=-45dB:d=0.02", "-f", "null", "-"], capture_output=True, text=True).stderr
        m = re.search(r"silence_end: ([\d.]+)", probe)
        lead = float(m.group(1)) if m and float(m.group(1)) < 1.0 else 0.0
        final = out / "tracker-at-work.mp4"
        subprocess.run([ffmpeg, "-nostdin", "-loglevel", "error", "-y", "-i", str(page),
                        "-i", str(players), "-filter_complex",
                        "[0:v]tpad=start_duration=%.3f:start_mode=clone:stop_duration=5:stop_mode=clone[p];"
                        "[p][1:v]vstack=2,format=yuv420p[v]" % lead,
                        "-map", "[v]", "-map", "1:a", "-shortest", "-c:v", "libx264", "-crf", "23", "-preset", "slow",
                        "-c:a", "aac", "-b:a", "160k", "-movflags", "+faststart", str(final)], check=True)
        write_timing(out, players, ffmpeg, db_song, bpm, speed, row_s, args.players, lead=lead)
        print("wrote %s (page lead %.3f s)" % (final, lead))
        return 0
    finally:
        shutil.rmtree(work, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main())
