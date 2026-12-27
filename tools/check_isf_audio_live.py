#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Actual app-level audioFFT acceptance fixture.
Opt-in isolated native desk, file-backed SDL audio, no audible playback.
No diagnostic FFT injection: real live/playlist PCM -> history -> shader GPU.
"""
import argparse
import math
import struct
import sys
import time
import wave
from pathlib import Path

p = argparse.ArgumentParser()
p.add_argument("--exe", required=True, type=Path)
p.add_argument("--repo", required=True, type=Path)
p.add_argument("--work", required=True, type=Path)
a = p.parse_args()
root = a.repo.resolve()
work = a.work.resolve()
work.mkdir(parents=True, exist_ok=True)
sys.path.insert(0, str(root / "tools"))
from example_show_runtime import Runtime
from check_isf import read_bmp

raw = work / "input.raw"
one_second = bytearray()
for i in range(48000):
    left = round(26214 * math.sin(2 * math.pi * 1500 * i / 48000))
    right = round(16384 * math.sin(2 * math.pi * 16500 * i / 48000))
    one_second.extend(struct.pack("<hh", left, right))
with raw.open("wb") as f:
    for _ in range(120):
        f.write(one_second)
show = work / "show.deckboy"
show.write_text("update_check\t0\nui_sounds\t0\naudio_input_enabled\t1\naudio_input_to_program\t0\naudio_input_gain_db\t0\naudio_input_mono\t0\n")
env = {"SDL_AUDIO_DRIVER": "disk", "SDL_AUDIODRIVER": "disk",
       "SDL_AUDIO_DISK_INPUT_FILE": str(raw), "SDL_AUDIO_DISK_OUTPUT_FILE": str(work / "speakers.raw"),
       "SDL_AUDIO_FORMAT": "S16", "SDL_AUDIO_FREQUENCY": "48000", "SDL_AUDIO_CHANNELS": "2",
       "DECKBOY_OUTPUT_RENDERER": "gpu", "DECKBOY_ISF_TEST_AUDIO": None}
native_fixture = root / "tools/isf_tests/audio_fft.fs"
mixed_fixture = root / "tools/isf_tests/audio_fft_import.fs"

def values(path):
    w, h, px = read_bmp(path)
    def at(bin, row):
        x = round((bin + 0.5) * w / 16)
        y = round((row + 0.5) * h / 2)
        return tuple(px[(y*w+x)*3:(y*w+x)*3+3])
    return (w, h, at(1,1), at(11,0), at(11,1), at(1,0), at(8,1))

def wait_picture(db, label, mixed=False):
    end = time.monotonic() + 20
    got = None
    while time.monotonic() < end:
        out = db.snapshot(work / (label + ".bmp"), output=True)
        got = values(out)
        w, h, l, rr, lo, ro, sentinel = got
        if not mixed and l[0] > 145 and rr[0] > 85 and max(lo) < 12 and max(ro) < 12:
            print("PASS", label, got, flush=True)
            return
        if mixed and ro[0] > 145 and max(rr) < 12 and all(abs(x-y) < 12 for x,y in zip(sentinel, (17,79,203))):
            print("PASS", label, got, flush=True)
            return
        time.sleep(.35)
    raise AssertionError(f"{label}: actual output did not show correct audio FFT {got}")

with Runtime(a.exe, work / "run", show, env=env) as db:
    db.commands("DECK 1", "SHADER LOAD " + str(native_fixture), "SELECT 1",
                "OUTPUT SELECT 1", "OUTPUT ON", "VIDEO 640X360", "TAKE")
    wait_picture(db, "active-input-stereo")
    db.commands("DECKADD", "DECK 2", "SHADER LOAD " + str(mixed_fixture),
                "SELECT 1", "TAKE", "DECK 1", "DECKREMOVE 1")
    wait_picture(db, "retire-and-remap", mixed=True)
    db.commands("DECK 1", "STOP", "SELECT 1", "TAKE")
    wait_picture(db, "retake", mixed=True)

# Second desk: no input; real focused playback on another visually dimmed deck.
wav = work / "played-stereo.wav"
with wave.open(str(wav), "wb") as f:
    f.setnchannels(2); f.setsampwidth(2); f.setframerate(48000)
    for _ in range(45):
        f.writeframesraw(one_second)
drop = work / "drop.txt"
drop.write_text(str(wav) + "\n")
playlist_show = work / "playlist.deckboy"
playlist_show.write_text("update_check\t0\nui_sounds\t0\naudio_input_enabled\t0\n")
dummy = {"SDL_AUDIO_DRIVER": "dummy", "SDL_AUDIODRIVER": "dummy",
         "DECKBOY_OUTPUT_RENDERER": "gpu", "DECKBOY_ISF_TEST_AUDIO": None}
with Runtime(a.exe, work / "playlist-run", playlist_show, env=dummy) as db:
    db.commands("MASTERVOL 100%", "DECK 1", "SHADER LOAD " + str(native_fixture),
                "SELECT 1", "OUTPUT SELECT 1", "OUTPUT ON", "VIDEO 640X360", "TAKE",
                "DECKADD", "DECK 2", "DROPTEST " + str(drop))
    end = time.monotonic() + 30
    while time.monotonic() < end and "cues=1" not in db.send("DROPTEST"):
        time.sleep(.3)
    db.commands("SELECT 1", "DECKOPACITY 0", "TAKE")
    wait_picture(db, "focused-playlist-stereo")
    db.send("STOP")
    end = time.monotonic() + 15
    while time.monotonic() < end:
        got = values(db.snapshot(work / "stopped-playlist.bmp", output=True))
        if all(max(rgb) < 12 for rgb in got[2:]):
            print("PASS stopped focused playlist clears FFT silence", got, flush=True)
            break
        time.sleep(.3)
    else:
        raise AssertionError(f"stopped playlist did not go quiet {got}")
print("5 actual desk audioFFT acceptance checks passed")
