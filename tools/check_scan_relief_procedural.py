#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Standalone procedural Scan Relief GPU fixture for main's generator-only ISF.

The newer release-test draft has a separate full imported-luminance gate.
This is not a replacement for it: main does not support imported samplers.
The same original procedural picture/time/extreme-size gates are retained,
and the analytic stripe below independently checks projection displacement
without pretending to consume a texture.
"""
import argparse
import json
from pathlib import Path

from check_isf import ROOT, dump


def check(exe, work, expect):
    work.mkdir(parents=True, exist_ok=True)
    shader = ROOT / "data/shaders/deckboy_scan_relief.fs"
    source = shader.read_text(encoding="utf-8")
    end = source.index("}*/")
    meta = json.loads(source[2:end+1])
    body = source[end+3:]

    def variant(name, stripe_row=None, **values):
        header = json.loads(json.dumps(meta))
        for inp in header["INPUTS"]:
            if inp["NAME"] in values:
                inp["DEFAULT"] = values[inp["NAME"]]
        rendered = body
        if stripe_row is not None:
            # Preserve the exact production projection loop. A one-row
            # analytic height provider makes a synthetic stripe; it tests
            # only the procedural sampler-free contract of this draft.
            start = rendered.index("float heightAt(")
            stop = rendered.index("void main()", start)
            rendered = (rendered[:start] +
                "float heightAt(vec2 uv, float phase) {\n"
                "    return floor(uv.y * 16.0) == " + str(float(stripe_row)) + " ? 1.0 : 0.0;\n"
                "}\n" + rendered[stop:])
        path = work/(name+".fs")
        path.write_text("/*"+json.dumps(header)+"*/"+rendered,encoding="utf-8")
        return path

    def render(name, path, seconds=0, size="320x256"):
        out = work/(name+".ppm")
        if out.exists():
            out.unlink()
        r, backend = dump(exe,path,out,size,seconds)
        ok=r.returncode==0 and backend!="?" and "software" not in backend.lower() and out.exists()
        expect(ok,"Scan Relief "+name+" uses GPU shader ("+backend+")",r.stderr[-400:])
        if not ok:
            return None
        magic,dims,maxval,px=out.read_bytes().split(b"\n",3)
        w,h=map(int,dims.split())
        ok=magic==b"P6" and maxval==b"255" and (w,h)==tuple(map(int,size.split("x"))) and len(px)==w*h*3
        expect(ok,"Scan Relief "+name+" complete raster")
        return (w,h,px) if ok else None

    def bright_row(frame):
        if not frame:
            return None
        w,h,px=frame
        # Scan the centre column; background and dark traces are <50 green.
        hits=[(y,px[(y*w+w//2)*3+1]) for y in range(h) if px[(y*w+w//2)*3+1]>130]
        if not hits:
            return None
        return sum(y*v for y,v in hits)/sum(v for _,v in hits)

    a=render("default",shader)
    b=render("later",shader,2)
    c=render("later_again",shader,2)
    d=render("later_period",shader,10)
    expect(bool(a and b and sum(abs(x-y)>8 for x,y in zip(a[2],b[2]))>len(a[2])//30),
           "Scan Relief moving heightfield visibly changes")
    expect(bool(b and b==c and b==d),"Scan Relief repeat and eight-second loop are bit-identical")
    still=variant("locked",speed=0)
    e=render("locked_start",still)
    f=render("locked_long",still,864000)
    expect(bool(e and e==f),"Scan Relief locked heightfield after ten days is bit-identical")

    # A one-row analytic stripe against black. Same projection at zero
    # and full depth; expected lift remains exactly four row pitches.
    flat=render("stripe_flat",variant("flat",7,depth=0,scanlines=16,speed=0,lineWidth=0.2))
    relief=render("stripe_raised",variant("raised",7,depth=1,scanlines=16,speed=0,lineWidth=0.2))
    other=render("stripe_other",variant("other",9,depth=1,scanlines=16,speed=0,lineWidth=0.2))
    x,y,z=map(bright_row,(flat,relief,other))
    pitch=256*0.84/(16+4)
    expect(x is not None and y is not None and abs((x-y)-4*pitch)<=1.0,
           "Scan Relief analytic height lifts its bright trace exactly four pitches",
           "row centroids %s -> %s, expected %.3f px"%(x,y,4*pitch))
    expect(y is not None and z is not None and abs(abs(y-z)-2*pitch)<=1.0,
           "Scan Relief different analytic stripe moves only its actual bright row",
           "row centroids %s -> %s, expected %.3f px"%(y,z,2*pitch))
    extreme=variant("extreme",depth=1,scanlines=120,lineWidth=0.30,speed=-1)
    for size in ("640x360","320x240","180x320","16x16"):
        frame=render("extreme_"+size,extreme,482.25,size)
        expect(bool(frame and max(frame[2])-min(frame[2])>60),
               "Scan Relief extreme "+size+" remains non-flat")


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("--exe",required=True)
    p.add_argument("--work",required=True)
    a=p.parse_args()
    failures=0
    def expect(ok,label,detail=""):
        nonlocal failures
        failures+=not ok
        print(("ok    " if ok else "FAIL  ")+label+("" if ok or not detail else " ["+detail+"]"))
    check(str(Path(a.exe).resolve()),Path(a.work).resolve(),expect)
    return int(failures!=0)

if __name__=="__main__":
    raise SystemExit(main())
