#!/usr/bin/env python3
"""An HDR10 clip with an effect on is still an HDR10 clip.

Until 2026-12-31 an effect on an HDR clip was worked out on an 8-bit SDR copy of
it: 4,000 nits left as 159, and a ramp of 360 shades as 134 (Diver, on an RTX
4070; the clip and what is asked of it here follow Diver's gate). This plays a
clip with a grey ladder from 0.5 to 4,000 nits over a ramp of 401 ten-bit codes
on a real output, windows hidden, and reads what is sent to the screen (OUTSNAP
to .f32, scRGB: 1.0 = 80 nits):

  - with no effect, with a blur, and with the blur taken off again, every patch
    is at its own luminance within 3% and the ramp keeps its shades
  - the blur is really there: the edge between two patches is soft
  - the log says the effects ran in half floats, and never in 8 bits, not even
    while their shaders were still being made
  - so they do with an effect only the processor draws, and with one of those
    between two of the card's
  - a portal, a shatter, clouds, ghastly, a matte and a dissolve out of the clip
    still show its 4,000 nits while it leaves, also with an effect on it
  - on an SDR output the same clip and blur end at SDR white and keep the order
    of the highlights

Windows (Direct3D 11), and a Mac or Linux on SDL's GPU renderer (Metal, Vulkan),
where the picture comes from memory and an SDR output has SDR pixels to start with.

  python tools/check_hdr_effects.py --exe build/Release/Deckboy.exe
  ... --card   the clip's pictures on the card, as a hardware decoder leaves them
               (Windows; decoded on the processor and put there: bridgeForTest)
"""
import argparse
import os
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import check_hdr_sources as c  # noqa: E402
from deckboy_testroot import populate  # noqa: E402

NITS = (0.5, 10, 50, 100, 203, 400, 1000, 4000)
failures = []


def expect(ok, label):
    print(("  ok    " if ok else "  FAIL  ") + label, flush=True)
    if not ok:
        failures.append(label)
    return ok


