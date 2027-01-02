#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise the actual offline renderer with Mosh Rack and compare to dry output."""
import argparse
from pathlib import Path
import tempfile
import time
from check_flow_mosh_app import make_clip
from check_render_datamosh import render, frame_at, diff
from example_show_runtime import Runtime


def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--exe",required=True,type=Path)
    args=ap.parse_args()
    work=Path(tempfile.mkdtemp(prefix="deckboy-render-rack-"))
    clip=work/"source.mkv"
    make_clip(clip,True)
    show=work/"show.deckboy"
    show.write_text("update_check\t0\nui_sounds\t0\n",encoding="utf-8")
    with Runtime(args.exe,work/"run",show,extra=("--import",str(clip))) as db:
        time.sleep(3)
        db.send("SELECT 1")
        assert render(db,work/"dry.mp4"), "dry render failed"
        db.send("FX ADD flow_mosh 1")
        db.send("FX MOSHOP 1 RACK 1 0.5")
        db.send("FX MOSHRACK 1 PRESET 10")
        for letter,value in [("A",1),("B",0),("C",0),("D",0.75),("E",0),("F",0)]:
            db.send(f"FX PARAM 1 {letter} {value}")
        assert render(db,work/"rack.mp4"), "rack render failed"
    first=diff(frame_at(work/"dry.mp4",0.0,work/"a"),frame_at(work/"rack.mp4",0.0,work/"b"))
    later=diff(frame_at(work/"dry.mp4",3.0,work/"c"),frame_at(work/"rack.mp4",3.0,work/"d"))
    print(f"offline rack: first-frame difference {first:.2f}, moving-frame difference {later:.2f}")
    assert first<12, "first frame must remain dry"
    assert later>first+5, "moving rack must differ from dry"
    print("offline rack: pass")


if __name__=="__main__":
    main()
