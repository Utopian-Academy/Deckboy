"""A cue's audio switch acts on the cue that is playing.

James 12-12: the cue's AUDIO toggle (the inspector's, the cue row's and
CUEAUDIO's) did nothing to a cue on air, while its gain did. The engine read
the switch only when the cue was taken; the switch now restarts the decode
where it is (refreshActiveCueRuntime).

Cases, on a clip with a steady tone, read by the SOUND scopes:
  - CUEAUDIO OFF on the live cue: silent within a second and a half, and
    the clip has not gone back to its start;
  - CUEAUDIO ON: sounding again, still from where it was;
  - the bare toggle (the inspector's and the cue row's click) does the same;
  - the switch on a cue that is NOT live leaves the live cue sounding.

Usage: python tools/check_cue_audio_live.py [--exe build/windows/Release/Deckboy.exe]
"""

import argparse
import os
import re
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from check_desk_name import free_port  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
failures = 0


def check(ok, name, detail=""):
    global failures
    print("  %-56s %s%s" % (name, "ok" if ok else "FAIL", ("  " + str(detail)) if detail else ""), flush=True)
    failures += not ok


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--exe", default=os.path.join(ROOT, "build", "windows", "Release",
                                                  "Deckboy.exe" if os.name == "nt" else "Deckboy"))
    args = ap.parse_args()
    work = tempfile.mkdtemp(prefix="cue-audio-live-")
    clips = []
    for name, hz in (("one", 440), ("two", 880)):
        path = os.path.join(work, name + ".mov")
        subprocess.run(["ffmpeg", "-v", "error", "-y",
                        "-f", "lavfi", "-i", "testsrc2=s=640x360:r=30:d=40",
                        "-f", "lavfi", "-i", "sine=frequency=%d:sample_rate=48000:duration=40" % hz,
                        "-c:v", "libx264", "-pix_fmt", "yuv420p", "-c:a", "pcm_s16le", path], check=True)
        clips.append(path)
    os.environ["SDL_AUDIO_DRIVER"] = "dummy"
    os.environ["SDL_AUDIODRIVER"] = "dummy"
    os.environ["DECKBOY_HIDE_WINDOWS"] = "1"
    from deckboy_harness import Deckboy
    harness = argparse.Namespace(exe=os.path.abspath(args.exe), port=free_port(), keep=False, ffmpeg="")
    extra = []
    for clip in clips:
        extra += ["--import", clip]

    with Deckboy(harness, "deckboy-cue-audio-", extra_args=extra) as db:
        for _ in range(120):
            if db.send("SELECT 2").strip().startswith("OK"):
                break
            time.sleep(0.25)

        def sounding():
            db.send("SCOPES SOUND RESET")
            time.sleep(1.5)
            reply = db.send("SCOPES SOUND")
            found = re.search(r"sounding=(\d)", reply)
            return found is not None and found.group(1) == "1"

        def position():
            found = re.search(r"\bpos=(\d+):(\d+(?:\.\d+)?)", db.send("STATUS"))
            return int(found.group(1)) * 60 + float(found.group(2)) if found else -1.0

        for text in ("MASTERVOL 100", "SELECT 1", "TAKE", "SCOPES SCOPES", "SCOPES BIG sound"):
            db.send(text)
            time.sleep(0.3)
        time.sleep(3.0)
        check(sounding(), "the live clip sounds")
        before = position()
        check(db.send("CUEAUDIO OFF").startswith("OK"), "CUEAUDIO OFF")
        check(not sounding(), "OFF silences the cue on air")
        after = position()
        check(after >= before, "it carries on from where it was", "%.1f s -> %.1f s" % (before, after))
        check(db.send("CUEAUDIO ON").startswith("OK"), "CUEAUDIO ON")
        check(sounding(), "ON brings its sound back")
        again = position()
        check(again >= after, "still from where it was", "%.1f s -> %.1f s" % (after, again))
        # A bare CUEAUDIO is the inspector's and the cue row's click
        # (toggleSelectedAudioEnabled); OFF / ON above are setSelectedAudioEnabled.
        check(db.send("CUEAUDIO").startswith("OK"), "CUEAUDIO (the inspector's toggle)")
        check(not sounding(), "the toggle silences the cue on air")
        db.send("CUEAUDIO")
        check(sounding(), "the toggle brings it back")
        db.send("SELECT 2")
        db.send("CUEAUDIO OFF")
        check(sounding(), "the switch on a cue not on air leaves the live one sounding")
    print("\ncue audio live: %s" % ("all cases pass" if not failures else "%d FAILED" % failures))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
