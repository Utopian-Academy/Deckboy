#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
from pathlib import Path
import json,hashlib,struct
p=Path(__file__).resolve().parents[1]/"data/karasoka/portraits"
m=json.loads((p/"manifest.json").read_text())
assert len(m["portraits"])==44
for i,e in enumerate(m["portraits"]):
 b=(p/f"{i:02}.png").read_bytes()
 assert e["id"]==i and b[:8]==b"\x89PNG\r\n\x1a\n"
 assert struct.unpack(">II",b[16:24])==(396,443)
 assert hashlib.sha256(b).hexdigest()==e["sha256"]
print("Karasoka: 44 packaged portraits verified")
