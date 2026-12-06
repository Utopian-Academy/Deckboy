#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Pocket's SAMPLER, end to end on the desktop build (deckboy-pocket), in a
folder of its own (DECKBOY_POCKET_HOME) on its own port: pads ONE / LOOP /
HOLD on the beat, a pattern looping, REC and UNDO, the show file, and a SONG
pattern row. Screens go to the folder given (default: the current one).

    python tools/check_pocket_sampler.py [out_dir]
"""
import os, re, socket, subprocess, sys, tempfile, time
from pathlib import Path

ROOT = Path(r"C:\Users\james\deckboy-integrate-430")
EXE = ROOT / "build/windows/Release/deckboy-pocket.exe"
OUT = Path(sys.argv[1] if len(sys.argv) > 1 else ".")
ADDRESS = ("127.0.0.1", 5593)
fails = []


def cmd(text, ok_err=False):
    with socket.create_connection(ADDRESS, timeout=5) as c:
        c.sendall((text + "\n").encode())
        data = b""
        while b"\n" not in data:
            block = c.recv(65536)
            if not block:
                break
            data += block
    r = data.decode(errors="replace").strip()
    if r.startswith("ERR") and not ok_err:
        raise RuntimeError(text + ": " + r)
    return r


def status():
    r = cmd("SAMPLER")
    return dict(re.findall(r"(\w+)=(\S+)", r))


def check(ok, name, detail=""):
    print("  %-58s %s" % (name, "ok" if ok else "FAIL  " + str(detail)))
    if not ok:
        fails.append(name)


home = Path(tempfile.mkdtemp(prefix="pocket-sampler-"))
env = dict(os.environ, DECKBOY_POCKET_HOME=str(home), DECKBOY_POCKET_PORT=str(ADDRESS[1]))
log = open(home / "pocket.log", "w")
p = subprocess.Popen([str(EXE)], cwd=ROOT, env=env, stdout=log, stderr=log)
try:
    for _ in range(90):
        try:
            cmd("STATUS")
            break
        except OSError:
            time.sleep(0.5)
    time.sleep(3)
    cmd("VOLUME 0")
    for c in ("full-red", "full-green", "full-blue", "full-white"):
        cmd("ADD " + c)
    n = int(re.search(r"cues=(\d+)", cmd("STATUS"))[1]) if "cues=" in cmd("STATUS") else None
    if n is None:
        with socket.create_connection(ADDRESS, timeout=3) as c:
            c.sendall(b"STATUS\n")
            time.sleep(0.5)
            n = int(re.search(r"cues=(\d+)", c.recv(65536).decode())[1])
    red, green, blue, white = n - 3, n - 2, n - 1, n
    print("pads: red=%d green=%d blue=%d white=%d" % (red, green, blue, white))
    cmd("SAMPLER ON")
    cmd("BPM 120")
    cmd("QUANTISE BEAT")
    cmd("PADMODE %d LOOP" % red)
    cmd("PADMODE %d ONE" % green)
    cmd("SET %d END HOLD 1.2" % green)
    cmd("PADMODE %d HOLD" % blue)
    cmd("PADMODE %d ONE" % white)

    print("\nPADS")
    cmd("PAD %d" % red)
    check(status()["pending"] in ("0", "1"), "a tap waits for its beat")
    time.sleep(0.7)
    s = status()
    check(s["active"] == str(red) and s["loop"] == str(red), "LOOP pad on air after the beat", s)
    cmd("PAD %d" % green)
    time.sleep(0.7)
    s = status()
    check(s["active"] == str(green) and s["return"] == str(red), "ONE over the loop; the loop is remembered", s)
    time.sleep(2.2)
    s = status()
    check(s["active"] == str(red), "ONE ends: the LOOP comes back", s)
    cmd("PAD %d" % blue)
    time.sleep(0.7)
    s = status()
    check(s["active"] == str(blue) and s["held"] == str(blue), "HOLD plays while held", s)
    cmd("PAD %d UP" % blue)
    time.sleep(0.2)
    s = status()
    check(s["active"] == str(red), "HOLD let go: the LOOP comes back", s)
    cmd("PAD %d" % blue)
    cmd("PAD %d UP" % blue)
    time.sleep(0.7)
    check(status()["active"] == str(red), "HOLD let go before its beat never plays")
    cmd("PAD %d" % red)
    time.sleep(0.7)
    s = status()
    check(s["active"] == "0", "the LOOP pad tapped again stops", s)

    print("\nPATTERN")
    cmd("PATTERN 1 BARS 1")
    cmd("PATTERN STEP 1 %d" % red)
    cmd("PATTERN STEP 3 %d" % white)
    s = status()
    check(s["bars"] == "1" and s["steps"].count(",") == 3, "a 1-bar pattern has four beats", s["steps"])
    cmd("PATTERN PLAY")
    seen = []
    t0 = time.time()
    while time.time() - t0 < 5.2:
        seen.append(status()["active"])
        time.sleep(0.1)
    order = [a for i, a in enumerate(seen) if i == 0 or a != seen[i - 1]]
    print("  active over 5 s:", order)
    check(order.count(str(red)) >= 2 and order.count(str(white)) >= 2, "the pattern loops: red, white, red, white", order)
    cmd("PATTERN STOP")

    print("\nREC")
    cmd("PATTERN 2 BARS 1")
    cmd("PATTERN REC")
    time.sleep(2.3)   # into the loop
    cmd("PAD %d" % blue)
    cmd("PAD %d UP" % blue)
    time.sleep(0.3)
    s = status()
    check(s["pattern"] == "2" and s["rec"] == "1" and s["steps"].replace("-", "").replace(",", "") != "",
          "REC keeps the tap in pattern 2", s["steps"])
    cmd("PATTERN REC")
    cmd("PATTERN UNDO")
    s = status()
    check(s["steps"].replace("-", "").replace(",", "") == "", "UNDO takes back the pass", s["steps"])
    cmd("PATTERN STOP")

    print("\nSAVE")
    cmd("PATTERN 1")
    time.sleep(1.0)
    saved = (home / "state" / "pocket_list.deckboy").read_text(encoding="utf-8", errors="replace")
    check("deck_pads\t" in saved and "=L" in saved and "=H" in saved, "pad modes saved", "")
    check("deck_pattern\t0\t1\t1\t" in saved, "pattern 1 saved", [l for l in saved.splitlines() if l.startswith("deck_pattern")])

    print("\nSONG")
    cmd("SONG CLEAR", ok_err=True)
    cmd("SONGPATTERN 1")
    saved_song = None
    cmd("SONG PLAY")
    time.sleep(0.3)
    s = status()
    check(s["playing"] == "1" and s["pattern"] == "1", "a song's pattern row plays the pattern", s)
    seen = []
    t0 = time.time()
    while time.time() - t0 < 4.5:
        seen.append(status()["active"])
        time.sleep(0.1)
    order = [a for i, a in enumerate(seen) if i == 0 or a != seen[i - 1]]
    check(order.count(str(white)) >= 2, "the song plays the pattern round after round", order)
    cmd("SONG STOP")
    time.sleep(0.2)
    check(status()["playing"] == "0", "SONG STOP stops the pattern")
    time.sleep(1.0)
    saved = (home / "state" / "pocket_list.deckboy").read_text(encoding="utf-8", errors="replace")
    song = [l for l in saved.splitlines() if l.startswith("song\t")]
    check(song and "p1x1" in song[0], "the song row is saved as <playlist>p<pattern>x<n>", song)

    print("\nSCREENS")
    cmd("PAD %d" % green)
    time.sleep(0.8)
    cmd("SNAP pads.bmp")
    time.sleep(0.8)
    cmd("PATTERN 1")
    cmd("SAMPLER ON")
    cmd("PATTERN PLAY")
    time.sleep(2.5)
    cmd("SAMPLER PATTERN")
    cmd("SNAP patternview.bmp", ok_err=True)
    time.sleep(0.8)
finally:
    p.terminate()
    try:
        p.wait(10)
    except subprocess.TimeoutExpired:
        p.kill()
    log.close()
from PIL import Image
for name in ("pads", "patternview"):
    f = home / "state" / (name + ".bmp")
    if f.exists():
        Image.open(f).save(OUT / ("sampler_" + name + ".png"))
print("\n%d failed" % len(fails), fails)
print("home", home)
sys.exit(1 if fails else 0)
