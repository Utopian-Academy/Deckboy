#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Deckboy Contributors
"""Check an exclusive video OUT in actual presented output pictures.

The 25fps FFV1/777Hz frame barcode and early DEVAMP command sequence are the
prior DEVAMP refinement's exact media and oracle. This separate check does
not claim the agreed/committed-pass diagnostics of that refinement. It tests
ordinary hold and DEVAMP's observable picture, then an explicit end seek and
shortening a held cue. The original DEVAMP gate remains a separate test.
"""
import argparse
import json
import os
from pathlib import Path
import struct
import subprocess
import time

from example_show_runtime import Runtime


def make_clip(path):
    subprocess.run(["ffmpeg", "-hide_banner", "-loglevel", "error", "-y", "-f", "lavfi", "-i",
        "testsrc2=size=64x48:rate=25:duration=3", "-f", "lavfi", "-i",
        "sine=frequency=777:sample_rate=48000:duration=3",
        "-vf", "format=yuv444p,geq=lum='if(lt(Y,8),16+219*mod(floor(N/pow(2,floor(X/8))),2),lum(X,Y))':cb='if(lt(Y,8),128,cb(X,Y))':cr='if(lt(Y,8),128,cr(X,Y))'",
        "-c:v", "ffv1", "-pix_fmt", "yuv444p", "-c:a", "pcm_s16le", str(path)], check=True)


def require(ok, why):
    if not ok:
        raise AssertionError(why)


def frame_number(bmp):
    require(bmp[:2] == b"BM", "not a Windows BMP")
    offset = struct.unpack_from("<I", bmp, 10)[0]
    dib = struct.unpack_from("<I", bmp, 14)[0]
    width, height, planes, bpp, comp = struct.unpack_from("<iiHHI", bmp, 18)
    require((width, height, planes) == (640, 360, 1), f"wrong output raster {width}x{height}")
    # The Linux fixture produces 24-bit BGR. Actual Windows SDL produces a
    # 32-bit BI_BITFIELDS BMP; validate exact RGB masks, not a looser colour
    # or barcode threshold. The original sample centers/thresholds are unchanged.
    rgb24 = (bpp, comp) == (24, 0)
    bitfields32 = (bpp, comp) == (32, 3) and dib >= 56 and struct.unpack_from("<IIII", bmp, 54) == (
        0x00ff0000, 0x0000ff00, 0x000000ff, 0xff000000)
    require(rgb24 or bitfields32, f"unsupported BMP layout {width} {height} {bpp} {comp} {dib}")
    step = bpp // 8
    stride = (width * step + 3) & ~3
    require(len(bmp) >= offset + stride * height, "truncated BMP")
    y = height - 1 - 30
    value = 0
    for bit in range(8):
        x = 80 + 60 * bit + 30
        px = bmp[offset + y*stride + x*step:offset + y*stride + x*step + 3]
        level = sum(px)/3
        require(not 40 < level < 215, f"unreadable frame-ID bit {bit}: {level}")
        value |= (level >= 215) << bit
    return value


def secs(text):
    n = 0.0
    for part in str(text).split(":"):
        n = 60*n + float(part)
    return n


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--exe", type=Path, required=True)
    ap.add_argument("--work", type=Path, required=True)
    a = ap.parse_args()
    work = a.work.resolve()
    work.mkdir(parents=True, exist_ok=False)
    temp = work / "temp"
    temp.mkdir()
    os.environ.update(TEMP=str(temp), TMP=str(temp))
    import tempfile
    tempfile.tempdir = str(temp)
    clip, show = work / "range.mkv", work / "show.deckboy"
    make_clip(clip)
    show.write_text("title\tExclusive OUT picture\nupdate_check\t0\nui_sounds\t0\n", encoding="utf8")
    with (work / "events.jsonl").open("w", encoding="utf8") as log:
        with Runtime(a.exe, work / "run", show, extra=("--import", str(clip))) as db:
            def record(label, value):
                log.write(json.dumps({"mono": time.monotonic(), "event":label,"value":value})+"\n")
                log.flush()
            def command(text):
                reply = db.send(text)
                record("command", {"text":text,"reply":reply})
                return reply
            def deck():
                v = json.loads(db.send("STATUS JSON"))["decks"][0]
                record("status", v)
                return v
            def wait(predicate, desc):
                end=time.monotonic()+15
                while time.monotonic()<end:
                    v=deck()
                    if predicate(v):
                        return v
                    time.sleep(.03)
                raise AssertionError(desc+": never reached expected status")
            def paused_at(out):
                return wait(lambda v: v["status"]=="Paused" and v["active"]==1 and
                    abs(secs(v["position"])-out)<=.05 and abs(secs(v["duration"])-out)<=.05,
                    f"held OUT {out}")
            def capture(label, frame):
                b = db.snapshot(work/(label+".bmp"),output=True).read_bytes()
                seen = frame_number(b)
                record("frame", {"label":label,"expected":frame,"actual":seen})
                require(seen==frame,f"{label}: expected exclusive last frame {frame}, saw {seen}")
                print(f"PASS {label}: frame {seen}",flush=True)
                return b
            for text in ("SELECT 1", "LOOP ON", "HOLDLAST ON", "OUT 1.2", "OUTPUT ON", "VIDEO 640x360", "TAKE"):
                command(text)
            early=wait(lambda v: v["status"]=="Playing" and v["active"]==1,"early take")
            require(secs(early["position"])<.9,"did not observe early request")
            require("ends after this pass" in command("DEVAMP"),"unexpected DEVAMP reply")
            command("OUT 2.0")
            paused_at(2.0)
            time.sleep(.25)
            paused_at(2.0)
            devamp=capture("devamp-extended",49)
            command("LOOP OFF")
            command("TAKE")
            wait(lambda v:v["status"]=="Playing","ordinary take")
            paused_at(2.0)
            ordinary=capture("ordinary",49)
            require(devamp==ordinary,"DEVAMP and ordinary held BMPs differ")
            print("PASS identical held pictures",flush=True)
            # Seek to the exclusive endpoint without moving the transport to a
            # different displayed timestamp. Allow a bounded decoder open once;
            # the snapshot is not retried until it shows the desired value.
            command("SEEK 0.8")
            wait(lambda v:v["status"]=="Paused" and abs(secs(v["position"])-.8)<=.05,"seek inside")
            time.sleep(.5)
            command("SEEK 2.0")
            paused_at(2.0)
            time.sleep(.75)
            capture("seek-exact-out",49)
            command("OUT 2.4")
            command("TAKE")
            wait(lambda v:v["status"]=="Playing","longer take")
            paused_at(2.4)
            capture("held-before-shortening",59)
            command("OUT 2.0")
            paused_at(2.0)
            time.sleep(.75)
            capture("shortened-held-out",49)
    print("Exclusive OUT picture: all cases pass (observable picture, not reserved loop pass gate)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
