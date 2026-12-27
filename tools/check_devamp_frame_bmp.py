#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Pure frame-ID fixture format regression; no app or altered pixel gates."""
import struct
from check_devamp_seam import frame_number


def raster(step, value):
    width,height=640,360
    dib=40 if step==3 else 124
    offset=14+dib
    stride=(width*step+3)&~3
    data=bytearray(offset+height*stride)
    data[:2]=b"BM"
    struct.pack_into("<I",data,2,len(data))
    struct.pack_into("<II",data,10,offset,dib)
    struct.pack_into("<iiHHI",data,18,width,height,1,step*8,0 if step==3 else 3)
    if step==4:struct.pack_into("<IIII",data,54,0xff0000,0xff00,0xff,0xff000000)
    for bit in range(8):
        x=80+60*bit+30
        at=offset+(height-1-30)*stride+x*step
        data[at:at+3]=bytes([255 if value&(1<<bit) else 0]*3)
    return data


def reject(bmp,why):
    try:frame_number(bmp)
    except AssertionError:print("ok",why)
    else:raise AssertionError("invalid bitmap accepted: "+why)


for n in (0,49,255):
    assert frame_number(raster(3,n))==n
    assert frame_number(raster(4,n))==n
print("ok original 24-bit and exact 32-bit frame IDs match all bits")
bad=raster(4,49);struct.pack_into("<I",bad,54,0xff)
reject(bad,"wrong bitfield masks")
bad=raster(4,49);bad.pop()
reject(bad,"truncated pixel data")
bad=raster(4,49);at=138+(360-1-30)*640*4+(80+30)*4;bad[at:at+3]=b"\x80\x80\x80"
reject(bad,"same unreadable intermediate bit threshold")
print("DEVAMP BMP fixture 4/4 checks passed")
