"""An output with NO SCREEN: feeds only, paced to its own rate.

James 2026-12-12: "an output should be able to be only NDI", "yes, no screen".
Settings > Video Outputs > Screen > Hardware display: NO SCREEN (feeds only),
or DISPLAY NONE. Before it, NDI from an output needed its window (window off:
0.2 frames/s at a receiver), and a windowless stream output sent NDI at the
desk's tick (46-52/s, uneven) while declaring 30.

Cases:
  - DISPLAY NONE: STATUS display=none, the output on, and its hidden window
    never fullscreened (turned on, it was, until enabling asked the screen
    question);
  - its own raster, 1080p by default; with no rate of its own it follows the
    show's Refresh rate (60 on auto, 50 after VIDEO HZ 50); DISPLAY NONE
    1280x720 25 gives it its own (720p at 25) -- output_fps about each;
  - with an NDI runtime on this machine: a receiver gets frames at that rate,
    and the rate the sender declares is the same (60000/1000, 50000/1000).
    CI has no NDI runtime: there this part says so and is skipped;
  - DISPLAY 1: on its screen again (display=1).

Usage: python tools/check_ndi_only.py [--exe build/windows/Release/Deckboy.exe]
"""

import argparse
import ctypes
import os
import re
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from check_desk_name import free_port  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
failures = 0


def check(ok, name, detail=""):
    global failures
    print("  %-56s %s%s" % (name, "ok" if ok else "FAIL", ("  " + str(detail)) if detail else ""), flush=True)
    failures += not ok


class VideoFrame(ctypes.Structure):
    _fields_ = [("xres", ctypes.c_int), ("yres", ctypes.c_int), ("FourCC", ctypes.c_int),
                ("frame_rate_N", ctypes.c_int), ("frame_rate_D", ctypes.c_int),
                ("picture_aspect_ratio", ctypes.c_float), ("frame_format_type", ctypes.c_int),
                ("timecode", ctypes.c_int64), ("p_data", ctypes.c_void_p), ("line_stride", ctypes.c_int),
                ("p_metadata", ctypes.c_char_p), ("timestamp", ctypes.c_int64)]


