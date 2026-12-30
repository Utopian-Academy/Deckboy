#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Deckboy Contributors
"""Generated sources made on the graphics card match the CPU reference.

A source with a GPU version (Lumia, 2026-11-13) traces its small picture of
light on the CPU and lets a kernel (gpu_effects.hlsl sourceMain) do the
full-size per-pixel part (MediaEngine::planGpuSource, runGpuSource). The CPU
builder stays the reference. Two parts:

  1. Offline: --gpu-source-dump against --pattern-dump, frame for frame, on
     several settings. Both start from a fresh trace at the same moment, so
     they must agree to within the CPU's lookup tables (a level or so).
  2. In the app (a private desktop, silent): a Lumia cue on a 1080p output.
     The log must say the source moved to the card, the layer profile must
     show it drawn on the GPU every frame, and the output must look like the
     CPU path's (DECKBOY_CPU_SOURCES=1): dark round the lens, light inside,
     the same overall brightness.

    py -3 tools/check_gpu_sources.py [--exe ...] [--skip-app]
    DECKBOY_OUTPUT_RENDERER=gpu SDL_GPU_DRIVER=direct3d12 py -3 tools/check_gpu_sources.py --skip-app
"""
import argparse
import os
import re
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))

# pattern[:variant], seconds. Each mirror mode, a palette with six beams,
# spin, a strong lens and many tilted panels.
CASES = [
    ("lumia", 7),
    ("lumia:mandala,palette=1", 7),
    ("lumia:none,spin=0.7", 7),
    ("lumia:palette=2,mirrors=0.9,angle=0.9,lens=1", 7),
    ("lumia:topbottom=0,jet=1,water=1", 3),
    # The Illusion: each shape, the drift field's forms and flows, big shapes
    # that meet at their cells' edges, the hues palette, and a moving clock.
    ("illusion", 1),
    ("illusion:drift,ring,size=1,edge=1,count=0.1", 1),
    ("illusion:drift,wave,flip,palette=2,hue1=0.6", 2),
    ("illusion:drift,petal,out,speed=0.5", 3),
    # ROTATION: the whole field turned round its centre (an eighth, and most of a turn off centre).
    ("illusion:drift,angle=0.125", 1),
    ("illusion:drift,scale,in,angle=0.8,cx=0.3,cy=0.7,speed=0.4", 2),
    ("illusion:ouchi,speed=0.5,cx=0.3", 2),
    ("illusion:ouchi,scale,count=0.9,edge=0.9", 1),
    ("illusion:cafe,count=1,grey=0.3", 1),
    ("illusion:cafe,speed=0.7,palette=2,hue2=0.8", 2),
    ("illusion:vanish", 2),
    ("illusion:vanish,count=0.9,edge=0.9,size=0.8,palette=2", 3),
    ("illusion:grid", 1),
    ("illusion:grid,speed=0.5,count=0.2,edge=0.8", 2),
    ("illusion:dancer", 1),
    ("illusion:dancer,edge=1,size=1,flip,speed=0.6", 2.2),
    # The Sutekh Time Tunneller: scan lines and a figure, a beam, the logic
    # unit, sprites, the composite stage and snow, and everything at once.
    ("sutekh:machine=0", 3),
    ("sutekh:machine=5", 3),
    ("sutekh:machine=12,detail=2", 3),
    ("sutekh:machine=25", 3),
    ("sutekh:machine=27,detail=0", 3),
    ("sutekh:machine=28,feedback=1,colour=0.3", 3),
    # Neon Drift, on the CPU's full raster (detail 2): flat and 360, a long
    # flight, the most winding path with the biggest things, no ribbons, and
    # every colour turned.
    ("neondrift:detail=2", 3),
    ("neondrift:360,detail=2", 3),
    ("neondrift:detail=2,speed=1,look=0.3", 20),
    ("neondrift:360,detail=2,wind=1,size=1,density=1", 5),
    ("neondrift:detail=2,ribbons=0,colour=0.5,lens=1,bank=1", 4),
    ("neondrift:360,detail=2,speed=1", 900),   # far down the path: the float clock still agrees
    # The operator's own things (made by own_assets below, in the work
    # folder): a model among everything, only yours with three models, a
    # colour set and yours. The logo and the picture need ffmpeg to decode.
    ("neondrift:detail=2,model={octa},mix17=1,palette=3", 6),
    ("neondrift:360,detail=2,objects=4,model={octa},model={knot},model={box},density=1,size=1", 4),
    ("neondrift:detail=2,palette=6,c1=ff0000,c2=00ff00,c3=0000ff,objects=1,mix1=1,mix3=0", 5),
    ("neondrift:detail=2,logo={logo},picture={picture},on=3,mix15=1,mix16=1,palette=5", 7),
    # Swirl's Echo: the newest rings, the extra eyes coming in, a tight wind
    # zoomed out, and big rings in mono with no flow.
    ("swirl:echo,palette=3", 2),
    ("swirl:echo,palette=1,flow=1", 14),
    ("swirl:echo,palette=2,flow=2,twist=3,zoom=0.6", 30),
    ("swirl:echo,palette=4,flow=0,twist=0.5,zoom=2", 5),
    # Swirl's Strata and Paint, in their cells: a wide tunnel, a winding one
    # in fewer cells, and Paint's marbling calm and boiling.
    ("swirl:strata,palette=3", 2),
    ("swirl:strata,palette=2,flow=2,twist=3,zoom=0.6,pixels=320", 9),
    ("swirl:paint,palette=3", 3),
    ("swirl:paint,palette=1,flow=2.5,twist=3,zoom=0.6,pixels=960", 20),
]
MEAN_MAX = 1.0      # the CPU reads its rim and glow from tables
FAR_MAX = 0.01      # % of pixels more than 8 levels apart (panel edges)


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
    bpp = int.from_bytes(data[28:30], "little")
    step = bpp // 8
    stride = (w * step + 3) & ~3
    rows = []
    for y in range(abs(h)):
        src = (abs(h) - 1 - y) if h > 0 else y
        row = data[off + src * stride: off + src * stride + w * step]
        rows.append(bytes(b for i in range(0, len(row), step) for b in (row[i + 2], row[i + 1], row[i])))
    return w, abs(h), b"".join(rows)


