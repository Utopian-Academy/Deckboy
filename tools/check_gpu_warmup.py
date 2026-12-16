#!/usr/bin/env python3
"""A source taken at startup reaches the GPU after background compilation."""
import argparse
import os
from pathlib import Path
import tempfile
import time

from example_show_runtime import Runtime
from check_gpu_sources import read_bmp, stats


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--exe", required=True)
    args = ap.parse_args()
    work = Path(tempfile.mkdtemp(prefix="deckboy-gpu-warmup-"))
    show = work / "show.deckboy"
    show.write_text("update_check\t0\nui_sounds\t0\n", encoding="utf8")
    env = {"DECKBOY_CPU_EFFECTS": None, "DECKBOY_CPU_SOURCES": None}
    if os.name == "nt":
        env["DECKBOY_OUTPUT_RENDERER"] = "direct3d11"
    with Runtime(args.exe, work / "run", show, env=env) as db:
        db.commands("PATTERN ADD lumia", "SELECT 1", "TAKE",
                    "VIDEO 640X360", "OUTPUT ON")
        log = work / "run/app.log"
        deadline = time.monotonic() + 30
        while time.monotonic() < deadline:
            if "sources made on the card on" in log.read_text(errors="replace"):
                break
            db.send("PING")
            time.sleep(.1)
        else:
            raise AssertionError("source never reached the GPU: " + str(work))
        time.sleep(1)
        snap = db.snapshot(work / "output.bmp", output=True)
        width, height, pixels = read_bmp(snap)
        inside, corners = stats(pixels, width, height)
        assert inside > 4 and corners < 2, (inside, corners, str(work))
    print("PASS: startup source reaches the GPU and draws its picture; " + str(work))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
