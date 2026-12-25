#!/usr/bin/env python3
"""Actual Deckboy CLI + FFmpeg smoke; throughput on a shared runner is not a gate."""
import argparse
import re
import subprocess
from pathlib import Path

p = argparse.ArgumentParser()
p.add_argument("--exe", required=True, type=Path)
a = p.parse_args()
exe = str(a.exe.resolve())
cmd = [exe, "--encode-capacity-check", "record", "h264", "96x64", "25",
       "1000", "libx264", "4", "2"]
r = subprocess.run(cmd, text=True, stdout=subprocess.PIPE,
                   stderr=subprocess.STDOUT, timeout=250)
print(r.stdout)
assert r.returncode in (0, 1), f"Expected completed measurement, got {r.returncode}"
trials = re.findall(r"trial=([12]) confirmed_frames=100/100 wall_ms=([\d.]+)", r.stdout)
assert [x[0] for x in trials] == ["1", "2"] and all(float(x[1]) > 0 for x in trials)
assert re.search(r"encode_only=(green|amber|red) show_capacity=unknown", r.stdout)
assert "encoder=libx264 selection=explicit" in r.stdout
bad = cmd[:]
bad[7] = "hevc_nvenc"
r = subprocess.run(bad, text=True, stdout=subprocess.PIPE,
                   stderr=subprocess.STDOUT, timeout=15)
assert r.returncode == 2 and "trial=1" not in r.stdout, r.stdout
print("encode preflight CLI: two real trials, strict invalid-profile rejection")