def compare(a, b):
    total = far = 0
    n = len(a) // 3
    for i in range(n):
        d = max(abs(a[i * 3] - b[i * 3]), abs(a[i * 3 + 1] - b[i * 3 + 1]), abs(a[i * 3 + 2] - b[i * 3 + 2]))
        total += abs(a[i * 3] - b[i * 3]) + abs(a[i * 3 + 1] - b[i * 3 + 1]) + abs(a[i * 3 + 2] - b[i * 3 + 2])
        far += d > 8
    return total / (n * 3), far * 100.0 / n


def own_assets(work):
    """Small files of the operator's own kind for Neon Drift's cases: an OBJ
    octahedron, a knotted tube (OBJ), an STL box, a logo (a PPM ring on a
    flat corner colour, so it is keyed by that colour) and a picture (PPM)."""
    import math
    import shutil
    out = {}
    octa = work / "nd-octa.obj"
    octa.write_text("v 1 0 0\nv -1 0 0\nv 0 1 0\nv 0 -1 0\nv 0 0 1\nv 0 0 -1\n"
                    "f 1 3 5\nf 3 2 5\nf 2 4 5\nf 4 1 5\nf 3 1 6\nf 2 3 6\nf 4 2 6\nf 1 4 6\n")
    out["octa"] = str(octa)
    lines, n, m = [], 96, 12
    for i in range(n):
        t = 2 * math.pi * i / n
        c = ((2 + math.cos(3 * t)) * math.cos(2 * t), (2 + math.cos(3 * t)) * math.sin(2 * t), math.sin(3 * t))
        for j in range(m):
            a = 2 * math.pi * j / m
            lines.append("v %.4f %.4f %.4f" % (c[0] + 0.4 * math.cos(a) * math.cos(2 * t),
                                                c[1] + 0.4 * math.cos(a) * math.sin(2 * t), c[2] + 0.4 * math.sin(a)))
    for i in range(n):
        for j in range(m):
            a, b = i * m + j + 1, i * m + (j + 1) % m + 1
            c2, d = ((i + 1) % n) * m + (j + 1) % m + 1, ((i + 1) % n) * m + j + 1
            lines.append("f %d %d %d %d" % (a, b, c2, d))
    knot = work / "nd-knot.obj"
    knot.write_text("\n".join(lines) + "\n")
    out["knot"] = str(knot)
    tris = []
    for ax in range(3):
        for sgn in (-1, 1):
            q = [[0, 0, 0] for _ in range(4)]
            u, v = (ax + 1) % 3, (ax + 2) % 3
            for k, (du, dv) in enumerate(((-1, -1), (1, -1), (1, 1), (-1, 1))):
                q[k][ax], q[k][u], q[k][v] = sgn * 0.6, du * 1.0, dv * 0.4
            if sgn < 0:
                q.reverse()
            tris += [(q[0], q[1], q[2]), (q[0], q[2], q[3])]
    stl = ["solid box"]
    for t in tris:
        stl.append("facet normal 0 0 0\nouter loop")
        stl += ["vertex %g %g %g" % tuple(p) for p in t]
        stl.append("endloop\nendfacet")
    stl.append("endsolid box")
    box = work / "nd-box.stl"
    box.write_text("\n".join(stl) + "\n")
    out["box"] = str(box)
    if shutil.which("ffmpeg"):
        w, h = 120, 60
        px = bytearray()
        for y in range(h):
            for x in range(w):
                r = math.hypot((x - w / 2) / (w / 2), (y - h / 2) / (h / 2))
                px += bytes((255, 200, 40)) if 0.55 < r < 0.9 else bytes((10, 10, 10))
        logo = work / "nd-logo.ppm"
        logo.write_bytes(b"P6 %d %d 255\n" % (w, h) + bytes(px))
        out["logo"] = str(logo)
        w, h = 160, 90
        px = bytearray()
        for y in range(h):
            for x in range(w):
                px += bytes(((x * 255) // w, (y * 255) // h, 255 if (x // 20 + y // 15) % 2 else 60))
        picture = work / "nd-picture.ppm"
        picture.write_bytes(b"P6 %d %d 255\n" % (w, h) + bytes(px))
        out["picture"] = str(picture)
    return out


def offline(exe, work, only=None):
    failures = 0
    own = own_assets(work)
    for pattern, t in CASES:
        if only and not pattern.startswith(only):
            continue
        if "{" in pattern:
            try:
                pattern = pattern.format(**own)
            except KeyError as missing:
                print("SKIP  %-48s needs %s (no ffmpeg here)" % (pattern[:48], missing))
                continue
        tag = re.sub(r"[^a-z0-9]+", "_", pattern)[-80:]
        cpu, gpu = work / (tag + "-cpu.ppm"), work / (tag + "-gpu.ppm")
        env = dict(os.environ, SDL_AUDIODRIVER="dummy")
        subprocess.run([exe, "--pattern-dump", pattern, str(cpu), "960x540", str(t)], env=env,
                       capture_output=True, timeout=120)
        r = subprocess.run([exe, "--gpu-source-dump", pattern, str(gpu), "960x540", str(t)], env=env,
                           capture_output=True, text=True, timeout=120)
        if r.returncode == 3:
            print("SKIP  no GPU effects on this renderer")
            return 0
        backend = next((l.split("on ", 1)[1] for l in r.stdout.splitlines() if "gpu-source-dump: on" in l), "?")
        if r.returncode != 0 or not cpu.exists() or not gpu.exists():
            print("FAIL  %-48s the dump failed (%d) %s" % (pattern, r.returncode, r.stderr.strip()[-200:]))
            failures += 1
            continue
        _, _, a = read_ppm(cpu)
        _, _, b = read_ppm(gpu)
        mean, far = compare(a, b)
        ok = mean <= MEAN_MAX and far <= FAR_MAX
        failures += not ok
        print("%s  %-48s %s  mean %.3f  >8 levels %.4f%%" % ("ok  " if ok else "FAIL", pattern, backend, mean, far))
    return failures


def stats(rgb, w, h):
    """Mean brightness inside the lens, and in the four corners (dark)."""
    def mean_box(x0, y0, x1, y1):
        s = n = 0
        for y in range(y0, y1, 4):
            for x in range(x0, x1, 4):
                i = (y * w + x) * 3
                s += rgb[i] + rgb[i + 1] + rgb[i + 2]
                n += 3
        return s / max(1, n)
    inside = mean_box(w // 4, h // 4, w * 3 // 4, h * 3 // 4)
    corners = max(mean_box(0, 0, w // 16, h // 16), mean_box(w - w // 16, 0, w, h // 16),
                  mean_box(0, h - h // 16, w // 16, h), mean_box(w - w // 16, h - h // 16, w, h))
    return inside, corners


def in_app(exe, work, cpu_sources):
    from example_show_runtime import Runtime  # noqa: E402
    tag = "cpu" if cpu_sources else "gpu"
    show = work / ("show-%s.deckboy" % tag)
    show.write_text("update_check\t0\nui_sounds\t0\nui_scale\t1.0\n", encoding="utf-8")
    env = {"DECKBOY_UI_PROFILE": "1"}
    if cpu_sources:
        env["DECKBOY_CPU_SOURCES"] = "1"
    snap = work / ("out-%s.bmp" % tag)
    with Runtime(exe, work / ("run-" + tag), show, env=env) as db:
        db.send("MASTERVOL 0")
        db.send("DECK 1")
        db.send("PATTERN ADD lumia")
        db.send("SELECT 1")
        db.send("OUTPUT SELECT 1")
        db.send("OUTPUT ON")
        db.send("VIDEO 1920X1080")
        time.sleep(1.5)
        db.send("DECK 1")
        db.send("SELECT 1")
        db.send("TAKE")
        time.sleep(6)
        db.send("OUTSNAP %s" % snap)
        time.sleep(1.5)
        log = (work / ("run-" + tag) / "app.log").read_text(errors="replace")
    return snap, log


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--exe", default=str(ROOT / "build/windows/Release/Deckboy.exe"))
    ap.add_argument("--work", default=str(ROOT / "build/gpu-sources"))
    ap.add_argument("--skip-app", action="store_true", help="the offline comparison only")
    ap.add_argument("--only", help="only the offline cases whose pattern starts with this (e.g. sutekh)")
    args = ap.parse_args()
    work = Path(args.work).resolve()
    work.mkdir(parents=True, exist_ok=True)
    exe = str(Path(args.exe).resolve())

    print("offline: --gpu-source-dump against --pattern-dump (960x540)")
    failures = offline(exe, work, args.only)
    if args.skip_app:
        print("gpu sources: %s" % ("FAIL (%d)" % failures if failures else "ok"))
        return 1 if failures else 0

    print("in the app: a Lumia cue on a 1080p output")
    gpu_snap, gpu_log = in_app(exe, work, False)
    cpu_snap, cpu_log = in_app(exe, work, True)

    def expect(cond, label, detail=""):
        nonlocal failures
        failures += not cond
        print(("ok    " if cond else "FAIL  ") + label + ("" if cond or not detail else "  [%s]" % detail))

    expect("gpu-sources: playlist 1 sources made on the card on" in gpu_log, "the source moved to the card")
    gpu_frames = re.findall(r"layer 1 \d+x\d+ /\d+ .*?\((\d+)/120 on gpu\)", gpu_log)
    expect(bool(gpu_frames) and all(int(n) >= 110 for n in gpu_frames[1:] or gpu_frames),
           "the layer was drawn on the GPU", "profile: %s" % gpu_frames[-4:])
    sizes = re.findall(r"layer 1 (\d+)x(\d+) ", gpu_log)
    expect(bool(sizes) and int(sizes[-1][0]) <= 640, "the desk picture is the small one", str(sizes[-1:]))
    expect("sources made on the card on" not in cpu_log, "DECKBOY_CPU_SOURCES=1 keeps it on the CPU")
    # The desk's picture comes back from the card once an output draws it;
    # the CPU traces one only until then.
    desk = re.findall(r"gpu-sources: desk picture (from the card|traced on the CPU)", gpu_log)
    expect(bool(desk) and desk[-1] == "from the card", "the desk's picture comes from the card", str(desk[-3:]))
    for name, snap in (("card", gpu_snap), ("cpu", cpu_snap)):
        expect(snap.exists(), "the %s output was captured" % name)
    if gpu_snap.exists() and cpu_snap.exists():
        gw, gh, g = read_bmp(gpu_snap)
        cw, ch, c = read_bmp(cpu_snap)
        g_in, g_corner = stats(g, gw, gh)
        c_in, c_corner = stats(c, cw, ch)
        print("      inside the lens: card %.1f, cpu %.1f;  darkest corner: card %.1f, cpu %.1f"
              % (g_in, c_in, g_corner, c_corner))
        expect(gw == cw == 1920 and gh == ch == 1080, "both outputs are 1920x1080", "%dx%d %dx%d" % (gw, gh, cw, ch))
        expect(g_in > 4.0, "the card's picture has light in it")
        expect(g_corner < 2.0, "the card's lens is dark at the corners")
        expect(abs(g_in - c_in) <= max(3.0, c_in * 0.35), "card and CPU are about as bright")
    print("gpu sources: %s" % ("FAIL (%d)" % failures if failures else "ok"))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
