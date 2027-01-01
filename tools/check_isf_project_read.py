#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Actual desk portable shader read-side acceptance. The future exporter is
# intentionally not involved: this fixture stages its own isolated assets.
import argparse
from pathlib import Path
import shutil
import time

from check_isf import read_bmp
from example_show_runtime import Runtime

p = argparse.ArgumentParser()
p.add_argument("--exe", required=True, type=Path)
p.add_argument("--work", required=True, type=Path)
a = p.parse_args()
root = Path(__file__).resolve().parents[1]
work = a.work.resolve()
work.mkdir(parents=True, exist_ok=False)
original = work / "original shader source"
original.mkdir()
fixture = root / "tools/isf_tests/imported_texture.fs"
shader = original / "colour card.fs"
text = fixture.read_text()
text = text.replace('"IMPORTED":', '"INPUTS":[{"NAME":"level","TYPE":"float","DEFAULT":1.0,"MIN":0,"MAX":1}],\n  "IMPORTED":')
text = text.replace('gl_FragColor = vec4(a.rgb, 1.0);', 'gl_FragColor = vec4(a.rgb * level, 1.0);')
shader.write_text(text, encoding="utf8")
for name in ("imported_texture.png", "imported_sentinel.png"):
    shutil.copyfile(fixture.parent / name, original / name)

bundle = work / "bundle"
asset_dir = bundle / "show_media/shaders/colour card"
shutil.copytree(original, asset_dir)
show = bundle / "show.deckboy"
show.write_text("update_check\t0\nui_sounds\t0\n", encoding="utf8")
env = {"DECKBOY_OUTPUT_RENDERER":"gpu", "DECKBOY_ISF_TEST_AUDIO":None}
expected = ((255,0,0), (0,255,0), (0,0,255), (0,255,255), (255,0,255), (255,255,0))

def picture(db, name):
    end = time.monotonic() + 20
    got = None
    while time.monotonic() < end:
        w, h, px = read_bmp(db.snapshot(work / (name+".bmp"), output=True))
        def at(x,y): return tuple(px[(y*w+x)*3:(y*w+x)*3+3])
        got = tuple(at(w*(2*x+1)//6,h*(2*y+1)//4) for y in range(2) for x in range(3))
        if (w,h) == (640,360) and got == expected:
            print("PASS", name, got, flush=True)
            return
        time.sleep(.25)
    raise AssertionError(f"{name}: expected exact imported colors, got {got}")

def take(db):
    db.commands("MASTERVOL 0", "DECK 1", "SELECT 1", "OUTPUT SELECT 1", "OUTPUT ON", "VIDEO 640X360", "TAKE")

# Legacy absolute path creates the real show through the existing operator API.
with Runtime(a.exe, work/"seed-desk", show, env=env) as db:
    db.commands("DECK 1", "SHADER LOAD " + str(shader), "SELECT 1", "SHADER SET level 1")
    take(db)
    assert "ok inputs=1" in db.send("SHADER STATUS")
    picture(db, "legacy-absolute")
    saved = db.saved()
# Test-only creation of explicit portable URI. The real app must never rewrite
# this URI to a physical path as it saves subsequent input changes.
uri = "pattern://isf:project://show_media/shaders/colour card/colour card.fs"
old = "pattern://isf:" + str(shader)
# Windows project escaping doubles backslashes.
old = old.replace("\\", "\\\\")
if saved.count(old) != 1:
    raise AssertionError("expected exactly one persisted legacy shader path")
show.write_text(saved.replace(old, uri), encoding="utf8")
shutil.rmtree(original)

with Runtime(a.exe, work/"portable-desk", show, env=env) as db:
    db.commands("DECK 1", "SELECT 1")
    status = db.send("SHADER STATUS")
    assert "ok inputs=1" in status and "level=1" in status, status
    db.commands("SHADER SET level 0.5", "SHADER SET level 1")
    # Confirm the project-bound numeric parameter/oscillator path is usable.
    db.commands("SHADER LFO level ON", "SHADER LFO level OFF")
    take(db)
    picture(db, "portable-after-original-deleted")
    saved = db.saved()
    assert uri in saved and str(asset_dir/"colour card.fs") not in saved, "save changed portable URI or leaked resolved path"

relocated = work / "relocated show"
bundle.rename(relocated)
moved_show = relocated/"show.deckboy"
assert not show.exists() and not original.exists()
with Runtime(a.exe, work/"relocated-desk", moved_show, env=env) as db:
    db.commands("DECK 1", "SELECT 1")
    status = db.send("SHADER STATUS")
    assert "ok inputs=1" in status and "level=1" in status, status
    take(db)
    picture(db, "relocated-reopen")
    db.send("SHADER SET level 0.5")
    saved = db.saved()
    assert uri in saved and "level|0.5," in saved, "relative cue or scalar setting not persisted"

# Ensure missing local path is not silently loaded from CWD or old source.
(relocated/"show_media/shaders/colour card/colour card.fs").unlink()
with Runtime(a.exe, work/"missing-desk", moved_show, env=env) as db:
    db.commands("DECK 1", "SELECT 1")
    status = db.send("SHADER STATUS")
    assert "problem=" in status and "ok inputs=" not in status and "project shader" in status, status
    print("PASS missing explicit shader diagnostic", status, flush=True)
print("4 actual desk read-side portable shader checks passed")
