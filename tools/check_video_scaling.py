"""SCALING: a picture drawn bigger than its own size is smooth, unless the cue
asks for hard pixels.

Every layer texture used to be drawn with SDL's nearest scale mode, so a
640x360 clip on a 1080p output showed 3x3 blocks. Now a cue is scaled smoothly
(linear) and SCALING HARD (Cue::hardPixels) keeps square pixels for pixel art.

On a hidden 1920x1080 output (DECKBOY_HIDE_WINDOWS), each on one paused frame:
  1. a 640x360 clip: SMOOTH must not be blocky, HARD must be (3x3 blocks);
  2. a 320x180 still (pixel art): the same, 6x6 blocks;
  3. a 1920x1080 clip at its own size: SMOOTH and HARD must be the same
     picture -- native size is never softened;
  4. one-pixel stripes at 1920x1080 in the formats a card can't take as they
     are (4:4:4, ProRes 4:2:2, 10-bit 4:2:0): black and white from the left edge to
     the right. The converter's fast mode slid half a pixel along each line and
     turned the middle grey.
Blockiness = the mean jump between neighbours across a block edge over the
mean jump inside a block: about 1 when smooth, very large when blocky.

    py -3 tools/check_video_scaling.py [--exe build/windows/Release/Deckboy.exe] [--keep DIR]
"""
import argparse
import os
import shutil
import subprocess
import sys
import tempfile
import time

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import deckboy_testroot  # noqa: E402
from check_loop_seam import send  # noqa: E402

failures = 0


def check(ok, name, detail=""):
    global failures
    if not ok:
        failures += 1
    print(("ok    " if ok else "FAIL  ") + name + ("" if ok else "   " + str(detail)[:300]), flush=True)


def luma(path):
    raw = subprocess.run(["ffmpeg", "-v", "error", "-i", path, "-frames:v", "1", "-f", "rawvideo", "-pix_fmt", "gray",
                          "-"], capture_output=True, check=True).stdout
    probe = subprocess.run(["ffprobe", "-v", "error", "-show_entries", "stream=width,height", "-of", "csv=p=0", path],
                           capture_output=True, text=True, check=True).stdout.strip().split(",")
    w, h = int(probe[0]), int(probe[1])
    return np.frombuffer(raw, np.uint8)[: w * h].reshape(h, w).astype(np.float64)


def blockiness(img, block):
    """Mean |jump| across block edges over mean |jump| inside blocks (columns)."""
    d = np.abs(np.diff(img, axis=1))          # d[:, x] = |p(x+1) - p(x)|
    cols = np.arange(d.shape[1])
    edge = d[:, (cols % block) == block - 1].mean()
    inside = d[:, (cols % block) != block - 1].mean()
    return edge / max(inside, 1e-3)


def snap(port, path):
    if os.path.exists(path):
        os.remove(path)
    send(port, "OUTSNAP %s 1" % path)
    for _ in range(60):
        if os.path.exists(path) and os.path.getsize(path) > 0:
            break
        time.sleep(0.1)
    time.sleep(0.4)
    return path


