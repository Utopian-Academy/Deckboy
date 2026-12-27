#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Actual native GPU tests for the original Beam Lab ISF generator."""
import argparse
import json
from pathlib import Path

from check_isf import ROOT, dump


def check(exe, work, expect):
    work.mkdir(parents=True, exist_ok=True)
    shader = ROOT / "data/shaders/deckboy_beam_lab.fs"
    source = shader.read_text(encoding="utf-8")
    end = source.index("}*/")
    header = json.loads(source[2:end+1])
    body = source[end+3:]

    def variant(name, **values):
        meta = json.loads(json.dumps(header))
        for inp in meta["INPUTS"]:
            if inp["NAME"] in values:
                inp["DEFAULT"] = values[inp["NAME"]]
        path = work / (name + ".fs")
        path.write_text("/*" + json.dumps(meta) + "*/" + body, encoding="utf-8")
        return path

    def render(name, shader_path, size="320x180", time=0):
        out = work / (name + ".ppm")
        if out.exists():
            out.unlink()
        result, backend = dump(exe, shader_path, out, size, time)
        ok = result.returncode == 0 and backend != "?" and "software" not in backend.lower() and out.exists()
        expect(ok, "Beam Lab " + name + " uses GPU shader (" + backend + ")", result.stderr[-400:])
        if not ok:
            return b""
        # The actual writer emits exactly three header lines; never strip
        # whitespace-valued bytes from the binary pixel payload.
        magic, dims, maxval, pixels = out.read_bytes().split(b"\n", 3)
        w, h = map(int, dims.split())
        expect(magic == b"P6" and maxval == b"255", "Beam Lab " + name + " PPM header")
        expect((w,h) == tuple(map(int,size.split("x"))) and len(pixels) == w*h*3,
               "Beam Lab " + name + " full raster")
        return pixels

    def differs(a, b, threshold=8):
        return bool(a and b and len(a)==len(b) and
                    sum(abs(x-y)>threshold for x,y in zip(a,b)) > len(a)//20)

    still = variant("locked", speed=0)
    a = render("locked_zero", still)
    b = render("locked_long", still, time=864000)
    expect(bool(a and a==b), "Beam Lab locked field is bit-identical after ten days")
    moving = render("default_zero", shader)
    later = render("default_two", shader, time=2)
    repeated = render("default_two_again", shader, time=2)
    periodic = render("default_ten", shader, time=10)
    expect(differs(moving,later), "Beam Lab oscillator really shifts the raster")
    expect(bool(later and later==repeated), "Beam Lab repeated cue time is bit-identical")
    expect(bool(later and later==periodic), "Beam Lab exact eight-second period")
    reverse = render("reverse_two", variant("reverse", speed=-0.125), time=2)
    forward = render("forward_six", shader, time=6)
    expect(bool(reverse and forward and len(reverse)==len(forward) and
                max(abs(x-y) for x,y in zip(reverse,forward))<=1),
           "Beam Lab negative slip follows the same oscillator backwards")
    # With undriven coils, time must not change geometry at all.
    neutral = variant("neutral", coilX=0, coilY=0, twist=0)
    n = render("neutral_zero", neutral)
    n2 = render("neutral_two", neutral, time=2)
    expect(bool(n and n==n2), "Beam Lab undriven coils preserve geometry")
    for key in ("coilX","coilY","twist"):
        p = render(key, variant("only_"+key, **dict({"coilX":0,"coilY":0,"twist":0}, **{key:0.85})), time=2)
        expect(differs(n,p), "Beam Lab independent " + key + " visibly deflects")
    extreme = variant("extreme", coilX=-1, coilY=1, twist=-1, scanlines=480, glow=1, speed=-1)
    for size in ("640x360","320x240","180x320","16x16"):
        pixels = render("extreme_"+size, extreme, size, time=482.25)
        expect(bool(pixels and max(pixels)-min(pixels)>60),
               "Beam Lab extreme "+size+" remains a non-flat picture")


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("--exe", required=True)
    p.add_argument("--work", required=True)
    args=p.parse_args()
    fails=0
    def expect(ok,label,detail=""):
        nonlocal fails
        fails += not ok
        print(("ok    " if ok else "FAIL  ")+label+("" if ok or not detail else " ["+detail+"]"))
    check(str(Path(args.exe).resolve()),Path(args.work).resolve(),expect)
    return int(fails!=0)


if __name__=="__main__":
    raise SystemExit(main())