def ndi_library():
    try:
        import check_ndi_tally as tally
        lib = tally.load_ndi()
    except Exception:   # no runtime here
        return None, None
    if not lib:
        return None, None
    lib.NDIlib_recv_capture_v2.restype = ctypes.c_int
    lib.NDIlib_recv_capture_v2.argtypes = [ctypes.c_void_p, ctypes.POINTER(VideoFrame), ctypes.c_void_p,
                                           ctypes.c_void_p, ctypes.c_uint32]
    lib.NDIlib_recv_free_video_v2.argtypes = [ctypes.c_void_p, ctypes.POINTER(VideoFrame)]
    return lib, tally


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--exe", default=os.path.join(ROOT, "build", "windows", "Release",
                                                  "Deckboy.exe" if os.name == "nt" else "Deckboy"))
    args = ap.parse_args()
    os.environ["SDL_AUDIO_DRIVER"] = "dummy"
    os.environ["SDL_AUDIODRIVER"] = "dummy"
    os.environ["DECKBOY_HIDE_WINDOWS"] = "1"
    from deckboy_harness import Deckboy
    harness = argparse.Namespace(exe=os.path.abspath(args.exe), port=free_port(), keep=False, ffmpeg="")
    lib, tally = ndi_library()
    name = "deckboy-ndi-only-%d" % os.getpid()

    with Deckboy(harness, "deckboy-ndi-only-", extra_args=[]) as db:
        for _ in range(80):
            if db.send("HELP").strip():
                break
            time.sleep(0.25)
        time.sleep(1.0)

        def output_line():
            return [line for line in db.send("STATUS").splitlines() if line.startswith("OUTPUT 1 ")][0]

        def field(line, key):
            found = re.search(r"\b%s=(\S+)" % key, line)
            return found.group(1) if found else ""

        # Its own raster, 1080p by default (a 4K frame read back and sent over
        # NDI takes longer than a 60th of a second on some machines: 45/s
        # here, 2026-12-12, with or without a window).
        for text in ("PATTERN ADD smpte", "TAKE", "OUTPUT SELECT 1", "NDINAME " + name):
            db.send(text)
        reply = db.send("DISPLAY NONE").strip()
        check(reply.startswith("OK"), "DISPLAY NONE", reply[:60])
        db.send("OUTPUT ON")
        if lib:
            db.send("NDI ON")
        time.sleep(2.0)
        line = output_line()
        check(field(line, "display") == "none", "STATUS says display=none", field(line, "display"))
        check(field(line, "enabled") == "on", "the output is on", field(line, "enabled"))
        check(field(line, "fullscreen") in ("0", ""), "and no window is fullscreen", field(line, "fullscreen"))
        check(field(line, "render_px") == "1920x1080", "its own raster, 1080p by default", field(line, "render_px"))

        receiver = None
        if lib:
            full, url = tally.find_source(lib, name)
            check(full is not None, "its NDI source is on the network", full or "not found")
            if full:
                keep = (full.encode(), url.encode() if url else None, b"deckboy-ndi-only-check")
                receiver = lib.NDIlib_recv_create_v3(ctypes.byref(
                    tally.RecvCreate(tally.Source(keep[0], keep[1]), 0, 100, False, keep[2])))
        else:
            print("  (no NDI runtime on this machine: the receiver cases are skipped)")

        def received(seconds):
            # Empty the receiver's queue first: frames it already holds from
            # before (about 10 here) counted as 2 extra a second over 5 s.
            while True:
                frame = VideoFrame()
                if lib.NDIlib_recv_capture_v2(receiver, ctypes.byref(frame), None, None, 0) != 1:
                    break
                lib.NDIlib_recv_free_video_v2(receiver, ctypes.byref(frame))
            frames, declared, end = 0, None, time.time() + seconds
            while time.time() < end:
                frame = VideoFrame()
                if lib.NDIlib_recv_capture_v2(receiver, ctypes.byref(frame), None, None, 200) == 1:
                    frames += 1
                    declared = (frame.frame_rate_N, frame.frame_rate_D)
                    lib.NDIlib_recv_free_video_v2(receiver, ctypes.byref(frame))
            return frames / seconds, declared

        for rate, setting in ((60.0, "VIDEO HZ AUTO"), (50.0, "VIDEO HZ 50"), (25.0, "DISPLAY NONE 1280x720 25")):
            reply = db.send(setting).strip()
            if not reply.startswith("OK"):
                check(False, setting, reply[:60])
            time.sleep(2.5)
            if setting.startswith("DISPLAY"):
                check(field(output_line(), "render_px") == "1280x720", "%s: its own raster" % setting,
                      field(output_line(), "render_px"))
            fps = float(field(output_line(), "output_fps") or 0)
            check(abs(fps - rate) <= rate * 0.06, "%s: it draws at %g" % (setting, rate), "output_fps %.1f" % fps)
            target = float(field(output_line(), "target_hz") or 0)
            check(abs(target - rate) < 0.01, "%s: frame warnings use its own rate" % setting, target)
            if receiver:
                got, declared = received(5.0)
                check(abs(got - rate) <= rate * 0.06, "%s: a receiver gets %g a second" % (setting, rate),
                      "%.1f/s" % got)
                check(declared is not None and declared[1] > 0 and
                      abs(declared[0] / declared[1] - rate) < 0.01,
                      "%s: the sender declares %g" % (setting, rate), str(declared))
        if receiver:
            lib.NDIlib_recv_destroy(receiver)
        db.send("VIDEO HZ AUTO")

        reply = db.send("DISPLAY 1").strip()
        time.sleep(1.5)
        check(reply.startswith("OK") and field(output_line(), "display") == "1",
              "DISPLAY 1: on its screen again", field(output_line(), "display"))
    print("\nndi only: %s" % ("all cases pass" if not failures else "%d FAILED" % failures))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