def make_clip(ffmpeg, path, flat=None):
    """The ladder and the ramp, or one even grey of `flat` nits."""
    w, h = c.W, c.H
    y = np.empty((h, w), "<u2")
    for i, nits in enumerate(NITS):
        y[:h // 2, i * w // 8:(i + 1) * w // 8] = c.ycbcr10([float(c.pq_encode(nits))] * 3)[0]
    y[h // 2:] = np.rint(np.linspace(400, 800, w)).astype("<u2")
    if flat is not None:
        y[:] = c.ycbcr10([float(c.pq_encode(flat))] * 3)[0]
    grey = np.full((h // 2, w // 2), 512, "<u2").tobytes()
    tags = ["-color_primaries", "bt2020", "-color_trc", "smpte2084", "-colorspace", "bt2020nc", "-color_range", "tv"]
    subprocess.run([ffmpeg, "-v", "error", "-y", "-f", "rawvideo", "-pix_fmt", "yuv420p10le", "-s", f"{w}x{h}", "-r", "25",
                    *tags, "-i", "pipe:0", "-c:v", "libx265", "-preset", "ultrafast", "-x265-params",
                    "qp=2:log-level=error:colorprim=bt2020:transfer=smpte2084:colormatrix=bt2020nc:range=limited",
                    "-pix_fmt", "yuv420p10le", *tags, "-tag:v", "hvc1", str(path)],
                   input=(y.tobytes() + grey + grey) * 250, check=True)


def patches(nits):
    h, w, _ = nits.shape
    return [np.median(nits[h // 4 - 8:h // 4 + 8, int((i + 0.5) * w / 8) - 8:int((i + 0.5) * w / 8) + 8], axis=(0, 1))
            for i in range(8)]


def ramp(nits):
    h, w, _ = nits.shape
    xs = np.rint(np.linspace(0.03 * w, 0.97 * w, 360)).astype(int)
    y = int(h * 0.75)
    return np.median(nits[y - 2:y + 3, xs, :], axis=(0, 2))


def edge(nits):
    """How much of the step from the first white patch to the next is taken within a few pixels of it."""
    h, w, _ = nits.shape
    row = nits[h // 4 - 8:h // 4 + 8, :, 1].mean(axis=0)
    x = 7 * w // 8
    return float(row[x + 3] - row[x - 4])


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--exe", default=str(ROOT / "build/windows/Release/Deckboy.exe"))
    ap.add_argument("--keep", action="store_true")
    ap.add_argument("--card", action="store_true")
    args = ap.parse_args()
    windows = sys.platform == "win32"
    ffmpeg = os.environ.get("DECKBOY_FFMPEG") or shutil.which("ffmpeg")
    work = Path(tempfile.mkdtemp(prefix="hdr-effects-"))
    clip = work / "ladder.mov"
    make_clip(ffmpeg, clip)
    grey = work / "grey.mov"
    make_clip(ffmpeg, grey, 20)
    root = work / "root"
    populate(str(root))
    show = root / "data/default.deckboy"
    show.write_text("update_check\t0\nui_sounds\t0\n", encoding="utf-8")
    port = c.free_port()
    env = dict(os.environ, DECKBOY_ROOT=str(root), DECKBOY_STATE_DIR=str(work / "state"), DECKBOY_PROJECT=str(show),
               DECKBOY_COMPANION_PORT=str(port), DECKBOY_OUTPUT_RENDERER="direct3d11" if windows else "gpu",
               SDL_AUDIO_DRIVER="dummy")
    env.pop("DECKBOY_EGRESS_READBACK", None)
    log_path = work / "app.log"
    if windows:
        env["DECKBOY_HIDE_WINDOWS"] = "1"
    if args.card:
        env["DECKBOY_TEST_DECODE_BRIDGE"] = "1"
    log = log_path.open("w", encoding="utf-8")
    app = subprocess.Popen([str(Path(args.exe).resolve()), "--allow-multi-instance", str(show)], env=env, cwd=ROOT,
                           stdout=log, stderr=log)

    def cmd(line):
        return c.command(port, line)

    def said():
        return log_path.read_text(encoding="utf-8", errors="replace")

    def seen(name, still=True):
        """The frame the output sends, in nits, after a second of playing (a paused one may be the last look's)."""
        if still:
            cmd("PLAY")
            time.sleep(1.5)
            cmd("PAUSE")
            time.sleep(0.7)
        # A test machine's screen takes no HDR on SDL's GPU renderer, so there the
        # picture is the compositor's own (1.0 = 203 nits), one step before it.
        path = work / (name + (".f32" if windows else ".light.f32"))
        unit = 80.0 if windows else 203.0
        reply = cmd(f"OUTSNAP {path} 1")
        until = time.monotonic() + 20
        while time.monotonic() < until:
            raw = path.read_bytes() if path.exists() else b""
            if len(raw) > 8:
                w, h = np.frombuffer(raw[:8], "<i4")
                if len(raw) == 8 + int(w) * int(h) * 16:
                    return np.frombuffer(raw, "<f4", offset=8).reshape(h, w, 4)[:, :, :3].astype(float) * unit
            time.sleep(0.1)
        raise RuntimeError(f"no float picture from the output: {reply}")

    def exact(name, nits, base):
        got = patches(nits)
        wrong = [f"{t:g} nits came out as {np.round(g, 1)}" for t, g in zip(NITS, got) if np.any(np.abs(g - t) > max(0.3, t * 0.03))]
        expect(not wrong, f"{name}: every patch of the ladder at its own luminance {wrong or ''}")
        shades = len(np.unique(np.round(ramp(nits), 3)))
        expect(shades >= 280, f"{name}: the ramp has {shades} shades of 360 (an 8-bit copy leaves about 134)")
        if base is not None:
            off = np.abs(ramp(nits) - ramp(base))
            expect(np.all(off <= np.maximum(0.3, ramp(base) * 0.03)), f"{name}: the ramp is the one with no effect")

    try:
        until = time.monotonic() + 90
        while True:
            try:
                if cmd("PING").startswith("OK"):
                    break
            except OSError:
                pass
            if time.monotonic() > until or app.poll() is not None:
                raise RuntimeError("Deckboy did not start")
            time.sleep(0.3)
        drop = work / "drop.txt"
        drop.write_text(f"{clip}\n{grey}\n", encoding="utf-8")
        cmd(f"DROPTEST {drop}")
        until = time.monotonic() + 40
        while "cues=2" not in cmd("DROPTEST") and time.monotonic() < until:
            time.sleep(0.3)
        cmd("OUTPUT HDR ON")
        cmd("OUTPUT ON")
        time.sleep(3)
        status = cmd("OUTPUT HDR STATUS")
        if not expect("running HDR" in status, f"the output runs HDR ({status})"):
            raise RuntimeError("no HDR output")
        cmd("TAKE 1")
        time.sleep(3)
        plain = seen("plain")
        exact("no effect", plain, None)
        cmd("SELECT 1")
        cmd("FX CLEAR")
        expect("blur" in (cmd("FX ADD blur 1"), cmd("FX PARAM 1 A 0.6"), cmd("FX LIST"))[2].lower(), "a blur is on the cue")
        # Its high-precision shaders are made on a worker the first time one is
        # needed; the software renderer of a test machine takes a while over it.
        until = time.monotonic() + 240
        while "half floats -> the HDR output" not in said() and time.monotonic() < until:
            cmd("PLAY")
            time.sleep(1)
        expect("half floats -> the HDR output" in said(), "the log says the effects run in half floats")
        blurred = seen("blur")
        exact("a blur", blurred, plain)
        if args.card:
            expect("HDR10 from the decoder" in said() or "HDR10 made on the card" in said(), "the clip's pictures are on the card")
        expect(edge(blurred) < 0.7 * edge(plain), f"the blur is there (the last edge steps {edge(plain):.0f} nits without, {edge(blurred):.0f} with)")
        cmd("FX CLEAR")
        exact("the blur taken off", seen("restored"), plain)

        # THE PROCESSOR'S. Slit scan of a picture that doesn't move is that picture.
        cmd("FX ADD slit_scan 1")
        expect("slit" in cmd("FX LIST").lower(), "a slit scan is on the cue")
        exact("a slit scan (the processor's)", seen("slit"), plain)
        cmd("FX CLEAR")
        for line in ("FX ADD blur 1", "FX PARAM 1 A 0.6", "FX ADD slit_scan 1", "FX ADD blur 1", "FX PARAM 3 A 0.2"):
            cmd(line)
        between = seen("between")
        exact("a slit scan between two blurs", between, plain)
        expect(edge(between) < 0.7 * edge(plain), "and the blurs are there")
        cmd("FX CLEAR")

        # THE TRANSITIONS, out of the ladder into an even grey of 20 nits.
        cmd("TRANSITION 12")
        for style, look in (("crossfade", ""), ("portal", ""), ("shatter", ""), ("clouds", ""), ("ghastly", ""), ("matte", ""),
                            ("portal", "blur"), ("matte", "slit_scan")):
            name = style + (f" with a {look}" if look else "")
            cmd("SELECT 1")
            cmd("FX CLEAR")
            if look:
                cmd(f"FX ADD {look} 1")
            cmd("TRANSITIONSTYLE cut")
            cmd("TAKE 1")
            time.sleep(4)
            cmd("TRANSITIONSTYLE " + style)
            cmd("TAKE 2")
            time.sleep(3)
            # A software renderer under load is late with the first of the next clip.
            for late in range(7):
                leaving = seen(f"leave-{name.replace(' ', '-')}-{late}", still=False)
                h, w, _ = leaving.shape
                last = leaving[:h // 2, 7 * w // 8:, 1]
                top = float(np.percentile(last, 97))
                arrived = float(np.mean(np.abs(leaving[:, :, 1] - 20.0) < 1.0))
                if arrived > 0.002 or style in ("crossfade", "ghastly"):
                    break
                time.sleep(0.7)
            # A dissolve's share of 4,000 nits, and the ghost's as it thins; the others still hold some of it whole.
            expect(top > (1200 if style in ("crossfade", "ghastly") else 3600), f"{name}: the 4,000 nits leave at {top:.0f} (SDR white is 203)")
            expect(style == "crossfade" or arrived > 0.002 or style == "ghastly", f"{name}: and the next clip shows ({arrived * 100:.1f}% of the picture)")
            if style != "crossfade":
                expect(f"{style}: half floats" in said(), f"{name}: the log says it leaves in half floats")
        # A TAKE DURING A TRANSITION leaves from the mix on screen, highlights and all.
        cmd("SELECT 1")
        cmd("FX CLEAR")
        cmd("TRANSITIONSTYLE cut")
        cmd("TAKE 1")
        time.sleep(3)
        cmd("TRANSITIONSTYLE wipe-left")
        cmd("TAKE 2")
        time.sleep(1.5)
        cmd("TRANSITIONSTYLE portal")
        cmd("TAKE 2")
        time.sleep(1.5)
        leaving = seen("leave-interrupted", still=False)
        h, w, _ = leaving.shape
        top = float(np.percentile(leaving[:h // 2, 7 * w // 8:, 1], 97))
        expect(top > 3600, f"a take during a transition: the 4,000 nits leave at {top:.0f}")

        cmd("TRANSITIONSTYLE cut")
        cmd("SELECT 1")
        cmd("FX CLEAR")
        cmd("TAKE 1")
        time.sleep(3)

        cmd("OUTPUT HDR OFF")
        time.sleep(4)
        cmd("FX ADD blur 1")
        cmd("FX PARAM 1 A 0.6")
        # Only a clip that is on the card: one decoded in memory (a machine with
        # no HDR video decoder, a Mac, Linux) has SDR pixels for this output.
        if "HDR10 from the decoder" in said() or "HDR10 made on the card" in said():
            until = time.monotonic() + 60
            while "SDR for this output, once" not in said() and time.monotonic() < until:
                cmd("PLAY")
                time.sleep(1)
            expect("SDR for this output, once" in said(), "on an SDR output the log says the highlights are rolled off once")
        sdr = work / "sdr.bmp"
        cmd("PLAY")
        time.sleep(1.5)
        cmd("PAUSE")
        time.sleep(0.7)
        cmd(f"OUTSNAP {sdr} 1")
        time.sleep(2)
        from PIL import Image
        img = np.asarray(Image.open(sdr).convert("RGB"), dtype=float)
        got = [float(v[1]) for v in patches(img)]
        expect(all(b >= a for a, b in zip(got, got[1:])) and got[3] > 120 and got[7] >= 250 and got[4] < got[7],
               f"on an SDR output the ladder keeps its order and ends at white ({[round(v) for v in got]})")
        # Not while the shaders were still being made either: the output kept its
        # last picture then (holdForHdrShaders).
        expect("8 BITS" not in said(), "nothing was ever drawn in 8 bits")
        if windows:
            kept = list((work / "state/shader-cache").glob("*.cso"))
            expect(len(kept) >= 21, f"the shaders are kept for the next start ({len(kept)})")
    except Exception as wrong:  # a check that could not be made is a failure
        expect(False, f"could not finish: {wrong}")
    finally:
        app.kill()
        app.wait(timeout=20)
        log.close()
    if failures:
        for line in said().splitlines():
            if "effects" in line.lower() or "hdr" in line.lower() or line.startswith("test:"):
                print("    log: " + line[:300])
    print(f"hdr effects on an output: {len(failures)} wrong" if failures else "hdr effects on an output: all right")
    if args.keep or failures:
        print(f"evidence: {work}")
    else:
        shutil.rmtree(work, ignore_errors=True)
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
