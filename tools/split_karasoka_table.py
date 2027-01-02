#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Split the Blender table atlas into nine transparent runtime tiles.
Usage: python tools/split_karasoka_table.py ATLAS.png OUTPUT_DIR
Requires Pillow only for this offline art-authoring step.
"""
from pathlib import Path
from PIL import Image
import hashlib, json, sys
src, out = Path(sys.argv[1]), Path(sys.argv[2])
im = Image.open(src).convert("RGBA")
assert im.size == (1200, 1200), im.size
out.mkdir(parents=True, exist_ok=True)
entries = []
for row in range(3):
    for col in range(3):
        i = row * 3 + col
        tile = im.crop((col*400, row*400, (col+1)*400, (row+1)*400))
        path = out / f"{i:02}.png"
        tile.save(path, optimize=True)
        entries.append({"id": i, "sha256": hashlib.sha256(path.read_bytes()).hexdigest()})
manifest = {
    "format": 1, "size": [400, 400], "renderer": "Blender 4.5.0 Cycles",
    "scene_script_sha256": hashlib.sha256(Path(__file__).with_name("build_karasoka_table_blender.py").read_bytes().replace(b"\r\n",b"\n")).hexdigest(),
    "atlas_sha256": hashlib.sha256(src.read_bytes()).hexdigest(), "tiles": entries,
}
(out / "manifest.json").write_text(json.dumps(manifest, indent=2)+"\n", encoding="utf-8")
print("Wrote nine Blender-rendered Karasoka tiles")
