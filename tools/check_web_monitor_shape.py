#!/usr/bin/env python3
"""The Web Monitor sends the programme at its own shape and full size.

WHY THIS EXISTS. The roadmap carried "a Web Monitor at full resolution and the
right shape". The code says that is done: the picture keeps the output's own
shape and is sent at the output's own size up to the Maximum quality setting
(720p to 2160p), never stretched or enlarged (app_output_egress.ipp, the
web branch of the scaled readback). This measures it on the stream a browser
actually gets, rather than trusting the code: for a square-ish raster, a
portrait one, an ultrawide one and one taller than the setting, the first
picture of /hls/<n>/index.m3u8 is read with ffprobe.

    python3 tools/check_web_monitor_shape.py --exe build/linux/Deckboy
"""
import argparse
import json
import re
import shutil
import socket
import subprocess
import sys
import tempfile
import time
from pathlib import Path
from urllib.request import urlopen

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
from example_show_runtime import Runtime  # noqa: E402

fails = []

# (output raster, what the stream should be with Maximum quality at 1440p)
CASES = [
    ("1280x1024", (1280, 1024)),   # 5:4, below the setting: as it is
    ("1080x1920", (810, 1440)),    # portrait 9:16, taller than 1440: scaled to 1440 tall
    ("2560x720", (2560, 720)),     # ultrawide 32:9: as it is
    ("3840x2160", (2560, 1440)),   # UHD, taller than the setting: 1440 tall, same shape
]


def expected(raster_w, raster_h, max_h):
    if raster_h <= max_h:
        return raster_w, raster_h
    w = max(2, round(raster_w * max_h / raster_h / 2.0) * 2)
    return w, max_h // 2 * 2


def note(name, ok, info=""):
    print("  %-62s %s" % (name, "ok" if ok else "FAIL  " + str(info)), flush=True)
    if not ok:
        fails.append(name)


def free_port():
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def fetch(url, timeout=10):
    with urlopen(url, timeout=timeout) as reply:
        return reply.status, reply.read()


def probe(url):
    out = subprocess.run(["ffprobe", "-v", "error", "-select_streams", "v:0", "-show_entries",
                          "stream=width,height,sample_aspect_ratio", "-of", "json", url],
                         capture_output=True, text=True, timeout=60)
    streams = json.loads(out.stdout or "{}").get("streams") or [{}]
    return streams[0]


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--exe", default=str(ROOT / "build/windows/Release/Deckboy.exe"))
    args = ap.parse_args()
    if not shutil.which("ffprobe"):
        print("needs ffprobe on PATH")
        return 1
    exe = Path(args.exe).resolve()
    print("check: the Web Monitor's picture keeps the output's shape and size\n")
    work = Path(tempfile.mkdtemp(prefix="deckboy-web-shape-"))
    shutil.copytree(ROOT / "data/demos/starter-pack", work / "show")
    show = work / "show" / "02-running-a-show.deckboy"
    # Maximum quality 1440p (a desk setting, read from the show on a fresh desk).
    with open(show, "a", encoding="utf-8") as handle:
        handle.write("web_monitor_max_height\t1440\n")
    web = free_port()
    with Runtime(exe, work / "run", show) as db:
        for line in ("OUTPUT ON", "WEBMONITOR PORT %d" % web, "WEBMONITOR ON", "SELECT 2", "TAKE"):
            db.send(line)
        base = "http://127.0.0.1:%d" % web
        page = ""
        deadline = time.monotonic() + 30
        while time.monotonic() < deadline:
            try:
                page = fetch(base + "/")[1].decode("utf-8", "replace")
                if "data-source" in page:
                    break
            except OSError:
                pass
            time.sleep(0.5)
        match = re.search(r"data-source='(/hls/\d+/)dvr\.m3u8([^']*)'", page)
        note("the monitor page names its stream", bool(match), page[:200])
        if not match:
            return 1
        playlist = base + match.group(1) + "index.m3u8" + match.group(2)
        for raster, want in CASES:
            w, h = (int(v) for v in raster.split("x"))
            assert want == expected(w, h, 1440), (raster, want, expected(w, h, 1440))
            db.send("VIDEO " + raster)
            got = {}
            deadline = time.monotonic() + 60
            while time.monotonic() < deadline:
                try:
                    got = probe(playlist)
                except (subprocess.TimeoutExpired, ValueError):
                    got = {}
                if (got.get("width"), got.get("height")) == want:
                    break
                time.sleep(2.0)
            note("output %s reaches the browser as %dx%d" % (raster, want[0], want[1]),
                 (got.get("width"), got.get("height")) == want, got)
            if got:
                sar = got.get("sample_aspect_ratio", "1:1")
                note("  with square pixels", sar in ("1:1", "0:1", "N/A"), sar)
    print()
    if fails:
        for f in fails:
            print("FAIL:", f)
        return 1
    print("web monitor shape: all cases pass")
    return 0


if __name__ == "__main__":
    sys.exit(main())
