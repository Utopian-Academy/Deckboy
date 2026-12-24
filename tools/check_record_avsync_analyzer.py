#!/usr/bin/env python3
"""Regression for record_avsync_check: EOF silence is not a beep onset.

Uses only small FFmpeg-generated diagnostic media. The thresholds are the
analyzer's existing EBU R37 bounds; do not change or trim away real events.
"""
import os
import shutil
import subprocess
import sys
import tempfile

import record_avsync_check as check


def ffmpeg(*args):
    subprocess.run(["ffmpeg", "-v", "error", "-y", *args], check=True)


def pairs(path):
    flashes = check.edges(path, "video")
    beeps = check.edges(path, "audio")
    offsets = []
    for beep in beeps:
        if flashes:
            nearest = min(flashes, key=lambda f: abs(f - beep))
            if abs(nearest - beep) < 0.5:
                offsets.append(nearest - beep)
    return flashes, beeps, offsets


def main():
    if not shutil.which("ffmpeg"):
        print("check needs ffmpeg on PATH", file=sys.stderr)
        return 1
    failures = []

    def expect(ok, label, info):
        print(("%s %s: %s" % ("PASS" if ok else "FAIL", label, info)), flush=True)
        if not ok:
            failures.append(label)

    with tempfile.TemporaryDirectory(prefix="deckboy-avsync-analyzer-") as root:
        silent = os.path.join(root, "silent.wav")
        ffmpeg("-f", "lavfi", "-i", "anullsrc=r=48000:cl=mono:d=0.5",
               "-c:a", "pcm_s16le", silent)
        edges = check.edges(silent, "audio")
        expect(not edges, "all-silent audio has no beep edges", edges)

        pulse = os.path.join(root, "pulse.wav")
        ffmpeg("-f", "lavfi", "-i", "sine=frequency=1000:sample_rate=48000:duration=0.8",
               "-af", "volume=0:enable='lt(t,0.2)+gte(t,0.3)'",
               "-c:a", "pcm_s16le", pulse)
        edges = check.edges(pulse, "audio")
        expect(len(edges) == 1 and 0.19 <= edges[0] <= 0.23,
               "real audio onset survives trailing silence", edges)

        source = os.path.join(root, "sync.mp4")
        check.build_sync_clip(source, 8, 30, 320, 180)
        trimmed = os.path.join(root, "trimmed.mp4")
        ffmpeg("-ss", "0.90", "-i", source, "-t", "5.5",
               "-c:v", "libx264", "-preset", "ultrafast", "-c:a", "aac", trimmed)
        flashes, beeps, offsets = pairs(trimmed)
        expect(len(flashes) == len(beeps) == len(offsets) == 6 and
               all(-0.060 <= value <= 0.040 for value in offsets),
               "aligned trim has no made-up terminal sync pair",
               "%d flashes / %d beeps / offsets %s ms" %
               (len(flashes), len(beeps), ["%+.2f" % (x * 1000) for x in offsets]))

        # The first beep is really 100 ms late; this is not a terminal event
        # and must remain visible even when the median offset passes.
        late = os.path.join(root, "late.mp4")
        ffmpeg("-i", source, "-filter_complex",
               "[0:a]asplit=2[regular][first];"
               "[regular]volume=0:enable='lt(t,0.2)'[rest];"
               "[first]atrim=start=0:end=0.1,asetpts=PTS-STARTPTS,adelay=100|100[late];"
               "[rest][late]amix=inputs=2:duration=first:normalize=0[a]",
               "-map", "0:v", "-map", "[a]", "-c:v", "copy", "-c:a", "aac",
               "-shortest", late)
        flashes, beeps, offsets = pairs(late)
        expect(len(offsets) == 8 and -0.115 <= offsets[0] <= -0.085 and
               all(-0.060 <= value <= 0.040 for value in offsets[1:]),
               "real first-beep delay is still measured",
               ["%+.2f" % (x * 1000) for x in offsets])

    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
