#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Real Desk output acceptance for the opt-in GPU luminance matte.
OUTSNAP is a test observer, not part of the effect's rendering algorithm.
No throughput or physical-device claim; fail instead of accepting fallback.
"""
import argparse
import binascii
import json
import os
import sys
import struct
import shutil
import time
import zlib
from pathlib import Path
from check_isf import read_bmp
from example_show_runtime import Runtime

p=argparse.ArgumentParser()
p.add_argument("--exe",required=True,type=Path)
p.add_argument("--work",required=True,type=Path)
a=p.parse_args()
work=a.work.resolve()
work.mkdir(parents=True,exist_ok=False)
env={"DECKBOY_OUTPUT_RENDERER":"gpu","DECKBOY_CPU_TRANSITIONS":None}
virtual=sys.platform.startswith("linux") and os.environ.get("SDL_VIDEODRIVER")=="offscreen"
def set_raster(db):
    db.commands("OUTPUT SELECT 1","OUTPUT ON","VIDEO 640X360")
    time.sleep(1.5)
    if virtual and json.loads(db.send("STATUS JSON"))["outputs"][0]["fullscreen"]:
        db.send("FULLSCREEN")
        end=time.monotonic()+5
        while json.loads(db.send("STATUS JSON"))["outputs"][0]["fullscreen"] and time.monotonic()<end:time.sleep(.1)
        assert not json.loads(db.send("STATUS JSON"))["outputs"][0]["fullscreen"],"virtual output failed to leave fullscreen"
        time.sleep(1.5)
# Source files are pure red and blue. The exact independent ordinary
# CUT from this decoder/compositor produces red=254, blue=255; assert
# both controls before asserting any matte pixel, never use tolerance.
redInput=(255,0,0);red=(254,0,0);blue=(0,0,255)
def ppm(name, rgb):
    path=work/name
    path.write_bytes(b"P6\n320 180\n255\n"+bytes(rgb)*(320*180))
    return path
old=ppm("red.ppm",redInput);new=ppm("blue.ppm",blue)
portrait=work/"portrait.ppm"
portrait.write_bytes(b"P6\n100 300\n255\n"+bytes(redInput)*(100*300))
def chunk(kind,content):
    return struct.pack(">I",len(content))+kind+content+struct.pack(">I",binascii.crc32(kind+content)&0xffffffff)
show=work/"show.deckboy"
show.write_text("update_check\t0\nui_sounds\t0\n")
mask=work/"mask.png"
black=b"\x00\x00\x00\xff";white=b"\xff\xff\xff\xff"
mask.write_bytes(b"\x89PNG\r\n\x1a\n"+chunk(b"IHDR",struct.pack(">IIBBBBB",2,2,8,6,0,0,0))+
                 chunk(b"IDAT",zlib.compress((b"\0"+black+white)*2))+chunk(b"IEND",b""))
field=work/"field.fs"
field.write_text('/*{"ISFVSN":"2","INPUTS":[]}*/\nvoid main(){ float x=step(0.5,isf_FragNormCoord.x); if(TIME>3.0) x=1.0-x; gl_FragColor=vec4(x,x,x,1.0); }\n')
def colors(db,name,xs=(20,220,420,620)):
    w,h,px=read_bmp(db.snapshot(work/(name+".bmp"),output=True))
    assert (w,h)==(640,360),(w,h)
    def at(x,y):
        k=(y*w+x)*3;return tuple(px[k:k+3])
    return tuple(at(x,h//2) for x in xs)
def expect(db,name,wanted,xs=(20,220,420,620)):
    end=time.monotonic()+12
    while True:
        got=colors(db,name,xs)
        if got==wanted:
            print("PASS",name,got,flush=True);return
        if time.monotonic()>end:raise AssertionError((name,wanted,got))
        time.sleep(.2)
def base(db):
    db.commands("TRANSITION 0","SELECT 1","TAKE")
    expect(db,"base",(red,)*4)
def take(db):
    db.commands("TRANSITION 8","SELECT 2","TAKE")
    time.sleep(1.4)
    db.send("TBAR HOLD")
def end(db):
    db.send("TBAR CUT")
    expect(db,"end",(blue,)*4)
with Runtime(a.exe,work/"gpu",show,extra=("--import",str(old),"--import",str(new),"--import",str(portrait)),env=env,visible=virtual) as db:
    db.commands("MASTERVOL 0","DECK 1")
    set_raster(db)
    db.commands("TRANSITION 0","SELECT 2","TAKE")
    expect(db,"blue-cut-control",(blue,)*4)
    base(db)
    db.commands("SELECT 2","MATTE LOAD "+str(mask),"MATTE FEATHER 0","MATTE LAYOUT FIT","MATTE INVERT OFF")
    status=db.send("MATTE STATUS")
    assert "ready" in status,status
    try:db.send("MATTE LOAD "+str(work/"absent.png"))
    except RuntimeError:pass
    else:raise AssertionError("missing matte accepted")
    assert db.send("MATTE STATUS")==status,"failed asset replaced existing matte"
    try:db.send("MATTE FEATHER nan")
    except RuntimeError:pass
    else:raise AssertionError("nonfinite feather accepted")
    take(db);expect(db,"fit",(blue,blue,red,blue));end(db)
    base(db);db.commands("SELECT 2","MATTE LAYOUT FILL");take(db)
    expect(db,"fill",(blue,blue,red,red));end(db)
    base(db);db.commands("SELECT 2","MATTE LAYOUT STRETCH","MATTE INVERT ON");take(db)
    expect(db,"invert",(red,red,blue,blue));end(db)
    base(db);db.commands("SELECT 2","MATTE LOAD "+str(field),"MATTE INVERT OFF");take(db)
    expect(db,"gpu-generated-field",(blue,blue,red,red))
    time.sleep(2)
    expect(db,"held-field-clock",(blue,blue,red,red))
    db.send("TBAR RUN");time.sleep(2.0);db.send("TBAR HOLD")
    expect(db,"animated-field-clock",(red,red,blue,blue));end(db)
    db.commands("TRANSITION 0","SELECT 3","SCALEMODE FIT","TAKE")
    expect(db,"portrait-letterbox",((0,0,0),red,(0,0,0)),(20,320,620))
    db.commands("SELECT 2","MATTE LOAD "+str(mask),"MATTE LAYOUT FIT")
    take(db);expect(db,"actual-output-mask-on-letterbox",(blue,blue,red,(0,0,0),blue),(20,220,340,420,620));end(db)
    base(db);db.commands("SELECT 2","MATTE BUILTIN","MATTE LAYOUT STRETCH","TRANSITION 3","TAKE")
    time.sleep(1.3);db.send("TBAR HOLD")
    w,h,px=read_bmp(db.snapshot(work/"builtin-held.bmp",output=True))
    palette={tuple(px[i:i+3]) for i in range(0,len(px),3)}
    assert (w,h)==(640,360) and palette=={red,blue},palette
    time.sleep(.6)
    assert read_bmp(db.snapshot(work/"builtin-held-again.bmp",output=True))==(w,h,px),"held built-in field moved"
    db.send("TBAR RUN")
    expect(db,"builtin-natural-end",(blue,)*4)
    print("PASS actual animated built-in, stable hold, natural endpoint",flush=True)
    base(db);db.commands("SELECT 2","MATTE LOAD project://mask.png","MATTE LAYOUT FIT")
    saved=db.saved()
    assert "cue_matte\tproject://mask.png" in saved
log=(work/"gpu/app.log").read_text(errors="replace")
assert log.count("matte-gpu deck=")>=6 and "matte-fallback" not in log,log[-4000:]
with Runtime(a.exe,work/"reopen",show,env=env,visible=virtual) as db:
    set_raster(db)
    base(db);db.send("SELECT 2")
    assert "ready" in db.send("MATTE STATUS")
    take(db);expect(db,"reopened",(blue,blue,red,blue));end(db)
relocated=work/"relocated show";relocated.mkdir()
moved=relocated/"show.deckboy";shutil.copyfile(show,moved);shutil.move(mask,relocated/"mask.png")
assert not mask.exists()
with Runtime(a.exe,work/"relocated",moved,env=env,visible=virtual) as db:
    set_raster(db)
    base(db);db.send("SELECT 2")
    assert "ready" in db.send("MATTE STATUS")
    take(db);expect(db,"relocated-original-mask-deleted",(blue,blue,red,blue));end(db)
with Runtime(a.exe,work/"cpu-fallback",moved,env=dict(env,DECKBOY_CPU_TRANSITIONS="1"),visible=virtual) as db:
    set_raster(db)
    base(db);take(db)
    got=colors(db,"fallback")
    assert got.count(got[0])==4 and got[0][0]>0 and got[0][2]>0 and got[0][1]==0,got
    end(db)
log=(work/"cpu-fallback/app.log").read_text(errors="replace")
assert "matte-fallback" in log and "matte-gpu deck=" not in log
print("PASS forced GPU unavailable: ordinary dissolve, no matte compute")
print("11 actual Desk picture cases plus rollback, nonfinite rejection and persisted source")
