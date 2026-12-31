"""Diagnostic only: a 4K 10-bit clip on Direct3D 11 on a machine with no graphics card."""
import os, re, subprocess, sys, tempfile, time
from pathlib import Path
sys.path.insert(0, "tools")
from example_show_runtime import Runtime
exe = sys.argv[1]
work = Path(tempfile.mkdtemp())
def make(name, size, rate, hdr):
    tags = ["-color_primaries", "bt2020", "-color_trc", "smpte2084", "-colorspace", "bt2020nc"] if hdr else []
    p = work / name
    subprocess.run(["ffmpeg", "-v", "error", "-y", "-f", "lavfi", "-i", f"testsrc2=s={size}:r={rate}:d=16", "-f", "lavfi", "-i", "sine=440:r=48000:d=16",
                    "-pix_fmt", "yuv420p10le", *tags, "-c:v", "libx265", "-preset", "ultrafast", "-x265-params", "log-level=error:keyint=48", "-c:a", "aac", "-shortest", str(p)], check=True)
    return p
uhd, uhds, hd = make("uhd.mp4", "3840x2160", 24, True), make("uhds.mp4", "3840x2160", 24, False), make("hd.mp4", "1920x1080", 24, True)
def one(n, clip, env, secs=25):
    print(f"== {n} {clip.name} {env}", flush=True)
    f = work / n; f.mkdir(); show = f / "s.deckboy"; show.write_text("update_check\t0\nui_sounds\t0\n", encoding="utf8")
    try:
        with Runtime(exe, f / "run", show, extra=("--import", str(clip)), env=env) as db:
            time.sleep(3); print(db.send("SELECT 1"), db.send("TAKE"))
            t0 = time.monotonic()
            while time.monotonic() - t0 < secs:
                a = time.monotonic(); line = next(l for l in db.send("STATUS").splitlines() if l.startswith("DECK 1"))
                print(f"  {time.monotonic()-t0:5.1f} s ({time.monotonic()-a:.2f}) " + " ".join(re.findall(r"(?:status|pos|decoder|fps|underruns|frame)=\S*", line))[:200], flush=True)
                time.sleep(2)
            print(line[:900])
    except Exception as e: print("  ", type(e).__name__, str(e)[:300])
    log = (f / "run" / "app.log").read_text(errors="replace").splitlines()
    print("\n".join("   log " + l[:200] for l in log if "av step" not in l)[:3500], flush=True)
d3d = {"DECKBOY_OUTPUT_RENDERER": None, "DECKBOY_EGRESS_READBACK": None}
one("a", uhd, d3d); one("b", uhd, {}); one("c", uhds, d3d, 14); one("d", hd, d3d, 14)
