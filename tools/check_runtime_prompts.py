"""The "install this" prompts are seen, on top, where their toggles are.

James 2026-12-12: on a friend's machine with only NDI Tools, NDI SENDING "made
part of the screen go grey" and stayed off. The NDI Runtime prompt had been
drawn BEFORE the Settings modal since v0.76.16: Settings covered the box,
only its dimmer showed, and it still took the next click. Nothing caught it
because this PC has every runtime, so the prompt never appeared here, and CI
never turned NDI on at all.

DECKBOY_TEST_NO_RUNTIMES=1 makes NDI and DeckLink look missing on any
machine. With Settings open on Video Outputs > Devices (where their toggles
are), for NDI ON and DECKLINK ON:

  - the command says it could not (ERR), and STATUS names the prompt that is
    up (prompt="NDI Runtime required") and where it was drawn (prompt_rect=);
  - a snap of the control window shows it ON TOP: the area it was drawn in
    has changed from the snap before it (a box drawn under Settings leaves
    that area as it was);
  - a click on the box's title closes it (the box takes the click, not the
    Settings page under it), and Settings is still open after.

Usage: python tools/check_runtime_prompts.py [--exe build/windows/Release/Deckboy.exe]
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
    os.environ["DECKBOY_TEST_NO_RUNTIMES"] = "1"
    from deckboy_harness import Deckboy
    harness = argparse.Namespace(exe=os.path.abspath(args.exe), port=free_port(), keep=False, ffmpeg="")

    with Deckboy(harness, "deckboy-runtime-prompts-", extra_args=["--settings", "3.2"]) as db:
        time.sleep(2.0)
        shots = [0]

        def snap():
            shots[0] += 1
            path = os.path.join(db.root, "prompt%d.bmp" % shots[0])
            db.send("UISNAP " + path)
            for _ in range(100):
                try:
                    with Image.open(path) as im:
                        return im.convert("RGB").copy()
                except (OSError, ValueError):
                    time.sleep(0.05)
            return None

        def prompt():
            first = db.send("STATUS").splitlines()[0]
            title = re.search(r'\bprompt="([^"]*)"', first)
            rect = re.search(r"\bprompt_rect=(-?\d+),(-?\d+),(\d+),(\d+)", first)
            return (title.group(1) if title else None), (tuple(int(v) for v in rect.groups()) if rect else None)

        title, _ = prompt()
        check(title == "", "no prompt to start with", repr(title))
        # The window's own width (the units prompt_rect is in).
        window_w = 0
        m = re.search(r"\bdesk_window=(\d+)x(\d+)", db.send("STATUS").splitlines()[0])
        if m:
            window_w = int(m.group(1))
        for verb, expected in (("NDI ON", "NDI Runtime required"),
                               ("DECKLINK ON", "Blackmagic Desktop Video required")):
            before = snap()
            reply = db.send(verb).strip()
            check(reply.startswith("ERR"), "%s says it could not" % verb, reply[:70])
            time.sleep(0.8)
            title, rect = prompt()
            check(title == expected, "%s: the prompt is up" % verb, title)
            after = snap()
            if not (before and after and rect and rect[2] > 0 and rect[3] > 0):
                check(False, "%s: snaps and the prompt's place" % verb, rect)
                continue
            # The rect is in the window's own units, the snap in its pixels.
            k = after.width / float(window_w) if window_w else 1.0
            x, y, w, h = (int(round(v * k)) for v in rect)
            box = (x + w // 8, y + h // 8, x + w - w // 8, y + h - h // 8)
            changed = ImageStat.Stat(ImageChops.difference(before.crop(box), after.crop(box))).mean
            level = sum(changed) / 3.0
            check(level > 12.0, "%s: drawn on top (its area changed)" % verb, "mean change %.1f" % level)
            # The title, top left inside the box: not its buttons.
            db.send("CLICK %d %d" % (rect[0] + rect[2] // 6, rect[1] + max(8, rect[3] // 10)))
            time.sleep(0.6)
            title, _ = prompt()
            check(title == "", "%s: a click on the box closes it" % verb, repr(title))
            # Closed, its area is Settings again, as before it opened: the
            # click reached the box, not the page under it.
            closed = snap()
            back = sum(ImageStat.Stat(ImageChops.difference(before.crop(box), closed.crop(box))).mean) / 3.0 \
                if closed else 999.0
            check(back < 4.0, "%s: Settings as it was under it" % verb, "mean change %.1f" % back)
    print("\nruntime prompts: %s" % ("all cases pass" if not failures else "%d FAILED" % failures))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
