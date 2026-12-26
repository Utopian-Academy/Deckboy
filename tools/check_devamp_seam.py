#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Actual Desk DEVAMP transport: early exit and already-buffered later seam.

Requires an in-process libav-enabled Desk executable. The late case pauses
and seeks near the end before requesting DEVAMP, waiting for a real worker
reservation rather than guessing from wall-clock sleeps. It verifies that
only the agreed pass plays, even when the requested pass was already queued.
The linked native loop-region decoder test checks exact PCM and pixels.
"""
import argparse
from contextlib import nullcontext
from pathlib import Path
import re
import subprocess
import struct
import tempfile
import time

from example_show_runtime import Runtime


def make_clip(path, seconds):
    subprocess.run(["ffmpeg", "-hide_banner", "-loglevel", "error", "-y", "-f", "lavfi", "-i",
                    f"testsrc2=size=64x48:rate=25:duration={seconds}", "-f", "lavfi", "-i",
                    f"sine=frequency=777:sample_rate=48000:duration={seconds}",
                    "-vf", "format=yuv444p,geq=lum='if(lt(Y,8),16+219*mod(floor(N/pow(2,floor(X/8))),2),lum(X,Y))':cb='if(lt(Y,8),128,cb(X,Y))':cr='if(lt(Y,8),128,cr(X,Y))'",
                    "-c:v", "ffv1", "-pix_fmt", "yuv444p", "-c:a", "pcm_s16le", str(path)], check=True)


def frame_number(bmp):
    # 64x48 source fitted into a 640x360 output. Eight equal-width binary
    # luminance bars across its top identify every frame; sample their
    # centers, away from scale-filter edges and the left/right letterbox.
    if len(bmp) < 54 or bmp[:2] != b"BM":
        raise AssertionError("truncated or non-BMP output")
    offset, dib_size = struct.unpack_from("<II", bmp, 10)
    width, height, planes, bpp, comp = struct.unpack_from("<iiHHI", bmp, 18)
    invalid = (width, height, planes) != (640, 360, 1) or dib_size < 40 or offset < 14 + dib_size
    # SDL's Vulkan-capable renderer saves an exact 32-bit BGRA BI_BITFIELDS
    # raster instead of the old 24-bit BGR BI_RGB. Accept only those known
    # byte layouts, not an arbitrary mask/colour conversion. The marker and
    # whole-picture equality gates below are unchanged.
    if (bpp, comp) == (24, 0):
        step = 3
    elif (bpp, comp) == (32, 3) and offset >= 66 and len(bmp) >= 66 and \
            struct.unpack_from("<III", bmp, 54) == (0x00ff0000, 0x0000ff00, 0x000000ff):
        step = 4
    else:
        invalid = True
        step = 0
    if invalid:
        raise AssertionError(f"unexpected output BMP layout: {width} {height} {planes} {bpp} {comp}")
    stride = (width * step + 3) & ~3
    if len(bmp) < offset + height * stride:
        raise AssertionError("truncated output raster")
    sample_y = height - 1 - 30
    result = 0
    for bit in range(8):
        x = 80 + 60 * bit + 30
        at = offset + sample_y * stride + x * step
        px = bmp[at:at + 3]
        level = sum(px) / 3
        if 40 < level < 215:
            raise AssertionError(f"unreadable frame-ID bit {bit} with level {level}")
        result |= (level >= 215) << bit
    return result

def state(db):
    line = next((s for s in db.send("STATUS").splitlines() if s.startswith("DECK 1 ")), "")
    nums = dict((k, int(v)) for k, v in re.findall(r"\b(inproc_decode|loop_pass|loop_buffered_pass|devamp_exit_pass)=(\d+)", line))
    status = re.search(r"\bstatus=(\w+)", line)
    if len(nums) != 4 or not status:
        raise AssertionError("DEVAMP diagnostics unavailable: " + line)
    return nums, status.group(1)


def wait_for(db, predicate, desc):
    deadline = time.monotonic() + 15
    while time.monotonic() < deadline:
        values, status = state(db)
        if predicate(values, status):
            return values, status
        time.sleep(.03)
    raise AssertionError(f"{desc}: {state(db)}")


def require(cond, message):
    if not cond:
        raise AssertionError(message)


def finished_on(db, expected):
    values, status = wait_for(db, lambda v, s: s in ("Paused", "Stopped"), "agreed exit did not finish")
    require(status == "Paused", "hold-last should leave final picture")
    require(values["loop_pass"] == expected, f"expected exit pass {expected}, got {values}")
    # A held last frame is not a new loop; no hidden reservation may advance.
    time.sleep(.25)
    require(state(db)[0]["loop_pass"] == expected, "finished cue started another pass")


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--exe", required=True, type=Path)
    ap.add_argument("--work-dir", type=Path, help="new folder to keep actual BMPs and app logs")
    args = ap.parse_args()
    if args.work_dir:
        args.work_dir.mkdir(parents=True, exist_ok=False)
    context = nullcontext(str(args.work_dir.resolve())) if args.work_dir else tempfile.TemporaryDirectory(prefix="deckboy-devamp-seam-")
    with context as folder:
        work = Path(folder)
        early, late, sound = work / "early.mkv", work / "late.mkv", work / "sound.wav"
        make_clip(early, 3)
        make_clip(late, .8)
        subprocess.run(["ffmpeg", "-v", "error", "-y", "-f", "lavfi", "-i",
                        "sine=frequency=777:sample_rate=48000:duration=0.8", "-c:a", "pcm_s16le", str(sound)], check=True)
        show = work / "show.deckboy"
        show.write_text("title\tDEVAMP exact seam\nupdate_check\t0\nui_sounds\t0\n", encoding="utf8")
        with Runtime(args.exe, work / "run", show, extra=("--import", str(early), "--import", str(late), "--import", str(sound))) as db:
            db.commands("SELECT 1", "LOOP ON", "HOLDLAST ON", "OUT 1.2", "OUTPUT ON", "VIDEO 640x360", "TAKE")
            values, _ = wait_for(db, lambda v, s: v["inproc_decode"] and s == "Playing", "inproc decoding not active")
            require(values["loop_pass"] == 1 and values["loop_buffered_pass"] == 1, "early seam already reserved")
            reply = db.send("DEVAMP")
            require("ends after this pass" in reply, "early DEVAMP reply: " + reply)
            db.send("OUT 2.0") # edit while final DEVAMP pass is armed
            finished_on(db, 1)
            extended = db.snapshot(work / "extended.bmp", output=True).read_bytes()
            db.commands("LOOP OFF", "TAKE")
            wait_for(db, lambda v, s: s == "Playing", "reference cue did not take")
            wait_for(db, lambda v, s: s == "Paused", "reference cue did not hold")
            normal = db.snapshot(work / "normal.bmp", output=True).read_bytes()
            require(frame_number(extended) == 49, f"extended cue held frame {frame_number(extended)}, expected 49")
            require(frame_number(normal) == 49, f"ordinary cue held frame {frame_number(normal)}, expected 49")
            require(extended == normal, "DEVAMP live trim extension did not hold the same final picture as the unlooped cue")
            print("early inproc exit: pass 1 exactly, extended outpoint picture matches ordinary cue", flush=True)
            # Pause, seek to two frames from the end, wait until a real worker
            # has committed another pass. Decode can fill the bounded queue
            # while playback is paused, so there is no network timing race.
            db.commands("SELECT 2", "LOOP ON", "HOLDLAST ON", "TAKE", "PAUSE", "SEEK 0.72")
            values, _ = wait_for(db, lambda v, s: s == "Paused" and v["inproc_decode"] and
                v["loop_buffered_pass"] > v["loop_pass"], "late seam not actually reserved")
            reply = db.send("DEVAMP")
            require("exit deferred to already reserved pass" in reply, "late DEVAMP reply: " + reply)
            armed, _ = state(db)
            expected = armed["devamp_exit_pass"]
            require(expected >= values["loop_buffered_pass"] > values["loop_pass"], "deferred pass was not preserved")
            db.send("PLAY")
            wait_for(db, lambda v, s: s == "Playing" or (s == "Paused" and v["loop_pass"] == expected),
                     "deferred cue did not resume")
            finished_on(db, expected)
            print(f"late inproc exit: agreed buffered pass {expected} exactly", flush=True)
            try:
                db.send("DEVAMP")
            except RuntimeError as exc:
                require("no active looping cue" in str(exc), "unexpected finished-cue error")
            else:
                raise AssertionError("DEVAMP on a finished cue should be rejected")
            # A tiny finite cue used to allow decoder lookahead beyond its
            # repeat count. The reported reserved pass may never exceed two.
            db.commands("SELECT 2", "OUT 0.16", "LOOP ON", "LOOPCOUNT 2", "HOLDLAST ON", "TAKE")
            deadline = time.monotonic() + 15
            while time.monotonic() < deadline:
                values, status = state(db)
                require(values["loop_buffered_pass"] <= 2, "finite repeat decoder overcommitted")
                if status == "Paused" and values["loop_pass"] == 2:
                    break
                time.sleep(.03)
            else:
                raise AssertionError(f"finite loop did not stop on pass 2: {state(db)}")
            print("finite short cue: exactly two passes, no buffered third pass", flush=True)
            # Audio-only EOF must not wrap a phantom pass with no decoded
            # next-pass sound; status must agree with its reserved seam alone.
            db.commands("SELECT 3", "LOOP ON", "HOLDLAST ON", "TAKE", "PAUSE", "SEEK 0.72")
            values, _ = wait_for(db, lambda v, s: s == "Paused" and v["inproc_decode"] and
                v["loop_buffered_pass"] > v["loop_pass"], "audio-only late seam not actually reserved")
            reply = db.send("DEVAMP")
            require("exit deferred to already reserved pass" in reply, "audio-only late DEVAMP reply: " + reply)
            expected = state(db)[0]["devamp_exit_pass"]
            require(expected >= values["loop_buffered_pass"], "audio-only exit lost a reservation")
            db.send("PLAY")
            wait_for(db, lambda v, s: s == "Playing" or (s == "Paused" and v["loop_pass"] == expected), "audio-only cue did not resume")
            finished_on(db, expected)
            print(f"audio-only exit: agreed reserved pass {expected} exactly", flush=True)
        # Production's existing cold-open test hook delays the real AV open.
        # Arm DEVAMP before the helper can finish, not after a decode warmed.
        cold_show = work / "cold.deckboy"
        cold_show.write_text("title\tDEVAMP pending open\nupdate_check\t0\nui_sounds\t0\n", encoding="utf8")
        with Runtime(args.exe, work / "cold-run", cold_show, extra=("--import", str(early)),
                     env={"DECKBOY_TEST_INPROC_OPEN_DELAY_MS": "2000"}) as db:
            db.commands("SELECT 1", "LOOP ON", "HOLDLAST ON", "OUT 0.8", "OUTPUT ON", "VIDEO 640x360")
            t0 = time.monotonic()
            db.send("TAKE")
            reply = db.send("DEVAMP")
            require(time.monotonic() - t0 < 1.5,
                    "cold-open DEVAMP missed the deliberate 2s opening window")
            require("ends after this pass" in reply, "cold-open DEVAMP reply: " + reply)
            armed, _ = state(db)
            require(armed["inproc_decode"] and armed["devamp_exit_pass"] == 1 and armed["loop_buffered_pass"] == 1,
                    f"pending-open DEVAMP did not arm the first pass: {armed}")
            finished_on(db, 1)
            cold = db.snapshot(work / "cold.bmp", output=True).read_bytes()
            require(frame_number(cold) == 19, f"cold-open cue held frame {frame_number(cold)}, expected 19")
            print("async cold open: DEVAMP armed before actual decoder open; final frame 19, pass 1", flush=True)
    print("Actual Desk whole-cue DEVAMP transport passed (native decoder correctness checked separately).")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
