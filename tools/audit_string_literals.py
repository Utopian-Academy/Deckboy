#!/usr/bin/env python3
"""No string the Microsoft compiler refuses: at most 16,000 bytes in a piece (any
number of them may stand side by side).

GCC and Clang take any length, so a shader that grew past it is only found two
hours into a Windows build (C2026, 2026-12-31). Run by CI on Linux.

  python tools/audit_string_literals.py
"""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
RAW = re.compile(r'R"([^ ()\\\t\n"]*)\((.*?)\)\1"', re.S)
wrong = []
seen = 0
for folder in ("native", "tools"):
    for path in sorted((ROOT / folder).rglob("*")):
        if path.suffix not in (".cpp", ".hpp", ".h", ".ipp", ".inc") or not path.is_file():
            continue
        text = path.read_text(encoding="utf-8", errors="replace")
        for m in RAW.finditer(text):
            seen += 1
            size = len(m.group(2).encode("utf-8"))
            line = text.count("\n", 0, m.start()) + 1
            if size > 16000:
                wrong.append(f"{path.relative_to(ROOT)}:{line}: a piece of {size} bytes (at most 16000)")
for line in wrong:
    print(line)
print(f"raw strings: {seen}, {len(wrong)} too long for the Microsoft compiler")
sys.exit(1 if wrong else 0)
