#!/usr/bin/env python3
"""The AI upscale job (UPSCALE, core/upscale_job.hpp), end to end.

WHY THIS EXISTS. The roadmap asked for a job that makes a sharper, bigger file
(James, 2026-12-23). A job that finishes and adds a cue answers OK whether the
file is bigger, the right length, in time with its sound, or sharper at all, so
this looks at the file:

  1. With no upscaler, UPSCALE says so and queues nothing.
  2. A 320x180 clip (a 1280x720 picture made small) upscaled 4x comes back
     1280x720, the same number of frames at the same rate, with its sound.
  3. It arrives as a NEW cue after the original, which keeps its own file.
  4. It is SHARPER than the small one scaled up the ordinary way (bicubic):
     its fine detail (mean absolute Laplacian) is nearer the 1280x720
     original's. SSIM is reported but not judged: a GAN upscaler invents
     texture, so on real footage it scores BELOW bicubic while looking far
     sharper (Arp, 2026-12-23: SSIM 0.927 vs 0.943; detail 5.7 and 1.9
     against the original's 4.8), and it can turn motion blur crisp.
  (The sizes, the models and the refusals of the plan: deckboy-upscale-check.)

Needs Real-ESRGAN's realesrgan-ncnn-vulkan with its models folder:
DECKBOY_UPSCALER=<folder or program>, or an "upscaler" folder beside Deckboy.

    python tools/check_upscale.py --exe build/windows/Release/Deckboy.exe
"""

import os
import re
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from deckboy_harness import Deckboy, find_ffmpeg, finish, parse_args  # noqa: E402


def probe(ffprobe, path):
    out = subprocess.run([ffprobe, "-v", "error", "-count_frames", "-show_entries",
                          "stream=codec_type,width,height,r_frame_rate,nb_read_frames,duration",
                          "-of", "compact", path], capture_output=True, text=True).stdout
    info = {}
    for line in out.splitlines():
        kv = dict(p.split("=", 1) for p in line.split("|")[1:] if "=" in p)
        info[kv.get("codec_type", "?")] = kv
    return info


def detail(ffmpeg, path, scale=None):
    """Mean absolute Laplacian of the grey picture, over every frame."""
    vf = ("scale=%s:flags=bicubic," % scale if scale else "") + "format=gray"
    raw = subprocess.run([ffmpeg, "-v", "error", "-i", path, "-vf", vf, "-f", "rawvideo", "-"],
                         capture_output=True).stdout
    w, h = 1280, 720
    n = len(raw) // (w * h)
    total, count = 0, 0
    for f in range(n):
        base = f * w * h
        for y in range(1, h - 1, 4):           # every fourth row: plenty, and quick in pure Python
            row = base + y * w
            for x in range(1, w - 1, 2):
                c = raw[row + x]
                total += abs(4 * c - raw[row + x - 1] - raw[row + x + 1] - raw[row + x - w] - raw[row + x + w])
                count += 1
    return total / max(1, count)


def ssim(ffmpeg, a, b, scale_b=None):
    vf = "[1:v]%s[b];[0:v][b]ssim" % ("scale=%s:flags=bicubic" % scale_b if scale_b else "null")
    err = subprocess.run([ffmpeg, "-v", "info", "-i", a, "-i", b, "-lavfi", vf, "-f", "null", "-"],
                         capture_output=True, text=True).stderr
    m = re.search(r"All:([0-9.]+)", err)
    return float(m.group(1)) if m else -1.0