def run_case(exe, port, base, keep, media, label, block):
    # A fresh root a case: the show autosaves, and a second case in the same
    # root reopened the first one's cue (set to hard) as cue 1.
    root = os.path.join(base, "root-" + label)
    os.makedirs(os.path.join(root, "data"), exist_ok=True)
    deckboy_testroot.populate(root)
    env = dict(os.environ, DECKBOY_ROOT=root, DECKBOY_COMPANION_PORT=str(port), DECKBOY_HIDE_WINDOWS="1",
               SDL_AUDIO_DRIVER="dummy")
    log = open(os.path.join(root, "log-%s.txt" % label), "w")
    proc = subprocess.Popen([exe, "--allow-multi-instance", "--import", media], env=env, cwd=os.path.dirname(exe),
                            stdout=log, stderr=subprocess.STDOUT)
    try:
        for _ in range(150):
            try:
                send(port, "HELP", timeout=1.0)
                break
            except OSError:
                time.sleep(0.4)
        send(port, "MASTERVOL 0")
        send(port, "SELECT 1")
        first = send(port, "SCALING STATUS")
        check("scaling=smooth" in first, "%s: a new cue is smooth" % label, first)
        send(port, "VIDEO 1920x1080")
        send(port, "OUTPUT ON")
        send(port, "TAKE")
        time.sleep(2.5)
        send(port, "PAUSE")
        time.sleep(1.0)
        smooth = snap(port, os.path.join(keep, "%s-smooth.bmp" % label))
        check(send(port, "SCALING HARD").startswith("OK"), "%s: SCALING HARD is accepted" % label)
        time.sleep(1.0)
        hard = snap(port, os.path.join(keep, "%s-hard.bmp" % label))
        check("scaling=hard" in send(port, "SCALING STATUS"), "%s: and the cue says hard" % label)
        check("ERR" in send(port, "SCALING SIDEWAYS"), "%s: an unknown word is refused" % label)
        return luma(smooth), luma(hard)
    finally:
        try:
            send(port, "QUIT", timeout=2.0)
        except OSError:
            pass
        try:
            proc.wait(timeout=15)
        except subprocess.TimeoutExpired:
            proc.kill()
        log.close()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--exe", default=os.path.join(HERE, "..", "build", "windows", "Release", "Deckboy.exe"))
    ap.add_argument("--port", type=int, default=5641)
    ap.add_argument("--keep", default="")
    args = ap.parse_args()
    exe = os.path.abspath(args.exe)
    root = tempfile.mkdtemp(prefix="deckboy-scaling-")
    keep = os.path.abspath(args.keep) if args.keep else os.path.join(root, "pictures")
    os.makedirs(keep, exist_ok=True)
    os.makedirs(os.path.join(root, "data"), exist_ok=True)
    deckboy_testroot.populate(root)
    clip360 = os.path.join(root, "clip360.mp4")
    clip1080 = os.path.join(root, "clip1080.mp4")
    art = os.path.join(root, "pixelart.png")
    for path, size in ((clip360, "640x360"), (clip1080, "1920x1080")):
        subprocess.run(["ffmpeg", "-v", "error", "-y", "-f", "lavfi", "-i",
                        "testsrc2=size=%s:rate=30:duration=6" % size, "-c:v", "libx264", "-crf", "16",
                        "-pix_fmt", "yuv420p", path], check=True)
    subprocess.run(["ffmpeg", "-v", "error", "-y", "-f", "lavfi", "-i", "testsrc=size=320x180:rate=1",
                    "-frames:v", "1", "-update", "1", art], check=True)

    s, h = run_case(exe, args.port, root, keep, clip360, "clip360", 3)
    bs, bh = blockiness(s, 3), blockiness(h, 3)
    print("      640x360 on 1080p: blockiness smooth %.2f, hard %.2f" % (bs, bh))
    check(bs < 1.6, "640x360 clip, smooth: no 3x3 blocks", bs)
    check(bh > 5.0, "640x360 clip, hard pixels: 3x3 blocks", bh)

    s, h = run_case(exe, args.port, root, keep, art, "pixelart", 6)
    bs, bh = blockiness(s, 6), blockiness(h, 6)
    print("      320x180 still on 1080p: blockiness smooth %.2f, hard %.2f" % (bs, bh))
    check(bs < 1.6, "320x180 still, smooth: no 6x6 blocks", bs)
    check(bh > 5.0, "320x180 still, hard pixels: square 6x6 pixels", bh)

    s, h = run_case(exe, args.port, root, keep, clip1080, "clip1080", 3)
    diff = float(np.abs(s - h).mean())
    print("      1920x1080 at its own size: smooth and hard differ by %.3f levels on average" % diff)
    check(diff < 0.5, "a clip at its own size is the same picture smooth or hard (never softened)", diff)

    stripes = "nullsrc=size=1920x1080:rate=30:duration=4,format=gray,geq=lum='255*mod(X,2)'"
    for label, fmt, codec in (("stripes444", "yuv444p", ["-c:v", "libx264", "-qp", "0", "-preset", "ultrafast"]),
                              ("stripes422", "yuv422p10le", ["-c:v", "prores_ks", "-profile:v", "3", "-q:v", "1"]),
                              ("stripes10", "yuv420p10le", ["-c:v", "ffv1"])):
        clip = os.path.join(root, label + (".mov" if "prores_ks" in codec else ".mkv"))
        subprocess.run(["ffmpeg", "-v", "error", "-y", "-f", "lavfi", "-i", stripes, "-vf",
                        "scale=out_color_matrix=bt709:out_range=tv,format=" + fmt] + codec +
                       ["-color_primaries", "bt709", "-color_trc", "bt709", "-colorspace", "bt709",
                        "-color_range", "tv", clip], check=True)
        s, _ = run_case(exe, args.port, root, keep, clip, label, 3)
        # The jump between neighbours, a quarter of the width at a time.
        jumps = np.abs(np.diff(s[400:680], axis=1))[:, :1916].reshape(280, 4, 479).mean(axis=(0, 2))
        print("      %s: black to white, left to right: %s" % (label, " ".join("%.0f" % j for j in jumps)))
        check(jumps.min() > 230, "%s at its own size keeps one-pixel detail across the whole width" % fmt,
              ["%.0f" % j for j in jumps])

    shutil.rmtree(root, ignore_errors=True)
    print("%s: %d failure(s)" % ("PASS" if failures == 0 else "FAIL", failures))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
