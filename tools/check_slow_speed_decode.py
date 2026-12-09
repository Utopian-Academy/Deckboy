#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""KEEP PITCH at the slowest speeds: sound in the first second, made in time.

At 0.0001x one decoded 21 ms packet is over three minutes of output, and the
decoder used to push the whole packet through the tempo filter at once: 1.6 s
of CPU on a fast machine (12-09), several on a slow CI runner, which played
silence meanwhile (the Pro Player's KEEP 0.0001x check, Windows CI 12-06).
The decoder now feeds a slow filter in slices. Here, from a seek into a
440 Hz tone, the first second of output at each slow speed must:
  - come back in well under a second of work, and
  - be the tone (KEEP PITCH keeps 440 Hz), not silence or the pre-roll.

Requires FFmpeg and deckboy-audio-decode-check (no devices, no windows).

    python3 tools/check_slow_speed_decode.py --decoder ./build/deckboy-audio-decode-check
"""
import argparse
import array
import json
import math
import subprocess
import sys
import tempfile
from pathlib import Path


def tone_db(samples, channels, hz, rate=48000):
    data = samples[0::channels]
    n = len(data)
    if not n:
        return -200.0
    re = sum(v * math.cos(2 * math.pi * hz * i / rate) for i, v in enumerate(data))
    im = sum(v * math.sin(2 * math.pi * hz * i / rate) for i, v in enumerate(data))
    return 20 * math.log10(max(1e-10, 2 * math.hypot(re, im) / n / 32768))


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--decoder", type=Path, required=True)
    ap.add_argument("--out", type=Path, default=None)
    args = ap.parse_args()
    out = args.out or Path(tempfile.mkdtemp(prefix="deckboy-slow-speed-"))
    out.mkdir(parents=True, exist_ok=True)
    clip = out / "tone.mkv"
    # A 440 Hz tone for the first 0.5 s is 880 Hz, so a seek that played its
    # pre-roll would put 880 into the measurement.
    subprocess.check_call(["ffmpeg", "-v", "error", "-y", "-f", "lavfi", "-i",
                           "aevalsrc='if(lt(t,0.5),sin(2*PI*880*t),sin(2*PI*440*t))*0.5':s=48000:d=3",
                           "-c:a", "pcm_s16le", str(clip)])
    fails = []
    print("check: KEEP PITCH at the slowest speeds\n")
    for speed in (0.0001, 0.001, 0.01, 0.1):
        raw = out / ("keep-%g.raw" % speed)
        reply = subprocess.check_output([str(args.decoder.resolve()), str(clip), str(raw), "legacy", "0.75",
                                         str(speed), "0", "48000", "0"], timeout=120)
        info = json.loads(reply.decode().strip().splitlines()[-1])
        data = array.array("h", raw.read_bytes())
        if sys.byteorder != "little":
            data.byteswap()
        db = tone_db(data[:48000 * info["channels"]], info["channels"], 440)
        wrong = tone_db(data[:48000 * info["channels"]], info["channels"], 880)
        ok = info["frames"] >= 48000 and info["seconds"] < 0.5 and db > -20 and wrong < db - 20
        print("  KEEP %-7g first second in %.3f s, 440 Hz %.1f dB, 880 Hz %.1f dB  %s"
              % (speed, info["seconds"], db, wrong, "ok" if ok else "FAIL"), flush=True)
        if not ok:
            fails.append(speed)
    print("\nslow speed decode: %s" % ("all cases pass" if not fails else "FAILED at %s" % fails))
    return 1 if fails else 0


if __name__ == "__main__":
    raise SystemExit(main())
