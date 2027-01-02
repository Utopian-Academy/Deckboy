#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Validate the shipped Blender-rendered table tile bundle without Pillow."""
from pathlib import Path
import hashlib, json, struct, zlib
root = Path(__file__).resolve().parents[1]
folder = root / "data/karasoka/table"
m = json.loads((folder/"manifest.json").read_text(encoding="utf-8"))
assert m["format"] == 1 and m["size"] == [400,400] and len(m["tiles"]) == 9
assert hashlib.sha256((root/"tools/build_karasoka_table_blender.py").read_bytes().replace(b"\r\n",b"\n")).hexdigest() == m["scene_script_sha256"]
for i, e in enumerate(m["tiles"]):
    b = (folder/f"{i:02}.png").read_bytes()
    assert e["id"] == i and hashlib.sha256(b).hexdigest() == e["sha256"]
    assert b[:8] == b"\x89PNG\r\n\x1a\n" and struct.unpack(">II", b[16:24]) == (400,400)
    assert b[25] == 6, "expected RGBA"
    pos = 8
    while pos < len(b):
        n = struct.unpack_from(">I", b, pos)[0]
        kind, data = b[pos+4:pos+8], b[pos+8:pos+8+n]
        assert zlib.crc32(kind+data)&0xffffffff == struct.unpack_from(">I", b, pos+8+n)[0]
        pos += 12+n
        if kind == b"IEND": break
    assert pos == len(b)
print("Karasoka: nine Blender table tiles and provenance verified")
