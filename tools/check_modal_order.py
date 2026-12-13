"""What is drawn on top takes the click: the Dashboard over Settings.

Audit 2026-12-12 (F6): the Dashboard is drawn after the Settings modal, so a
Dashboard opened over Settings (DASH from a controller) showed on top, but
the click handler asked Settings first: Settings took the clicks meant for
the Dashboard. Now the Dashboard is asked first, as it is drawn.

With Settings open:
  - DASH TILES shows the Dashboard over it;
  - a click outside the Dashboard's panel closes the Dashboard (as it does
    with Settings closed) -- it is not handed to the Settings page;
  - Settings is then exactly as it was before the Dashboard opened (snaps).

Usage: python tools/check_modal_order.py [--exe build/windows/Release/Deckboy.exe]
"""

import argparse
import os
import re
import sys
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
    from PIL import Image, ImageChops, ImageStat
    os.environ["SDL_AUDIO_DRIVER"] = "dummy"
    os.environ["SDL_AUDIODRIVER"] = "dummy"
    os.environ["DECKBOY_HIDE_WINDOWS"] = "1"
    from deckboy_harness import Deckboy
    harness = argparse.Namespace(exe=os.path.abspath(args.exe), port=free_port(), keep=False, ffmpeg="")

    with Deckboy(harness, "deckboy-modal-order-", extra_args=["--settings", "3"]) as db:
        time.sleep(2.0)
        shots = [0]

        def snap():
            shots[0] += 1
            path = os.path.join(db.root, "modal%d.bmp" % shots[0])
            db.send("UISNAP " + path)
            for _ in range(100):
                try:
                    with Image.open(path) as im:
                        return im.convert("RGB").copy()
                except (OSError, ValueError):
                    time.sleep(0.05)
            return None

        def diff(a, b):
            return sum(ImageStat.Stat(ImageChops.difference(a, b)).mean) / 3.0 if a and b else 999.0

        settings = snap()
        reply = db.send("DASH TILES").strip()
        check(reply.startswith("OK"), "DASH TILES over Settings", reply[:60])
        time.sleep(0.8)
        dashed = snap()
        check(diff(settings, dashed) > 5.0, "the Dashboard is drawn over Settings", "mean change %.1f" % diff(settings, dashed))
        reply = db.send("CLICK 10 500").strip()
        state = re.search(r"\bdash=(\d)", reply)
        check(state is not None and state.group(1) == "0", "a click outside it closes the Dashboard",
              reply[reply.find("["):][:60] if "[" in reply else reply[:60])
        time.sleep(0.8)
        after = snap()
        check(diff(settings, after) < 4.0, "and Settings is as it was (the click did not reach it)",
              "mean change %.1f" % diff(settings, after))
    print("\nmodal order: %s" % ("all cases pass" if not failures else "%d FAILED" % failures))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
