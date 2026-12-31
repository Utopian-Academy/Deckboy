"""Diagnostic only: does the first clip play, with patterns picked and a second clip arriving, on Direct3D 11 with no graphics card?"""
import re, subprocess, sys, tempfile, time
from pathlib import Path
sys.path.insert(0, "tools")
from example_show_runtime import Runtime
import psutil
exe = sys.argv[1]
work = Path(tempfile.mkdtemp())
def make(name, size, secs, rate, hdr):
    tags = ["-color_primaries", "bt2020", "-color_trc", "smpte2084", "-colorspace", "bt2020nc"] if hdr else []
    p = work / name
    subprocess.run(["ffmpeg", "-v", "error", "-y", "-f", "lavfi", "-i", f"testsrc2=s={size}:r={rate}:d={secs}", "-f", "lavfi", "-i", f"sine=440:r=48000:d={secs}",
                    "-pix_fmt", "yuv420p10le", *tags, "-c:v", "libx265", "-preset", "ultrafast", "-x265-params", "log-level=error:keyint=48", "-c:a", "aac", "-shortest", str(p)], check=True)
    return p
uhd, small = make("uhd.mp4", "3840x2160", 16, 24, True), make("next.mp4", "640x360", 8, 25, False)
d3d = {"DECKBOY_OUTPUT_RENDERER": None, "DECKBOY_EGRESS_READBACK": None}
def send(db, c):
    try: return db.send(c)[:120]
    except Exception as e: return "ERR " + str(e)[:120]
def one(n, clips, patterns, wait, loop, secs=16):
    print(f"== {n}: {len(clips)} clips, patterns {patterns}, {wait} s before the take, loop {loop}", flush=True)
    f = work / n; f.mkdir(); show = f / "s.deckboy"; show.write_text("update_check\t0\nui_sounds\t0\n", encoding="utf8")
    imports = [x for c in clips for x in ("--import", str(c))]
    try:
        with Runtime(exe, f / "run", show, extra=imports, env=d3d) as db:
            me = next(p for p in psutil.process_iter(["name"]) if (p.info["name"] or "").lower() == "deckboy.exe"); me.cpu_percent()
            t0 = time.monotonic(); lap = lambda: f"{time.monotonic()-t0:5.1f}"
            for p in patterns: print(lap(), "PATTERN", p, send(db, "PATTERN " + p))
            time.sleep(wait)
            for c in ("SELECT 1", "TAKE", *(["ENDACTION LOOP"] if loop else [])): print(lap(), c, send(db, c))
            t1 = time.monotonic()
            while time.monotonic() - t1 < secs:
                line = next(l for l in db.send("STATUS").splitlines() if l.startswith("DECK 1"))
                print(f"  {lap()} cpu {me.cpu_percent():.0f} " + " ".join(re.findall(r"\s((?:status|pos|decoder|fps|underruns|selected|active|cues|selected_name|active_name|pattern|test_pattern|endaction|active_id)=\S*)", line))[:230], flush=True)
                time.sleep(1.5)
            print(line[:2500]); print(db.send("STATUS CUES")[:700])
    except Exception as e: print("  ", type(e).__name__, str(e)[:300])
    sl = f / "run" / "state" / "deckboy-show.log"
    if sl.exists(): print("\n".join("   show " + l[:200] for l in sl.read_text(errors="replace").splitlines()), flush=True)
    log = (f / "run" / "app.log").read_text(errors="replace").splitlines()
    print("\n".join("   log " + l[:200] for l in log if "av step" not in l and "av break" not in l)[:3000], flush=True)
P = ("lumia", "neondrift", "optical-lab")
for k in range(4): one(f"asis{k}", [uhd, small], P, 1.0, True, 10)
one("plain", [uhd, small], (), 1.0, True, 10)
one("now", [uhd, small], P, 0.0, True, 10)
