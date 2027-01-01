#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Deckboy Contributors
"""Shaders as a source (ISF) run on the graphics card.

The CPU half (every shipped shader parses, wraps, compiles to SPIR-V and
cross-compiles to HLSL and MSL; a refused shader gives its reason; the input
values survive a save) is part of `Deckboy --smoke`. This is the card's half:

  1. --gpu-source-dump on a test shader whose colour is known: every pixel
     must be exactly 255, 0, 0, 255 (it is dumped over black, so 255, 0, 0).
  2. The orientation shader: green on top, blue below, a red first column.
  3. Every shipped shader draws a picture that is not black and not flat.
  4. In the app (a private desktop, silent): SHADER LOAD makes a cue, SHADER
     SET changes an input, STATUS reads it back, and an OUTSNAP of a 1080p
     output shows the shader; a UISNAP shows the inspector with its rows.

    py -3 tools/check_isf.py [--exe ...] [--skip-app]
    DECKBOY_OUTPUT_RENDERER=gpu SDL_GPU_DRIVER=vulkan py -3 tools/check_isf.py --skip-app   (Linux)
"""
import argparse
import json
import os
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))


def read_ppm(path):
    data = Path(path).read_bytes()
    parts = data.split(maxsplit=4)
    w, h = int(parts[1]), int(parts[2])
    return w, h, parts[4][: w * h * 3]


def read_bmp(path):
    data = Path(path).read_bytes()
    off = int.from_bytes(data[10:14], "little")
    w = int.from_bytes(data[18:22], "little", signed=True)
    h = int.from_bytes(data[22:26], "little", signed=True)
    step = int.from_bytes(data[28:30], "little") // 8
    stride = (w * step + 3) & ~3
    rows = []
    for y in range(abs(h)):
        src = (abs(h) - 1 - y) if h > 0 else y
        row = data[off + src * stride: off + src * stride + w * step]
        rows.append(bytes(b for i in range(0, len(row), step) for b in (row[i + 2], row[i + 1], row[i])))
    return w, abs(h), b"".join(rows)


def dump(exe, shader, out, size, seconds=2, audio=None):
    env = dict(os.environ, SDL_AUDIODRIVER="dummy")
    env.pop("DECKBOY_ISF_TEST_AUDIO", None)
    if audio:
        env["DECKBOY_ISF_TEST_AUDIO"] = audio
    r = subprocess.run([exe, "--gpu-source-dump", "isf:" + str(shader), str(out), size, str(seconds)], env=env,
                       capture_output=True, text=True, timeout=180)
    backend = next((l.split("on ", 1)[1] for l in r.stdout.splitlines() if "gpu-source-dump: on" in l), "?")
    return r, backend


def use_virtual_display():
    # Explicit Linux offscreen driver owns no physical desktop. Hidden GPU
    # windows cannot acquire the resized swapchain; their backing texture can
    # retain the old dimensions even though window-size/readback reports new.
    return sys.platform.startswith("linux") and os.environ.get("SDL_VIDEODRIVER", "") == "offscreen"


