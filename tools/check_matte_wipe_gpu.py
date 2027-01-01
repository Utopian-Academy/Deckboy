#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Isolated actual ISF GPU diagnostic, NOT production transition integration.

Render integer luma-key/retained-alpha values as three opaque diagnostic
bytes. Compare each pixel against the C++ matte reference, including odd-raster
centre ties, transparent RGBA, hard/feathered/inverted endpoints, distinct and
repeated procedural matte moments. Uses actual existing ISF compiler/runtime,
not the future two-texture transition entrypoint.
"""
import argparse
from pathlib import Path
import struct
import subprocess
import zlib

p=argparse.ArgumentParser(description=__doc__.splitlines()[0])
p.add_argument("--exe",required=True,type=Path)
p.add_argument("--reference",required=True,type=Path)
p.add_argument("--work",required=True,type=Path)
a=p.parse_args()
work=a.work.resolve()
work.mkdir(parents=True,exist_ok=False)
W,H,MW,MH=7,5,3,2

def png(path,w,h,rgba):
    def chunk(tag,data):
        return struct.pack(">I",len(data))+tag+data+struct.pack(">I",zlib.crc32(tag+data)&0xffffffff)
    pixels=b"".join(b"\0"+rgba[y*w*4:(y+1)*w*4] for y in range(h))
    path.write_bytes(b"\x89PNG\r\n\x1a\n"+chunk(b"IHDR",struct.pack(">IIBBBBB",w,h,8,6,0,0,0))+
                     chunk(b"IDAT",zlib.compress(pixels))+chunk(b"IEND",b""))

old=bytes(c for y in range(H) for x in range(W) for c in
          ((x*37+y*53)%256,(x*17+y*71)%256,(x*91+y*13)%256,(0,1,63,128,254,255)[(x+y*2)%6]))
matte=bytes(c for px in ((0,0,0,255),(255,0,0,255),(0,255,0,128),
                          (255,255,255,0),(0,0,255,255),(255,255,255,255)) for c in px)
(work/"old.rgba").write_bytes(old)
(work/"matte.rgba").write_bytes(matte)
png(work/"old.png",W,H,old)
png(work/"matte.png",MW,MH,matte)

# A prototype kernel written independently from the scalar math. Existing
# ISF imported samplers are bottom-first, so translate the *top-first*
# nearest-centre tie convention explicitly before texelFetch.
shader = """/*{
"DESCRIPTION":"Original matte transition sample diagnostic",
"IMPORTED":{"oldPic":{"PATH":"old.png"},"maskPic":{"PATH":"matte.png"}}
}*/
uint sampleCentre(uint p,uint w,uint mw) {
    return min(mw-1u,((2u*p+1u)*mw)/(2u*w));
}
uint key16(uvec4 m) {
    uint luma=(13933u*m.r+46871u*m.g+4731u*m.b+127u)/255u;
    uint black=(luma*m.a+127u)/255u;
    return REVERSE != 0 ? 65535u-black : black;
}
uint keepAlpha(uint oldA,uint k) {
    if (PHASE==0) return oldA;
    if (PHASE==2) return 0u;
    int delta=int(k)-CUTOFF;
    if (FEATHER==0) return delta>=0 ? oldA : 0u;
    int span=2*FEATHER;
    int kept=clamp(delta+FEATHER,0,span);
    return uint((int(oldA)*kept+span/2)/span);
}
void main() {
    ivec2 sz=textureSize(oldPic,0), ms=textureSize(maskPic,0);
    ivec2 pos=ivec2(gl_FragCoord.xy);
    uint mx=sampleCentre(uint(pos.x),uint(sz.x),uint(ms.x));
    uint my=sampleCentre(uint(sz.y-1-pos.y),uint(sz.y),uint(ms.y));
    uvec4 o=uvec4(texelFetch(oldPic,pos,0)*255.0+0.5);
    uvec4 m=uvec4(texelFetch(maskPic,ivec2(int(mx),ms.y-1-int(my)),0)*255.0+0.5);
    if (SEED>=0) {
      uint s=uint(SEED);
      m=uvec4((mx*87u+my*47u+s*31u)%256u,
              (mx*27u+my*111u+s*53u)%256u,
              (mx*83u+my*23u+s*19u)%256u,
              (mx+my+s)%3u==0u?64u:255u);
    }
    uint k=key16(m);
    o.a=keepAlpha(o.a,k);
    uvec3 proof=CHANNEL==0 ? uvec3(o.a,k>>8,k&255u) : o.rgb;
    gl_FragColor=vec4(vec3(proof)/255.0,1.0);
}
"""
cases=[
    ("start",0,.5,0,-1,0),("end",1,.5,0,-1,0),
    ("hard",.5,0,0,-1,0),("soft",.5,.15,0,-1,0),
    ("inverse",.5,.15,1,-1,0),("wide",.31,.5,0,-1,0),
    ("rgb-unchanged",.7,.15,0,-1,1),
    ("generated-A",.43,.1,0,3,0),("generated-B",.43,.1,0,4,0),
    ("generated-A-repeat",.43,.1,0,3,0)
]
def read_ppm(path):
    # PPM binary pixels can start with whitespace; split exactly three header
    # newlines, never strip or tokenize binary data.
    magic,shape,maxv,pixels=path.read_bytes().split(b"\n",3)
    if (magic,shape,maxv)!=(b"P6",b"7 5",b"255"):
        raise AssertionError((magic,shape,maxv))
    if len(pixels)!=W*H*3: raise AssertionError(len(pixels))
    return pixels
answers={}
for name,progress,feather,inv,seed,channel in cases:
    ref=work/(name+".ref.ppm")
    result=subprocess.run([str(a.reference.resolve()),str(work/"old.rgba"),str(work/"matte.rgba"),
                           str(ref),str(progress),str(feather),str(inv),str(seed),str(channel)],
                          check=True,capture_output=True,text=True)
    cut,half,phase=map(int,result.stdout.split())
    s=shader
    for token,value in (("CUTOFF",cut),("FEATHER",half),("PHASE",phase),("REVERSE",inv),
                        ("SEED",seed),("CHANNEL",channel)):
        s=s.replace(token,"("+str(value)+")")
    src=work/(name+".fs"); src.write_text(s)
    out=work/(name+".gpu.ppm")
    run=subprocess.run([str(a.exe.resolve()),"--gpu-source-dump","isf:"+str(src),
                        str(out),f"{W}x{H}","2"],capture_output=True,text=True,timeout=90)
    (work/(name+".log")).write_text(run.stdout+run.stderr)
    if run.returncode or "gpu-source-dump: on" not in run.stdout:
        raise RuntimeError(name+": "+run.stdout+run.stderr)
    got,expected=read_ppm(out),read_ppm(ref)
    if got!=expected:
        mismatches=[(i//3,i%3,x,y) for i,(x,y) in enumerate(zip(got,expected)) if x!=y]
        raise AssertionError(f"{name}: {len(mismatches)} byte mismatches: {mismatches[:12]}")
    answers[name]=got
    print(f"PASS {name}: 35 pixels/105 bytes exact",flush=True)
assert answers["generated-A"]==answers["generated-A-repeat"] and answers["generated-A"]!=answers["generated-B"]
print(f"{len(cases)}/{len(cases)} actual ISF GPU diagnostic cases passed; repeated generated matte sample exact")
