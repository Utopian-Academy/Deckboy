"""LIVE UPSCALE: does the graphics card's own upscaler change the picture?

1. `--live-upscale-check`: every graphics card in the machine scales a test
   picture 3x with its upscaler off and on. A card whose upscaler works must
   give a different picture; the report says which cards have one and why the
   others do not. With --keep the pictures are kept (adapterN-off/on.ppm).
2. In the app: a 640x360 clip on a 1920x1080 output. LIVEUPSCALE ON, then
   STATUS: where the desk's own card has a working upscaler the output must be
   upscaling (state=upscaling, factor 3) and its picture must change; where it
   has none, the state must say why (no_upscaler) and the picture must be the
   same as with the row off.
3. Where the desk's card does not upscale, the draw path once more with
   DECKBOY_LIVE_UPSCALE_ASSUME=1 (the card's processor scales, no upscaler):
   the state, the 3x size, and the picture in the same place. This proves the
   plumbing, not the upscaler.

No window covers the desktop (DECKBOY_HIDE_WINDOWS) and the volume is 0.

    py -3 tools/check_live_upscale.py [--exe build/windows/Release/Deckboy.exe] [--keep DIR]
"""
import argparse
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import deckboy_testroot  # noqa: E402
from check_loop_seam import send  # noqa: E402

failures = 0


def check(ok, name, detail=""):
    global failures
    if not ok:
        failures += 1
    print(("ok    " if ok else "FAIL  ") + name + ("" if ok else "   " + str(detail)[:400]), flush=True)


def field(status, name, default=""):
    m = re.search(r"\b%s=(\S+)" % re.escape(name), status)
    return m.group(1) if m else default


def read_ppm(path):
    with open(path, "rb") as f:
        data = f.read()
    parts = data.split(maxsplit=3)
    w, h = int(parts[1]), int(parts[2])
    start = data.index(b"255", len(parts[0]) + len(parts[1]) + len(parts[2])) + 4   # one byte after "255"
    return w, h, data[start: start + w * h * 3]


def detail(path):
    """Mean |Laplacian| of the luma over every pixel: how much fine detail the
    picture has. (Every pixel: a picture scaled up 3x by copying pixels is flat
    inside each 3x3 block, so a sample on a 3-pixel grid reads zero.)"""
    w, h, rgb = read_ppm(path)
    try:
        import numpy as np
        a = np.frombuffer(rgb, np.uint8).reshape(h, w, 3).astype(np.float64)
        y = a @ np.array([0.2126, 0.7152, 0.0722])
        lap = np.abs(4 * y[1:-1, 1:-1] - y[1:-1, :-2] - y[1:-1, 2:] - y[:-2, 1:-1] - y[2:, 1:-1])
        return float(lap.mean())
    except ImportError:
        luma = [0.2126 * rgb[i * 3] + 0.7152 * rgb[i * 3 + 1] + 0.0722 * rgb[i * 3 + 2] for i in range(w * h)]
        total = 0.0
        for yy in range(1, h - 1):
            row = yy * w
            for x in range(1, w - 1):
                c = luma[row + x]
                total += abs(4 * c - luma[row + x - 1] - luma[row + x + 1] - luma[row - w + x] - luma[row + w + x])
        return total / ((w - 2) * (h - 2))


def outsnap(port, path, timeout=10.0):
    if os.path.exists(path):
        os.remove(path)
    send(port, "OUTSNAP %s 1" % path)
    end = time.time() + timeout
    while time.time() < end:
        if os.path.exists(path) and os.path.getsize(path) > 0:
            time.sleep(0.3)   # written in one go, but give it a moment
            return path
        time.sleep(0.1)
    return None


def to_ppm(src, dst):
    subprocess.run(["ffmpeg", "-v", "error", "-y", "-i", src, "-frames:v", "1", "-pix_fmt", "rgb24", dst],
                   check=True)
    return dst


def card_check(exe, outdir):
    run = subprocess.run([exe, "--live-upscale-check", outdir], capture_output=True, text=True, timeout=120,
                         cwd=os.path.dirname(exe))
    print(run.stdout.rstrip())
    cards = re.findall(r"card \d+: (.*)\n  engine: (.*)\n  accepted: (\w+)  works: (\w+)  difference: ([\d.]+)",
                       run.stdout)
    check(len(cards) > 0, "--live-upscale-check reports at least one graphics card", run.stdout + run.stderr)
    working = [c for c in cards if c[3] == "yes"]
    for name, engine, accepted, works, diff in cards:
        if works == "yes":
            check(float(diff) > 0.05, "%s: its upscaler changes the test picture" % name, diff)
        else:
            check("why not:" in run.stdout, "%s: the report says why it does not upscale" % name)
    check((run.returncode == 0) == bool(working), "the exit code says whether any card upscales", run.returncode)
    return cards