def set_output_raster(db, width, height, virtual_display):
    db.send(f"VIDEO {width}X{height}")
    time.sleep(1.5)
    if virtual_display:
        # SDL offscreen's fake desktop is fixed 1024x768. Use the real window
        # via the operator's fullscreen toggle, not a pre-window compositor
        # read or a smaller picture. Other platforms keep private windows.
        def fullscreen():
            return json.loads(db.send("STATUS JSON"))["outputs"][0]["fullscreen"]
        if fullscreen():
            db.send("FULLSCREEN")
        until = time.monotonic() + 5
        while fullscreen() and time.monotonic() < until:
            time.sleep(.1)
        if fullscreen():
            raise RuntimeError("offscreen output did not leave fullscreen")
        time.sleep(1.5)


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--exe", default=str(ROOT / "build/windows/Release/Deckboy.exe"))
    ap.add_argument("--work", default=str(ROOT / "build/isf"))
    ap.add_argument("--skip-app", action="store_true", help="the offline dumps only")
    args = ap.parse_args()
    work = Path(args.work).resolve()
    work.mkdir(parents=True, exist_ok=True)
    exe = str(Path(args.exe).resolve())
    failures = 0

    def expect(cond, label, detail=""):
        nonlocal failures
        failures += not cond
        print(("ok    " if cond else "FAIL  ") + label + ("" if cond or not detail else "  [%s]" % detail))

    # 1. a known colour, exactly
    r, backend = dump(exe, ROOT / "tools/isf_tests/solid_red.fs", work / "red.ppm", "64x48")
    if r.returncode == 3 or "no video" in r.stderr:
        print("SKIP  no GPU effects on this renderer (the CPU half is in --smoke)")
        return 0
    expect(r.returncode == 0, "the solid red shader ran on " + backend, r.stderr.strip()[-200:])
    if r.returncode == 0:
        w, h, px = read_ppm(work / "red.ppm")
        expect(px == bytes([255, 0, 0]) * (w * h), "every pixel is exactly 255, 0, 0")
    # 2. which way is up
    r, _ = dump(exe, ROOT / "tools/isf_tests/corners.fs", work / "corners.ppm", "64x48")
    if r.returncode == 0:
        w, h, px = read_ppm(work / "corners.ppm")
        at = lambda x, y: tuple(px[(y * w + x) * 3:(y * w + x) * 3 + 3])
        expect(at(32, 2) == (0, 255, 0) and at(32, h - 3) == (0, 0, 255) and at(0, 5) == (255, 0, 0) and at(1, 5) != (255, 0, 0),
               "green on top, blue below, a red first column", "%s %s %s" % (at(32, 2), at(32, h - 3), at(0, 5)))
    else:
        expect(False, "the orientation shader ran", r.stderr.strip()[-200:])
    # Standalone Shadertoy Image pass: exact corners and built-in clock values.
    r, _ = dump(exe, ROOT / "tools/isf_tests/shadertoy_corners.frag", work / "toy.ppm", "64x48")
    expect(r.returncode == 0, "the standalone Shadertoy Image pass ran", r.stderr.strip()[-200:])
    if r.returncode == 0:
        w, h, px = read_ppm(work / "toy.ppm")
        at = lambda x, y: tuple(px[(y * w + x) * 3:(y * w + x) * 3 + 3])
        expect(at(32, 2) == (0, 255, 0) and at(32, h - 3) == (0, 0, 255) and at(0, 5) == (255, 0, 0),
               "Shadertoy pixel coordinates and built-in clock values are correct")
    # Two imported stills: the asymmetric original 3x2 texture tests orientation,
    # alpha and pixel helpers; a distinct 1x1 sentinel catches swapped sampler slots.
    r, _ = dump(exe, ROOT / "tools/isf_tests/imported_texture.fs", work / "imported.ppm", "96x64")
    expect(r.returncode == 0, "ISF imported images ran", r.stderr.strip()[-200:])
    if r.returncode == 0:
        w, h, px = read_ppm(work / "imported.ppm")
        colours = ((255, 0, 0), (0, 255, 0), (0, 0, 255), (0, 255, 255), (255, 0, 255), (255, 255, 0))
        expected = bytes(c for y in range(h) for x in range(w) for c in colours[(y * 2 // h) * 3 + x * 3 // w])
        expect(px == expected, "every imported pixel, orientation, alpha check and sampler binding matches")
    # Actual GPU spectrum texture, not a CPU colour mock. Left channel is the
    # lower ISF row, right the upper. The two diagnostic tones occupy disjoint bins.
    fft = ROOT / "tools/isf_tests/audio_fft.fs"
    r, _ = dump(exe, fft, work / "fft_silent.ppm", "160x80")
    expect(r.returncode == 0, "audioFFT shader runs with no audio", r.stderr.strip()[-200:])
    if r.returncode == 0:
        w, h, px = read_ppm(work / "fft_silent.ppm")
        expect(px == bytes(w*h*3), "unavailable FFT is black, not stale audio")
    r, _ = dump(exe, fft, work / "fft_tone.ppm", "160x80", audio="stereo")
    expect(r.returncode == 0, "audioFFT shader renders synthetic stereo PCM", r.stderr.strip()[-200:])
    if r.returncode == 0:
        w, h, px = read_ppm(work / "fft_tone.ppm")
        at = lambda x, y: tuple(px[(y*w+x)*3:(y*w+x)*3+3])
        l, rr = at(15, 60), at(115, 20)
        expect(l[0] >= 203 and rr[0] >= 127 and l[0] == l[1] == l[2] and rr[0] == rr[1] == rr[2]
               and at(115, 60) == at(15, 20) == (0, 0, 0),
               "stereo texture orientation, frequency, amplitude and exact quiet bins", str((l, rr)))
    r, _ = dump(exe, ROOT / "tools/isf_tests/audio_fft_import.fs", work / "fft_import.ppm", "160x80", audio="stereo")
    expect(r.returncode == 0, "FFT and imported still share the verified sampler layout", r.stderr.strip()[-200:])
    if r.returncode == 0:
        w, h, px = read_ppm(work / "fft_import.ppm")
        at = lambda x, y: tuple(px[(y*w+x)*3:(y*w+x)*3+3])
        expect(at(15, 20)[0] >= 203 and at(115, 20) == (0, 0, 0) and at(80, 60) == (17, 79, 203),
               "mixed sampler never aliases the imported image", str((at(15, 20), at(80, 60))))
    # A normal explicit pass must look exactly like the implied default.
    # Unsupported framebuffer requests must fail, never produce a plausible
    # but semantically wrong full-size RGBA8 picture.
    passes = (
        ("normal", '{"PASSES":[{"PERSISTENT":false,"FLOAT":0,"WIDTH":"$WIDTH","HEIGHT":"$HEIGHT"}]}', None),
        ("persistent", '{"PASSES":[{"PERSISTENT":1}]}', "keeps a picture"),
        ("float", '{"PASSES":[{"FLOAT":true}]}', "floating-point pass targets"),
        ("half_width", '{"PASSES":[{"WIDTH":"$WIDTH/2.0"}]}', "unsupported WIDTH"),
    )
    for name, header, reason in passes:
        shader = work / ("pass_" + name + ".fs")
        out = work / ("pass_" + name + ".ppm")
        shader.write_text("/*" + header + "*/\nvoid main(){gl_FragColor=vec4(1.,0.,0.,1.);}\n", encoding="utf-8")
        if out.exists():
            out.unlink()
        r, _ = dump(exe, shader, out, "64x48")
        if reason is None:
            expect(r.returncode == 0 and out.exists() and
                   read_ppm(out) == (64, 48, bytes([255, 0, 0]) * (64 * 48)),
                   "explicit normal pass renders exact red")
        else:
            expect(r.returncode == 6 and reason in (r.stdout + r.stderr) and not out.exists(),
                   "unsupported " + name + " pass fails with its reason, without a misleading picture", r.stdout + r.stderr)
    # 3. the shipped shaders
    shipped = sorted((ROOT / "data/shaders").glob("*.fs"))
    expect(len(shipped) >= 4, "Deckboy ships shaders", str(len(shipped)))
    for shader in shipped:
        out = work / (shader.stem + ".ppm")
        r, _ = dump(exe, shader, out, "640x360", 3)
        if r.returncode != 0:
            expect(False, shader.name + " ran on the card", r.stderr.strip()[-200:])
            continue
        w, h, px = read_ppm(out)
        sample = px[:: 3 * 37]
        spread = max(sample) - min(sample)
        expect(spread > 40 and any(px), shader.name + " draws a picture (not black, not flat)", "spread %d" % spread)

    from check_beam_lab import check as check_beam_lab
    check_beam_lab(exe, work / "beam_lab", expect)
    from check_scan_relief_procedural import check as check_scan_relief_procedural
    check_scan_relief_procedural(exe, work / "scan_relief_procedural", expect)

    if not args.skip_app:
        from example_show_runtime import Runtime
        virtual_display = use_virtual_display()
        show = work / "show.deckboy"
        show.write_text("update_check\t0\nui_sounds\t0\nui_scale\t1.5\n", encoding="utf-8")
        plasma = ROOT / "data/shaders/deckboy_plasma.fs"
        with Runtime(exe, work / "run", show, visible=virtual_display) as db:
            db.send("MASTERVOL 0")
            db.send("DECK 1")
            reply = db.send("SHADER LOAD " + str(plasma))
            db.send("SELECT 1")
            expect("loaded" in reply, "SHADER LOAD makes a cue", reply)
            status = db.send("SHADER STATUS")
            expect("inputs=6" in status and "speed=0.5" in status, "SHADER STATUS lists the inputs", status)
            db.send("SHADER SET speed 2")
            db.send("SHADER SET colourOne #00ff00")
            db.send("SHADER SET bands on")
            db.send("SHADER LFO zoom ON")
            status = db.send("SHADER STATUS")
            expect("speed=2" in status and "colourOne=#00ff00" in status and "bands=on" in status,
                   "SHADER SET reads back", status)
            for bad in ("SHADER SET speed 99", "SHADER SET nothing 1", "SHADER SET colourOne 2 0 0"):
                try:
                    db.send(bad)
                    expect(False, bad + " is refused")
                except RuntimeError:
                    expect(True, bad + " is refused")
            db.send("OUTPUT SELECT 1")
            db.send("OUTPUT ON")
            set_output_raster(db, 1920, 1080, virtual_display)
            db.send("DECK 1")
            db.send("SELECT 1")
            db.send("TAKE")
            time.sleep(5)
            out = db.snapshot(work / "output.bmp", output=True)
            ui = db.snapshot(work / "inspector.bmp")
            w, h, px = read_bmp(out)
            sample = px[:: 3 * 997 + 1]
            expect(w == 1920 and h == 1080 and max(sample) - min(sample) > 60, "the 1080p output shows the shader",
                   "%dx%d" % (w, h))
            expect(ui.exists(), "the inspector was captured: " + str(ui))
            saved = db.saved()
            expect("pattern://isf:" in saved and "colourOne|0,1,0,1|" in saved.replace("\t", "|").replace(" ", "")
                   or "colourOne|" in saved, "the shader's values are in the saved show")
        # The inputs, below the fold: scroll the inspector (the lava lamp has
        # a float, a choice and three colours).
        with Runtime(exe, work / "run-inputs", show, extra=("--inspector-scroll", "560"), visible=virtual_display) as db:
            db.send("MASTERVOL 0")
            db.send("DECK 1")
            db.send("SHADER LOAD " + str(ROOT / "data/shaders/deckboy_lava_lamp.fs"))
            db.send("SELECT 1")
            time.sleep(1.5)
            inputs = db.snapshot(work / "inspector-inputs.bmp")
            expect(inputs.exists(), "the shader's input rows were captured: " + str(inputs))
        from check_beam_lab_app import check_app as check_beam_lab_app
        check_beam_lab_app(exe, work / "beam_lab_app", expect)
        from check_scan_relief_app import check_app as check_scan_relief_app
        check_scan_relief_app(exe, work / "scan_relief_app", expect)
        # The same entry point the operator uses: load a raw Image file, take it
        # on air and inspect its actual pixels instead of merely parsing GLSL.
        toy = ROOT / "tools/isf_tests/shadertoy_corners.frag"
        toy_show = work / "toy-show.deckboy"
        toy_show.write_text("update_check\t0\nui_sounds\t0\nui_scale\t1.5\n", encoding="utf-8")
        with Runtime(exe, work / "run-toy", toy_show, visible=virtual_display) as db:
            db.send("MASTERVOL 0")
            db.send("DECK 1")
            db.send("SHADER LOAD " + str(toy))
            db.send("SELECT 1")
            status = db.send("SHADER STATUS")
            expect("ok inputs=0" in status, "SHADER LOAD accepts a standalone Image tab", status)
            db.send("OUTPUT SELECT 1")
            db.send("OUTPUT ON")
            set_output_raster(db, 1920, 1080, virtual_display)
            db.send("DECK 1")
            db.send("SELECT 1")
            db.send("TAKE")
            time.sleep(3)
            out = db.snapshot(work / "toy-output.bmp", output=True)
            w, h, px = read_bmp(out)
            at = lambda x, y: tuple(px[(y * w + x) * 3:(y * w + x) * 3 + 3])
            expect(w == 1920 and h == 1080 and at(w // 2, h // 4) == (0, 255, 0) and
                   at(w // 2, 3 * h // 4) == (0, 0, 255), "the real output shows the Image pass at 1080p")
        imported = ROOT / "tools/isf_tests/imported_texture.fs"
        imported_show = work / "imported-show.deckboy"
        imported_show.write_text("update_check\t0\nui_sounds\t0\nui_scale\t1.5\n", encoding="utf-8")
        with Runtime(exe, work / "run-imported", imported_show, visible=virtual_display) as db:
            db.send("MASTERVOL 0")
            db.send("DECK 1")
            db.send("SHADER LOAD " + str(imported))
            db.send("SELECT 1")
            status = db.send("SHADER STATUS")
            expect("ok inputs=0" in status, "SHADER LOAD resolves local imported textures", status)
            db.send("OUTPUT SELECT 1")
            db.send("OUTPUT ON")
            set_output_raster(db, 1920, 1080, virtual_display)
            db.send("DECK 1")
            db.send("SELECT 1")
            db.send("TAKE")
            time.sleep(3)
            out = db.snapshot(work / "imported-output.bmp", output=True)
            w, h, px = read_bmp(out)
            at = lambda x, y: tuple(px[(y * w + x) * 3:(y * w + x) * 3 + 3])
            expected = ((255, 0, 0), (0, 255, 0), (0, 0, 255), (0, 255, 255), (255, 0, 255), (255, 255, 0))
            actual = tuple(at(w * (2 * x + 1) // 6, h * (2 * y + 1) // 4) for y in range(2) for x in range(3))
            expect(w == 1920 and h == 1080 and actual == expected, "the real output shows both imported samplers at 1080p")
    print("shaders: %s" % ("FAIL (%d)" % failures if failures else "ok"))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
