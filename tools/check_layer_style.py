"""LAYER STYLES: what a picture wears, read back from the output.

James 2026-12-04 ("the photoshop basics. And for video cues as well"). In a
running desk, a checkerboard at half size in the middle of a black 1280x720
output (its top-left square is white), each style alone:
  - BORDER: a pixel just outside the picture's left edge turns white;
  - CORNERS: the picture's very corner is cut away (black);
  - SHADOW (coloured white): a pixel past the bottom-right corner, where it
    falls, lights up;
  - OVERLAY (blue): a white square turns blue;
  - GRADIENT (red to cyan, left to right): its two ends differ;
  - with every style off, the plain picture again;
  - STYLE refuses an unknown style, a setting out of range and a bad colour.

    py -3 tools/check_layer_style.py --exe build/windows/Release/Deckboy.exe
"""
import argparse
import shutil
import struct
import subprocess
import sys
import tempfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
from example_show_runtime import Runtime  # noqa: E402

fails = []


def note(name, ok, info=""):
    print("  %-66s %s" % (name, "ok" if ok else "FAIL  " + str(info)), flush=True)
    if not ok:
        fails.append(name)


def ask(db, command):
    try:
        return db.send(command)
    except RuntimeError as e:
        return str(e).split(" => ", 1)[-1]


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


def frame(db, work, name):
    path = db.snapshot(work / (name + ".bmp"), output=True)
    width, height, pixel = read_bmp(path)
    sx, sy = width / 1280.0, height / 720.0
    return lambda x, y: pixel(int(x * sx), int(y * sy))


def styled(db, work, name, commands):
    ask(db, "STYLE CLEAR")
    for c in commands:
        reply = ask(db, c)
        if not reply.startswith("OK"):
            note("%s: %s" % (name, c), False, reply)
    time.sleep(0.5)
    return frame(db, work, name)


def run(exe, work, show):
    with Runtime(exe, work / "run", show) as db:
        for c in ("VIDEO 1280x720", "PATTERN ADD checkerboard", "SCALE 0.5", "TAKE", "OUTPUT SELECT 1", "OUTPUT ON"):
            db.send(c)
        time.sleep(1.5)
        # The picture: 640x360 at (320,180).
        plain = styled(db, work, "plain", [])
        note("no style: outside the picture is black", sum(plain(314, 360)) < 30, plain(314, 360))
        note("no style: the top-left corner is the white square", min(plain(322, 182)) > 200, plain(322, 182))

        p = styled(db, work, "border", ["STYLE border ON", "STYLE border size 3"])
        note("BORDER: just outside the left edge is white", min(p(314, 360)) > 200, p(314, 360))

        p = styled(db, work, "corners", ["STYLE corners ON", "STYLE corners radius 20"])
        note("CORNERS: the very corner is cut away", sum(p(322, 182)) < 60, p(322, 182))
        note("CORNERS: the middle of the top edge is still there", min(p(640, 182)) > 200 or max(p(640, 182)) < 60, p(640, 182))

        p = styled(db, work, "shadow", ["STYLE shadow ON", "STYLE COLOUR shadow #ffffff", "STYLE shadow distance 8",
                                        "STYLE shadow softness 1", "STYLE shadow darkness 100"])
        note("SHADOW: past the bottom-right corner it is lit", sum(p(970, 550)) > 300, p(970, 550))
        note("SHADOW: the opposite corner is not", sum(p(312, 172)) < 30, p(312, 172))

        p = styled(db, work, "overlay", ["STYLE overlay ON", "STYLE COLOUR overlay #2060ff", "STYLE overlay strength 50"])
        r, g, b = p(330, 190)
        note("OVERLAY: a white square turns blue", b > r + 40, (r, g, b))

        p = styled(db, work, "gradient", ["STYLE gradient ON", "STYLE COLOUR gradient-from #ff0000", "STYLE COLOUR gradient-to #00ffff",
                                          "STYLE gradient angle 0", "STYLE gradient strength 80"])
        left, right = p(330, 190), p(950, 190)
        note("GRADIENT: red at the left, cyan at the right", left[0] > left[2] + 40 and right[2] > right[0] + 40, (left, right))

        p = styled(db, work, "none", [])
        note("all off: the plain picture again", p(322, 182) == plain(322, 182) and p(314, 360) == plain(314, 360))

        note("STYLE refuses an unknown style", ask(db, "STYLE sparkle ON").startswith("ERR"))
        note("STYLE refuses a setting out of range", ask(db, "STYLE border size 90").startswith("ERR"))
        note("STYLE refuses a bad colour", ask(db, "STYLE COLOUR border red").startswith("ERR"))
        ask(db, "STYLE border ON")
        note("STYLE STATUS says what is on", "border=1" in ask(db, "STYLE STATUS"))

        # A VIDEO cue, which can take the zero-copy GPU decode path.
        clip = work / "bars.mp4"
        subprocess.run(["ffmpeg", "-y", "-v", "error", "-f", "lavfi", "-i", "testsrc2=s=1280x720:r=25:d=20",
                        "-c:v", "libx264", "-pix_fmt", "yuv420p", str(clip)], check=True)
        listing = work / "drop.txt"
        listing.write_text(str(clip) + "\n", encoding="utf-8")
        ask(db, "STYLE CLEAR")
        db.send("DROPTEST " + str(listing))
        time.sleep(2.0)
        for c in ("SELECT 2", "SCALE 0.5", "TAKE"):
            db.send(c)
        time.sleep(1.5)
        before = frame(db, work, "video_plain")
        ask(db, "STYLE border ON")
        ask(db, "STYLE border size 3")
        ask(db, "STYLE corners ON")
        ask(db, "STYLE corners radius 20")
        time.sleep(0.8)
        p = frame(db, work, "video_styled")
        note("VIDEO: plain, outside the picture is black", sum(before(314, 360)) < 30, before(314, 360))
        note("VIDEO: BORDER shows just outside its left edge", min(p(314, 360)) > 200, p(314, 360))
        note("VIDEO: CORNERS cut its corner to the border", min(p(322, 182)) > 200 or sum(p(322, 182)) < 60, p(322, 182))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--exe", default=str(ROOT / "build/windows/Release/Deckboy.exe"))
    args = ap.parse_args()
    work = Path(tempfile.mkdtemp(prefix="deckboy-layer-style-"))
    try:
        show = work / "show" / "empty.deckboy"
        show.parent.mkdir(parents=True)
        show.write_text("", encoding="utf-8")
        run(args.exe, work, show)
    finally:
        shutil.rmtree(work, ignore_errors=True)
    print("layer styles: %s" % ("all pass" if not fails else "%d FAILED" % len(fails)))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
