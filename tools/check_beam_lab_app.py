#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Actual Desk entry point for the bundled Beam Lab generator."""
import argparse
from pathlib import Path
import time

from check_isf import read_bmp, set_output_raster, use_virtual_display
from example_show_runtime import Runtime


def check_app(exe, work, expect):
    work.mkdir(parents=True, exist_ok=True)
    show = work / "beam.deckboy"
    show.write_text("title\tBeam Lab test\nupdate_check\t0\nui_sounds\t0\n", encoding="utf-8")
    virtual = use_virtual_display()

    def render(db, name):
        time.sleep(3)
        w, h, pixels = read_bmp(db.snapshot(work / (name + ".bmp"), output=True))
        expect((w, h) == (1920, 1080) and len(pixels) == 1920*1080*3,
               "Beam Lab real presented 1080p " + name + " is complete")
        return pixels

    with Runtime(exe, work / "run", show, visible=virtual) as db:
        bundled = db.work / "data/shaders/deckboy_beam_lab.fs"
        expect(bundled.is_file(), "Beam Lab is present in the bundled shader directory")
        db.commands("MASTERVOL 0", "DECK 1", "SHADER LOAD " + str(bundled), "SELECT 1")
        status = db.send("SHADER STATUS")
        expect("ok inputs=9" in status and "speed=0.125" in status,
               "Beam Lab actual SHADER LOAD exposes nine controls", status)
        db.commands("SHADER SET speed 0", "SHADER SET coilX 0", "SHADER SET coilY 0", "SHADER SET twist 0")
        db.commands("OUTPUT SELECT 1", "OUTPUT ON")
        set_output_raster(db, 1920, 1080, virtual)
        db.commands("DECK 1", "SELECT 1", "TAKE")
        neutral = render(db, "neutral")
        expect(neutral and max(neutral)-min(neutral)>60,
               "Beam Lab actually produces a non-flat picture on air")
        db.send("SHADER SET coilX 0.85")
        status = db.send("SHADER STATUS")
        expect("coilX=0.85" in status and "speed=0" in status,
               "Beam Lab control updates read back while selected", status)
        moved = render(db, "deflected")
        expect(bool(neutral and moved and len(neutral)==len(moved) and
                    sum(abs(x-y)>8 for x,y in zip(neutral,moved))>len(neutral)//20),
               "Beam Lab live horizontal coil produces genuine deflection")
        steady = render(db, "locked")
        expect(bool(moved and steady==moved), "Beam Lab zero-speed held field remains pixel-identical on air")
        saved = db.saved()
        expect("deckboy_beam_lab.fs" in saved and "coilX|" in saved and "speed|" in saved,
               "Beam Lab file and edited controls persisted in show")
    with Runtime(exe, work / "reopen", show, visible=virtual) as db:
        db.commands("MASTERVOL 0", "DECK 1", "SELECT 1")
        status = db.send("SHADER STATUS")
        expect("ok inputs=9" in status and "coilX=0.85" in status and "speed=0" in status,
               "Beam Lab saved show reopens with identical controls", status)
        db.commands("OUTPUT SELECT 1", "OUTPUT ON")
        set_output_raster(db, 1920, 1080, virtual)
        db.commands("DECK 1", "SELECT 1", "TAKE")
        reopened = render(db, "reopened")
        expect(bool(moved and reopened == moved), "Beam Lab reopened locked field is pixel-identical")


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--exe", required=True)
    p.add_argument("--work", required=True)
    a = p.parse_args()
    failures = 0
    def expect(ok, label, detail=""):
        nonlocal failures
        failures += not ok
        print(("ok    " if ok else "FAIL  ") + label + ("" if ok or not detail else " ["+detail+"]"))
    check_app(str(Path(a.exe).resolve()), Path(a.work).resolve(), expect)
    return int(failures != 0)

if __name__ == "__main__":
    raise SystemExit(main())