def make_clip(path):
    # Video-like, soft and detailed: a scaled-down photo-like test source.
    subprocess.run(["ffmpeg", "-v", "error", "-y", "-f", "lavfi", "-i",
                    "testsrc2=size=1280x720:rate=30:duration=6,gblur=sigma=0.8,scale=640:360:flags=area",
                    "-c:v", "libx264", "-preset", "veryfast", "-crf", "18", "-pix_fmt", "yuv420p", path],
                   check=True)


def small(path, w=640, h=360):
    """The picture at the clip's own size (area average), as numpy luma."""
    import numpy as np
    pw, ph, rgb = read_ppm(path)
    a = np.frombuffer(rgb, np.uint8).reshape(ph, pw, 3).astype(np.float64) @ np.array([0.2126, 0.7152, 0.0722])
    return a.reshape(h, ph // h, w, pw // w).mean(axis=(1, 3))


def app_run(exe, port, root, clip, keep, label, extra_env):
    """One app session: the row off, then on. Returns (status, off.ppm, on.ppm)."""
    env = dict(os.environ, DECKBOY_ROOT=root, DECKBOY_COMPANION_PORT=str(port), DECKBOY_HIDE_WINDOWS="1",
               **extra_env)
    log = open(os.path.join(root, "log-%s.txt" % label), "w")
    proc = subprocess.Popen([exe, "--import", clip], env=env, cwd=os.path.dirname(exe), stdout=log,
                            stderr=subprocess.STDOUT)
    status, off_ppm, on_ppm = "", None, None
    try:
        for _ in range(120):
            try:
                send(port, "HELP", timeout=1.0)
                break
            except OSError:
                time.sleep(0.5)
        send(port, "MASTERVOL 0")
        send(port, "SELECT 1")
        first = send(port, "LIVEUPSCALE STATUS")
        check("live_upscale=off" in first, "%s: a new cue has live upscale off" % label, first)
        check("ERR" in send(port, "LIVEUPSCALE SIDEWAYS"), "%s: an unknown word is refused" % label)
        send(port, "VIDEO 1920x1080")
        send(port, "OUTPUT ON")
        send(port, "LOOP ON")
        send(port, "TAKE")
        time.sleep(3.0)
        check(send(port, "LIVEUPSCALE ON").startswith("OK"), "%s: LIVEUPSCALE ON is accepted" % label)
        # PLAYING, so new frames are upscaled and timed on the card (a paused
        # frame is drawn from the cache and never timed again).
        send(port, "PLAY")
        time.sleep(2.5)
        playing = send(port, "LIVEUPSCALE STATUS")
        print("      playing: " + playing.strip())
        if field(playing, "state") == "upscaling":
            gpu_ms = float(field(playing, "gpu_ms", "0"))
            frame_ms = float(field(playing, "frame_ms", "0"))
            check(gpu_ms > 0.0, "%s: the upscale's cost on the card is measured while it plays (%.2f ms)" %
                  (label, gpu_ms), playing)
            check(0.0 < gpu_ms < frame_ms * 0.5, "%s: and it is within the budget, half of a %.1f ms frame" %
                  (label, frame_ms), playing)
        send(port, "PAUSE")
        time.sleep(1.0)
        status = send(port, "LIVEUPSCALE STATUS")
        print("      " + status.strip())
        on_png = outsnap(port, os.path.join(keep, "app-%s-on.bmp" % label))
        check(on_png is not None, "%s: OUTSNAP with the row on" % label)
        # The same paused frame with the row off, to compare like with like.
        check(send(port, "LIVEUPSCALE OFF").startswith("OK"), "%s: LIVEUPSCALE OFF is accepted" % label)
        time.sleep(1.0)
        off_png = outsnap(port, os.path.join(keep, "app-%s-off.bmp" % label))
        check(off_png is not None, "%s: OUTSNAP with the row off" % label)
        if off_png and on_png:
            off_ppm = to_ppm(off_png, os.path.join(root, "%s-off.ppm" % label))
            on_ppm = to_ppm(on_png, os.path.join(root, "%s-on.ppm" % label))
        check("live_upscale=off" in send(port, "LIVEUPSCALE STATUS"), "%s: and the row is off again" % label)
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
    return status, off_ppm, on_ppm


def slow_run(exe, port, root, clip):
    """A card that cannot keep up (DECKBOY_LIVE_UPSCALE_SLOW=1): the output
    drops the upscaler once and leaves it off, through the clip's loops, until
    the cue is taken again or the row is switched off and on."""
    env = dict(os.environ, DECKBOY_ROOT=root, DECKBOY_COMPANION_PORT=str(port), DECKBOY_HIDE_WINDOWS="1",
               DECKBOY_LIVE_UPSCALE_ASSUME="1", DECKBOY_LIVE_UPSCALE_SLOW="1")
    path = os.path.join(root, "log-slow.txt")
    log = open(path, "w")
    proc = subprocess.Popen([exe, "--import", clip], env=env, cwd=os.path.dirname(exe), stdout=log,
                            stderr=subprocess.STDOUT)

    def drops():
        with open(path, encoding="utf-8", errors="replace") as text:
            return text.read().count("off on this output until the next take")

    def dropped(count, seconds=10.0):
        end = time.time() + seconds
        while time.time() < end:
            if drops() == count and field(send(port, "LIVEUPSCALE STATUS"), "state") == "too_slow":
                return True
            time.sleep(0.5)
        return False

    try:
        for _ in range(120):
            try:
                send(port, "HELP", timeout=1.0)
                break
            except OSError:
                time.sleep(0.5)
        for line in ("MASTERVOL 0", "SELECT 1", "VIDEO 1920x1080", "OUTPUT ON", "LOOP ON", "LIVEUPSCALE ON", "TAKE"):
            send(port, line)
        check(dropped(1), "slow: the output drops the upscaler and says too_slow", send(port, "LIVEUPSCALE STATUS"))
        time.sleep(35.0)   # it used to come back by itself after 30 s; the clip loops every 6
        check(drops() == 1 and field(send(port, "LIVEUPSCALE STATUS"), "state") == "too_slow",
              "slow: 35 s on, it has not come back by itself", (drops(), send(port, "LIVEUPSCALE STATUS")))
        send(port, "TAKE")
        check(dropped(2), "slow: the next take measures again", drops())
        send(port, "LIVEUPSCALE OFF")
        send(port, "LIVEUPSCALE ON")
        check(dropped(3), "slow: and so does switching the row off and on", drops())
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
    ap.add_argument("--port", type=int, default=5627)
    ap.add_argument("--keep", default="", help="keep the pictures in this folder")
    args = ap.parse_args()
    exe = os.path.abspath(args.exe)
    root = tempfile.mkdtemp(prefix="deckboy-live-upscale-")
    keep = os.path.abspath(args.keep) if args.keep else os.path.join(root, "pictures")
    os.makedirs(keep, exist_ok=True)

    print("-- every graphics card")
    card_check(exe, keep)

    print("-- in the app")
    os.makedirs(os.path.join(root, "data"), exist_ok=True)
    deckboy_testroot.populate(root)
    clip = os.path.join(root, "clip360.mp4")
    make_clip(clip)
    status, off_ppm, on_ppm = app_run(exe, args.port, root, clip, keep, "real", {})
    works = field(status, "works") == "1"
    state = field(status, "state")
    if works:
        check(state == "upscaling", "the desk's card upscales, so the output is upscaling", status)
        check(abs(float(field(status, "factor", "0")) - 3.0) < 0.05, "by 3x (640x360 on 1920x1080)", status)
    else:
        check(state == "no_upscaler", "the desk's card does not upscale, and the state says so", status)
    if off_ppm and on_ppm:
        d_off, d_on = detail(off_ppm), detail(on_ppm)
        print("      detail: row off %.3f, row on %.3f" % (d_off, d_on))
        if works:
            check(abs(d_on - d_off) > d_off * 0.05, "the upscaled output is a different picture", (d_off, d_on))
        else:
            check(abs(d_on - d_off) < max(0.02, d_off * 0.02), "without an upscaler the output is unchanged",
                  (d_off, d_on))

    if not works:
        # THE DRAW PATH, on a desk card that does not upscale: the card's
        # processor scales (no upscaler), so this proves the plumbing -- the
        # state, the size, the placement -- and not the upscaler itself.
        print("-- the draw path, with the card assumed to upscale (DECKBOY_LIVE_UPSCALE_ASSUME=1)")
        status, off_ppm, on_ppm = app_run(exe, args.port, root, clip, keep, "assumed",
                                          {"DECKBOY_LIVE_UPSCALE_ASSUME": "1"})
        check(field(status, "state") == "upscaling", "assumed: the output takes the upscale path", status)
        check(abs(float(field(status, "factor", "0")) - 3.0) < 0.05, "assumed: at 3x", status)
        if off_ppm and on_ppm:
            d_off, d_on = detail(off_ppm), detail(on_ppm)
            print("      detail: row off %.3f, row on %.3f" % (d_off, d_on))
            check(abs(d_on - d_off) > d_off * 0.05, "assumed: the output is drawn from the processor's picture",
                  (d_off, d_on))
            try:
                import numpy as np
                diff = float(np.abs(small(off_ppm) - small(on_ppm)).mean())
                print("      at the clip's own size the two differ by %.2f levels on average" % diff)
                check(diff < 4.0, "assumed: the picture is in the same place and the same size", diff)
            except ImportError:
                print("      (numpy missing: placement not compared)")
    if status and field(status, "state") == "upscaling":
        print("-- a card that cannot keep up (DECKBOY_LIVE_UPSCALE_SLOW=1)")
        slow_run(exe, args.port, root, clip)
    shutil.rmtree(root, ignore_errors=True)   # --keep's folder is outside it
    print("%s: %d failure(s)" % ("PASS" if failures == 0 else "FAIL", failures))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
