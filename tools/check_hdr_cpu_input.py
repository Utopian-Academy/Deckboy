"""HDR clips decoded on the CPU, on an HDR output: are the highlights kept?

The HDR input that macOS and Linux get, and Windows too for HLG and for any
clip not decoded zero-copy: the decoder converts the clip on the CPU. It used
to hand every output the SDR version, so an HDR output showed an HDR clip
with its highlights clipped at SDR white. Now, while an HDR output is open,
the same pass also makes the picture in linear light and the HDR output
draws that (DecodedFrame::hdrLinear).

Each run: an exact grey ladder (0.5 to 4000 nits, check_hdr_sources) as HLG,
as PQ decoded in software (DECKBOY_NO_HW_DECODE), and as that PQ clip marked
as filmed on its side (a phone's portrait clip), on a hidden HDR window
output (OUTPUT HDR ON, DECKBOY_HIDE_WINDOWS). What the window sends the display
is read back in nits (OUTSNAP .f32, scRGB: 1.0 = 80 nits):
  - every grey up to the clip's peak at its own luminance (within 3%, 0.3 nit)
  - the 1000-nit grey above SDR white (the old path clipped it at 203)
On Direct3D 11, and on SDL's GPU renderer on Vulkan -- the renderer an HDR
output gets on Linux. A renderer that will not run HDR here is reported and
skipped, not failed.

    py -3 tools/check_hdr_cpu_input.py [--exe build/windows/Release/Deckboy.exe] [--keep]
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

failures = []
skips = []


def expect(ok, label):
    print(("ok   " if ok else "FAIL ") + label, flush=True)
    if not ok:
        failures.append(label)


def window_nits(cmd, path, points):
    if path.exists():
        path.unlink()
    cmd(f"OUTSNAP {path} 1")
    for _ in range(60):
        if path.exists() and path.stat().st_size > 8:
            break
        time.sleep(0.1)
    time.sleep(0.4)
    raw = path.read_bytes()
    w, h = np.frombuffer(raw[:8], np.int32)
    img = np.frombuffer(raw[8:], np.float32).reshape(h, w, 4)
    return [tuple(round(float(v) * 80, 1) for v in img[int(fy * (h - 1)), int(fx * (w - 1)), :3])
            for fx, fy in points]


def run(exe, work, label, renderer_env, clip, transfer, ps, require_hdr=False):
    port = c.free_port()
    root = work / f"root-{label}"
    populate(str(root))
    show = root / "data/default.deckboy"
    show.write_text("update_check\t0\nui_sounds\t0\n", encoding="utf-8")
    env = dict(os.environ, DECKBOY_ROOT=str(root), DECKBOY_STATE_DIR=str(work / f"state-{label}"),
               DECKBOY_PROJECT=str(show), DECKBOY_COMPANION_PORT=str(port), DECKBOY_HIDE_WINDOWS="1",
               DECKBOY_NO_HW_DECODE="1", SDL_AUDIO_DRIVER="dummy", **renderer_env)
    log = (work / f"app-{label}.log").open("w")
    app = subprocess.Popen([exe, "--allow-multi-instance", str(show)], env=env, cwd=ROOT, stdout=log, stderr=log)
    cmd = lambda line: c.command(port, line)  # noqa: E731
    try:
        for _ in range(200):
            try:
                if cmd("PING").startswith("OK"):
                    break
            except OSError:
                time.sleep(0.3)
        drop = work / f"drop-{label}.txt"
        drop.write_text(f"{clip}\n")
        cmd(f"DROPTEST {drop}")
        time.sleep(3)
        cmd("OUTPUT HDR ON")
        cmd("OUTPUT ON")
        time.sleep(3)
        status = cmd("OUTPUT HDR STATUS")
        if "running HDR" not in status:
            reason = f"{label}: output did not run HDR ({status.strip()[:120]})"
            skips.append(reason)
            if require_hdr:
                expect(False, reason)
            else:
                print(f"      UNVERIFIED {reason}")
            return
        cmd("TAKE 1")
        time.sleep(3)
        cmd("PAUSE")
        time.sleep(1)
        pts = [((i % 8 + 0.5) / 8, (i // 8 + 0.5) / 2) for i in range(len(ps))]
        if transfer == "pq-turned":
            # A phone's portrait clip: the ladder is turned, so judge the
            # whole picture: its brightest and a patch near 1000 nits.
            path = work / f"{label}.f32"
            window_nits(cmd, path, [(0.5, 0.5)])
            raw = path.read_bytes()
            w, h = np.frombuffer(raw[:8], np.int32)
            img = np.frombuffer(raw[8:], np.float32).reshape(h, w, 4)[:, :, :3] * 80
            # The brightest patch covers a sixteenth of the picture, so the
            # 99th percentile of each pixel's grey level lies inside it; a
            # single brightest pixel sits on a patch edge, where the 4:2:0
            # colour samples overshoot.
            peak = float(np.percentile(img.min(axis=2), 99))
            near_1000 = bool(np.any(np.abs(img.min(axis=2) - 1000) < 40))
            print(f"      {label}: brightest {peak:.0f} nits, a patch near 1000 nits: {near_1000}")
            expect(abs(peak - 4000) <= 120, f"{label}: the turned clip's 4000-nit grey is sent at 4000 ({peak:.0f})")
            expect(near_1000, f"{label}: and its 1000-nit grey at 1000")
            return
        got = window_nits(cmd, work / f"{label}.f32", pts)
        print(f"      {label} ({transfer}), sent to the display (nits):")
        for (name, nits, _), v in list(zip(ps, got))[:8]:
            print(f"         {name:18s} {v}")
        peak = 1000.0 if transfer == "hlg" else 4000.0
        for (name, nits, _), v in list(zip(ps, got))[:8]:
            target = float(nits[0])
            if target > peak:
                continue
            expect(all(abs(x - target) <= max(0.3, target * 0.03) for x in v),
                   f"{label}: {name} sent at its own luminance {v}")
        thousand = got[6]
        expect(min(thousand) > 300, f"{label}: the 1000-nit grey is above SDR white, not clipped at 203 ({thousand})")
    finally:
        app.kill()
        log.close()


def ensure_executed(expected, require_hdr):
    if len(skips) == expected:
        print("UNVERIFIED: no HDR case executed")
        if not require_hdr:
            expect(False, "at least one selected HDR case must actually execute")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--exe", default=str(ROOT / "build/windows/Release/Deckboy.exe"))
    ap.add_argument("--keep", action="store_true")
    ap.add_argument("--require-hdr", action="store_true",
                    help="fail rather than skip any selected renderer that does not actually run HDR")
    ap.add_argument("--renderers", default="d3d11,vulkan",
                    help="comma-separated d3d11,vulkan; choose only the hardware path intended for qualification")
    args = ap.parse_args()
    exe = str(Path(args.exe).resolve())
    selected = args.renderers.split(",")
    if not selected or len(set(selected)) != len(selected) or any(r not in ("d3d11", "vulkan") for r in selected):
        ap.error("--renderers must select d3d11 and/or vulkan exactly once")
    (ROOT / "build").mkdir(exist_ok=True)
    work = Path(tempfile.mkdtemp(prefix="hdr-cpu-in-", dir=ROOT / "build"))
    ff = shutil.which("ffmpeg")
    clips = {}
    for transfer in ("hlg", "pq"):
        path = work / f"{transfer}.mov"
        clips[transfer] = (path, c.make_clip(ff, path, transfer))
    # The same PQ ladder, marked as filmed on its side (a phone's portrait clip).
    turned = work / "pq-turned.mov"
    subprocess.run([ff, "-v", "error", "-y", "-display_rotation:v:0", "90", "-i", str(clips["pq"][0]),
                    "-c", "copy", str(turned)], check=True)
    clips["pq-turned"] = (turned, clips["pq"][1])
    renderers = [
        ("d3d11", {"DECKBOY_OUTPUT_RENDERER": "direct3d11"}),
        ("vulkan", {"DECKBOY_OUTPUT_RENDERER": "gpu", "SDL_GPU_DRIVER": "vulkan"}),
    ]
    for rname, renv in renderers:
        if rname not in selected:
            continue
        for transfer, (path, ps) in clips.items():
            run(exe, work, f"{rname}-{transfer}", renv, path, transfer, ps, args.require_hdr)
    ensure_executed(len(selected) * len(clips), args.require_hdr)
    print(f"hdr cpu input: {len(failures)} failures, {len(skips)} unverified cases" + (f"; evidence: {work}" if args.keep else ""))
    if not (args.keep or failures or skips):
        shutil.rmtree(work, ignore_errors=True)
    elif not args.keep:
        print(f"evidence: {work}")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