def main():
    args = parse_args(__doc__, 5823)
    fails, notes = [], []

    def note(name, ok, info=""):
        print("  %-66s %s" % (name, "ok" if ok else "FAIL  " + str(info)[:300]), flush=True)
        if not ok:
            fails.append("%s -- %s" % (name, str(info)[:300]))

    ffmpeg = find_ffmpeg(args.exe, args.ffmpeg)
    if not ffmpeg:
        print("no ffmpeg: this check needs one to make its clip and read the result")
        return 1
    ffprobe = os.path.join(os.path.dirname(ffmpeg), "ffprobe" + (".exe" if ffmpeg.endswith(".exe") else ""))
    os.environ.setdefault("SDL_AUDIO_DRIVER", "dummy")
    print("check: the AI upscale job")

    import tempfile
    clips = tempfile.mkdtemp(prefix="deckboy-upscale-clips-")
    # A 1280x720 picture with real detail, made small, with a tone.
    big = os.path.join(clips, "big.mp4")
    small = os.path.join(clips, "small.mp4")
    subprocess.run([ffmpeg, "-v", "error", "-y", "-f", "lavfi", "-i", "testsrc2=s=1280x720:r=30:d=2",
                    "-f", "lavfi", "-i", "sine=f=440:d=2", "-pix_fmt", "yuv420p", "-c:v", "libx264", "-crf", "12",
                    "-shortest", big], check=True)
    subprocess.run([ffmpeg, "-v", "error", "-y", "-i", big, "-vf", "scale=320:180:flags=area", "-c:v", "libx264",
                    "-crf", "12", "-c:a", "aac", small], check=True)

    def loaded(app):
        deadline = time.monotonic() + 20
        while time.monotonic() < deadline:
            app.send("SELECT 1")
            if "ERR" not in app.send("DIRECTION STATUS") and "fps=0.0" not in app.send("DIRECTION STATUS"):
                return True
            time.sleep(0.5)
        return False

    # 1. No upscaler: said, nothing queued.
    have = os.environ.get("DECKBOY_UPSCALER")
    os.environ["DECKBOY_UPSCALER"] = os.path.join(clips, "no-upscaler-here")
    with Deckboy(args, prefix="deckboy-upscale-none-", extra_args=["--import", small]) as app:
        loaded(app)
        status = app.send("UPSCALE STATUS")
        reply = app.send("UPSCALE 4")
        elsewhere = "upscaler=found" in status   # one beside Deckboy wins over a missing env path
        note("1 with no upscaler, UPSCALE says why", elsewhere or ("ERR" in reply and "upscaler" in reply.lower()),
             "%s / %s" % (status, reply))
    if have is None:
        del os.environ["DECKBOY_UPSCALER"]
    else:
        os.environ["DECKBOY_UPSCALER"] = have

    with Deckboy(args, prefix="deckboy-upscale-", extra_args=["--import", small]) as app:
        work = app.root
        status = app.send("UPSCALE STATUS")
        if "upscaler=found" not in status:
            print("no upscaler: set DECKBOY_UPSCALER to Real-ESRGAN's realesrgan-ncnn-vulkan (%s)" % status)
            return 1
        notes.append(status)
        note("2 the clip is loaded", loaded(app), app.send("DIRECTION STATUS"))
        reply = app.send("UPSCALE 4 GENERAL")
        note("2 UPSCALE 4 GENERAL is queued", reply.startswith("OK"), reply)
        t0 = time.monotonic()
        while time.monotonic() - t0 < 300:
            if "jobs=0" in app.send("UPSCALE STATUS"):
                break
            time.sleep(1)
        notes.append("a 2 s 320x180 clip took %.0f s" % (time.monotonic() - t0))
        time.sleep(4)   # the probe of the new file, then the show's autosave
        out = [os.path.join(dp, f) for dp, _, fs in os.walk(work) for f in fs
               if "_upscaled_general_x4" in f and f.endswith(".mp4")]
        note("2 the upscaled file was written", bool(out), "none under %s" % work)
        if out:
            info = probe(ffprobe, out[0])
            src = probe(ffprobe, small)
            v, sv = info.get("video", {}), src.get("video", {})
            note("2 it is 1280x720", (v.get("width"), v.get("height")) == ("1280", "720"), v)
            note("2 every frame, at the same rate", v.get("nb_read_frames") == sv.get("nb_read_frames") and
                 v.get("r_frame_rate") == sv.get("r_frame_rate"), "%s / %s" % (v, sv))
            note("2 with its sound", "audio" in info, list(info.keys()))
            s_up = ssim(ffmpeg, big, out[0])
            s_bic = ssim(ffmpeg, big, small, "1280:720")
            d_big, d_up, d_bic = detail(ffmpeg, big), detail(ffmpeg, out[0]), detail(ffmpeg, small, "1280:720")
            notes.append("SSIM against the 1280x720 original: Real-ESRGAN %.4f, bicubic %.4f (reported, not judged)"
                         % (s_up, s_bic))
            notes.append("fine detail: original %.2f, Real-ESRGAN %.2f, bicubic %.2f" % (d_big, d_up, d_bic))
            note("4 sharper than bicubic: detail nearer the original's", abs(d_up - d_big) < abs(d_bic - d_big),
                 "%.2f and %.2f against %.2f" % (d_up, d_bic, d_big))
        show = open(app.show, encoding="utf-8", errors="replace").read() if os.path.exists(app.show) else ""
        at_small = show.find("small.mp4")
        at_up = show.find("_upscaled_general_x4")
        note("3 a new cue after the original, which keeps its file", 0 <= at_small < at_up, (at_small, at_up))
    return finish("the AI upscale job", fails, notes)


if __name__ == "__main__":
    sys.exit(main())
