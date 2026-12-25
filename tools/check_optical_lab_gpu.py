#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Actual device test; no fake GPU/skip success. Run against a linked Desk.
DECKBOY_OUTPUT_RENDERER=direct3d11 python tools/check_optical_lab_gpu.py --exe Deckboy.exe
DECKBOY_OUTPUT_RENDERER=gpu SDL_GPU_DRIVER=vulkan python tools/check_optical_lab_gpu.py --exe Deckboy
DECKBOY_OUTPUT_RENDERER=gpu SDL_GPU_DRIVER=direct3d12 python tools/check_optical_lab_gpu.py --exe Deckboy.exe
"""
import argparse
import subprocess
import tempfile
from pathlib import Path

def dump(exe, flag, case, path, raster, at):
    run = subprocess.run([str(exe), flag, "optical-lab:" + case, str(path),
                          f"{raster[0]}x{raster[1]}", str(at)],
                         capture_output=True, text=True, timeout=60)
    if run.returncode:
        raise RuntimeError(f"{flag} {case}: {run.returncode}\n{run.stdout}\n{run.stderr}")
    raw = path.read_bytes().split(b"\n", 3)
    if len(raw) != 4 or raw[0] != b"P6" or raw[2] != b"255":
        raise ValueError("invalid Deckboy PPM")
    w,h = map(int,raw[1].split())
    if (w,h) != raster or len(raw[3]) != w*h*3:
        raise ValueError(f"unexpected raster {w}x{h}, requested {raster}")
    return raw[3]

def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--exe", required=True, type=Path)
    args = ap.parse_args()
    exe = args.exe.resolve()
    cases = [
        ("mode=0,seed=42,thickness=875", (480,270), 1.25),
        ("mode=0,seed=45,thickness=1500,density=100", (270,480), 6.0),
        ("mode=1,wavelength=420,angle=35,density=100", (480,270), 2.0),
        ("mode=1,wavelength=680,angle=115,seed=54321", (360,360), 13.25),
        ("mode=2,angle=90,thickness=875", (480,270), 1.25),
        ("mode=2,angle=35,thickness=1500,density=0", (270,480), 2.5),
        ("mode=2,brightness=0", (480,270), 3.25),
    ]
    with tempfile.TemporaryDirectory() as tmp:
        cpu_path, gpu_path = Path(tmp)/"cpu.ppm",Path(tmp)/"gpu.ppm"
        for setting,raster,at in cases:
            cpu = dump(exe,"--pattern-dump",setting,cpu_path,raster,at)
            gpu = dump(exe,"--gpu-source-dump",setting,gpu_path,raster,at)
            errors = [abs(a-b) for a,b in zip(cpu,gpu)]
            mean,maxdiff = sum(errors)/len(errors),max(errors)
            print(setting, raster, f"mean={mean:.4f}, max={maxdiff}")
            # Quantized LUT is the same, but float math may round a neighbouring byte.
            if mean > 0.5 or maxdiff > 3:
                raise AssertionError("CPU/GPU optical colours disagree")
            loop = dump(exe,"--gpu-source-dump",setting,gpu_path,raster,at+12)
            # Use the equivalent positive cue time, also far past the first loop.
            reverse = dump(exe,"--gpu-source-dump",setting+",motion=1",gpu_path,raster,(-at)%12)
            if loop != gpu or reverse != gpu:
                raise AssertionError("GPU loop/reverse is not repeatable")
        bounce = "mode=2,motion=2,seed=54321"
        if dump(exe,"--gpu-source-dump",bounce,gpu_path,(480,270),2.5) != dump(
                exe,"--gpu-source-dump",bounce,gpu_path,(480,270),9.5):
            raise AssertionError("GPU ping-pong is not repeatable")
        # Native-size GPU route, not a scaled copy of the capped CPU preview.
        full = dump(exe,"--gpu-source-dump","mode=0",gpu_path,(3840,2160),1.25)
        if not any(full):
            raise AssertionError("native-size GPU source is black")
    print("Optical GPU device tests passed; sustained frame rate still requires real live-output validation.")

if __name__ == "__main__":
    main()
