#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Actual Deckboy Flow Mosh FX entry point, cue persistence and output snapshots.

Uses only original synthetic silent video. Requires a real GPU backend (software
Vulkan accepted for correctness only) and an in-process decoder.
"""
import argparse
import json
import os
from pathlib import Path
import struct
import subprocess
import sys
import time

from example_show_runtime import Runtime


def require(ok, message):
    if not ok:
        raise AssertionError(message)
    print("ok", message, flush=True)


def make_clip(path, coloured):
    # Synthetic nonperiodic moving luma texture. First 1.5 s distinctly red;
    # the same moving structure then becomes grayscale in the source. Only a
    # genuinely persistent mosh can retain the old chroma in that second part.
    w,h,fps=160,90,12
    proc=subprocess.Popen(["ffmpeg","-v","error","-y","-f","rawvideo","-pixel_format","rgb24",
        "-video_size",f"{w}x{h}","-framerate",str(fps),"-i","-","-an","-c:v","ffv1","-pix_fmt","bgr0",
        "-threads","1",str(path)],stdin=subprocess.PIPE)
    try:
        for n in range(72):
            b=bytearray(w*h*3)
            shift=(max(0,n-18)*2)%28
            for y in range(5,h-5):
                for x in range(5,w-5):
                    xx=x-shift
                    if not 8<=xx<w-8:continue
                    v=40+((xx*19+y*13+((xx//9)*(y//11))*27)&127)
                    at=(y*w+x)*3
                    if coloured and n<18:
                        b[at:at+3]=bytes((min(255,v+70),max(0,v-21),max(0,v-2)))
                    else:
                        b[at:at+3]=bytes((v,v,v))
            proc.stdin.write(b)
        proc.stdin.close()
        if proc.wait():
            raise RuntimeError("ffmpeg synthetic fixture failed")
    finally:
        if proc.poll() is None:
            proc.kill()
            proc.wait()


def raster(path):
    # SDL saves either exact BGR BI_RGB or BGRA BI_BITFIELDS. No loose image
    # masks: wrong channel order must not pass a chroma assertion.
    b=path.read_bytes()
    if b[:2]!=b"BM" or len(b)<54:raise AssertionError("not a BMP")
    off,=struct.unpack_from("<I",b,10)
    w,h,planes,bits,comp=struct.unpack_from("<iiHHI",b,18)
    if planes!=1 or w<=0 or h==0:raise AssertionError("invalid BMP raster")
    if (bits,comp)==(24,0): step=3
    elif (bits,comp)==(32,3) and off>=66 and struct.unpack_from("<III",b,54)==(0xff0000,0xff00,0xff):step=4
    else:raise AssertionError("invalid BMP colour layout")
    stride=(w*step+3)&~3
    if len(b)<off+abs(h)*stride:raise AssertionError("truncated BMP")
    result=bytearray()
    for y in range(abs(h)):
        row=(abs(h)-1-y) if h>0 else y
        raw=b[off+row*stride:off+row*stride+w*step]
        for x in range(0,len(raw),step):result.extend((raw[x+2],raw[x+1],raw[x]))
    return w,abs(h),bytes(result)


def chroma(frame):
    w,h,p=frame
    # Skip matte edges: average color distance over actual central picture.
    chromatic=seen=0
    for y in range(h//4,h*3//4):
        for x in range(w//4,w*3//4):
            i=(y*w+x)*3
            q=p[i:i+3]
            if max(q)>35:
                seen+=1;chromatic+=max(q)-min(q)>12
    if not seen:raise AssertionError("output silent/black, invalid chroma comparison")
    return chromatic/seen


def status(db):
    return json.loads(db.send("STATUS JSON"))


def deck(db):
    return status(db)["decks"][0]


def time_seconds(t):
    parts=str(t).split(":")
    return sum(float(p)*60**i for i,p in enumerate(reversed(parts)))


def wait_for(db,pred,desc):
    end=time.monotonic()+12
    while time.monotonic()<end:
        s=deck(db)
        if pred(s): return s
        time.sleep(.07)
    raise AssertionError(desc+": "+str(deck(db)))


def set_raster(db, virtual):
    db.send("OUTPUT SELECT 1")
    db.send("OUTPUT ON")
    db.send("VIDEO 640X360")
    time.sleep(.5)
    if virtual and status(db)["outputs"][0]["fullscreen"]:
        db.send("FULLSCREEN")
        end=time.monotonic()+5
        while status(db)["outputs"][0]["fullscreen"] and time.monotonic()<end: time.sleep(.1)
        require(not status(db)["outputs"][0]["fullscreen"],"offscreen virtual output has requested windowed raster")
        time.sleep(.5)


def configure(db,index):
    db.send(f"SELECT {index}")
    db.send("FX ADD flow_mosh 1")
    require("flow_mosh" in db.send("FX LIST"),"remote FX ADD registers GPU Flow Mosh")
    for letter,v in [("A",1),("B",0),("C",0),("D",.75),("E",0),("F",0)]:
        reply=db.send(f"FX PARAM 1 {letter} {v}")
        require(" = " in reply,f"actual FX PARAM {letter} edit accepted")


def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--exe",required=True,type=Path)
    ap.add_argument("--work",required=True,type=Path)
    a=ap.parse_args()
    work=a.work.resolve();work.mkdir(parents=True,exist_ok=False)
    clip=work/"moving-colour-then-grey.mkv";gray=work/"always-grey.mkv"
    make_clip(clip,True);make_clip(gray,False)
    show=work/"show.deckboy";show.write_text("title\tFlow Mosh entry point\nupdate_check\t0\nui_sounds\t0\n")
    virtual=sys.platform.startswith("linux") and os.environ.get("SDL_VIDEODRIVER")=="offscreen"
    with Runtime(a.exe,work/"run",show,extra=("--import",str(clip),"--import",str(gray)),visible=virtual) as db:
        db.send("MASTERVOL 0");db.send("DECK 1")
        configure(db,1);configure(db,2)
        set_raster(db,virtual)
        db.send("DECK 1");db.send("SELECT 1");db.send("TAKE")
        s=wait_for(db,lambda q:q.get("fxGpu") and q.get("fxGpuRequired") and time_seconds(q.get("position",0))>=2,
                   "GPU Flow Mosh not active on moving grayscale part")
        require(s["fxGpu"] and s["fxGpuRequired"],"actual app reports required GPU path active")
        db.send("PAUSE");time.sleep(.5)
        wet=raster(db.snapshot(work/"moshed.bmp",output=True))
        require(wet[:2]==(640,360),"real requested program output dimensions")
        c=chroma(wet);print("held chromatic fraction",c,flush=True)
        require(c>.10,"retained old chroma visible on the grayscale source")
        time.sleep(.3)
        wet2=raster(db.snapshot(work/"moshed-paused.bmp",output=True))
        require(wet==wet2,"paused output does not independently advance feedback")
        db.send("FX PARAM 1 C 1");time.sleep(.65)
        fresh=raster(db.snapshot(work/"refresh.bmp",output=True))
        d=chroma(fresh);print("refreshed chromatic fraction",d,flush=True)
        require(d<.02,"explicit refresh returns the real grayscale source")
        db.send("FX PARAM 1 C 0")
        db.send("SELECT 2");db.send("TAKE")
        wait_for(db,lambda q:q.get("fxGpu") and q.get("fxGpuRequired") and time_seconds(q.get("position",0))>.5,
                 "second cue not GPU-active")
        db.send("PAUSE");time.sleep(.4)
        new=raster(db.snapshot(work/"second-cue.bmp",output=True))
        require(chroma(new)<.02,"a new grayscale cue never inherits prior cue's colors")
        db.snapshot(work/"inspector.bmp")
        db.send("SELECT 1")
        db.send("FX MOSHOP 1 RACK 1 0.5")
        db.send("FX MOSHRACK 1 PRESET 30")
        rack_record="MR1,0,44,66,0.55,0.35,0.25,0,1,0.3"
        db.send("FX MOSHRACK 1 SET "+rack_record)
        def matches_record(reply):
            return "MR1,0,44,66," in reply and all(abs(float(a)-float(b))<1e-6 for a,b in zip(reply.split("MR1,")[1].split(",")[3:],rack_record.split(",")[4:]))
        require(matches_record(db.send("FX MOSHRACK 1")),"rack record returned by remote control")
        try:
            db.send("FX MOSHRACK 1 SET MR1,broken")
            raise AssertionError("invalid rack record accepted")
        except RuntimeError:
            pass
        require(matches_record(db.send("FX MOSHRACK 1")),"bad rack record does not mutate settings")
        db.send("TAKE")
        wait_for(db,lambda q:q.get("fxGpu") and time_seconds(q.get("position",0))>.5,
                 "rack not active on actual GPU output")
        require(True,"rack runs on actual program output")
        save=db.saved()
        require(save.count("flow_mosh")>=2,"saved show contains both named effect cues")
    with Runtime(a.exe,work/"reopen",show,visible=virtual) as db:
        db.send("DECK 1");db.send("SELECT 1")
        require("flow_mosh" in db.send("FX LIST"),"saved show reopens with Flow Mosh cue")
        require(matches_record(db.send("FX MOSHRACK 1")),"rack settings survive project reopen")
        db.send("SELECT 2")
        require("flow_mosh" in db.send("FX LIST"),"second saved cue reopens with Flow Mosh")
    return 0


if __name__=="__main__":
    raise SystemExit(main())
