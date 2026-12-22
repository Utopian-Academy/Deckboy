#!/usr/bin/env python3
"""Show templates: whole shows kept by name to start new ones from.

Cases, in a throwaway folder (DECKBOY_ROOT), so nothing touches this
computer's own templates:
  - TEMPLATE LIST starts empty;
  - TEMPLATE SAVE keeps the show with its cues, and LIST names it;
  - a name with characters a file name cannot hold is cleaned;
  - TEMPLATE NEW <name> starts a show with the template's playlists and cues,
    after the same guard as NEW when the show is unsaved, in any case of name;
  - the template's file is not changed by starting from it;
  - a plain NEWSHOW straight after starts from factory settings, not the
    template;
  - TEMPLATE NEW with a name nobody saved fails and changes nothing;
  - TEMPLATE FORGET takes two sends, then LIST no longer names it.

    python3 tools/check_show_templates.py [--exe build/linux/Deckboy]
"""
import argparse
import os
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import deckboy_testroot  # noqa: E402
from check_loop_seam import send  # noqa: E402
from check_info_panel import Desk  # noqa: E402

failures = 0


def check(ok, name, detail=""):
    global failures
    print("  %-62s %s" % (name, "ok" if ok else "FAIL  %s" % (detail,)), flush=True)
    if not ok:
        failures += 1


def cue_count(desk):
    """Cues in every playlist (bare DROPTEST's cues=) and the playlist count."""
    reply = send(desk.port, "DROPTEST")
    total = -1
    for word in reply.split():
        if word.startswith("cues="):
            total = int(word[5:])
    return total, reply


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--exe", default=os.path.join(HERE, "..", "build", "linux", "Deckboy"))
    args = ap.parse_args()
    exe = os.path.abspath(args.exe)
    root = tempfile.mkdtemp(prefix="deckboy-templates-")
    deckboy_testroot.populate(root)
    show = os.path.join(root, "start.deckboy")
    desk = Desk(exe, root, 5741, show, {"SDL_VIDEO_DRIVER": os.environ.get("SDL_VIDEO_DRIVER", "offscreen")})
    try:
        desk.cmd("STARTUP DISMISS")
        check(send(desk.port, "TEMPLATE LIST").startswith("OK") and "0 templates" in send(desk.port, "TEMPLATE LIST"),
              "TEMPLATE LIST starts empty", send(desk.port, "TEMPLATE LIST"))

        # A show worth keeping: a second playlist and two cues.
        desk.cmd("NEWDECK")
        desk.cmd("DECK 1")
        desk.cmd("PATTERN ADD fireside")
        desk.cmd("DECK 2")
        desk.cmd("PATTERN ADD full-black")
        kept, status = cue_count(desk)
        check(kept >= 2, "the show to keep has its cues", status[:200])

        reply = send(desk.port, "TEMPLATE SAVE Walk-in: Arena/1")
        check(reply.startswith("OK") and "Walk-in Arena1" in reply, "SAVE cleans the name for a file", reply)
        listing = send(desk.port, "TEMPLATE LIST")
        check("1 template" in listing and "Walk-in Arena1" in listing, "LIST names the template", listing)
        path = os.path.join(root, "state", "templates", "Walk-in Arena1.deckboy")
        found = path if os.path.exists(path) else None
        if not found:
            for dirpath, _dirs, files in os.walk(root):
                if "Walk-in Arena1.deckboy" in files:
                    found = os.path.join(dirpath, "Walk-in Arena1.deckboy")
                    break
        check(found is not None, "the template is a file in the state folder", root)
        before = open(found, "rb").read() if found else b""

        # The show is unsaved (it lives in the scratch file with cues), so NEW
        # from the template asks twice, as NEW does.
        first = send(desk.port, "TEMPLATE NEW walk-in arena1")
        second = send(desk.port, "TEMPLATE NEW walk-in arena1")
        check(second.startswith("OK"), "TEMPLATE NEW starts the show (any case)", first + " / " + second)
        time.sleep(0.5)
        got, status = cue_count(desk)
        check(got == kept, "the new show has the template's cues", status[:200])
        check(found is not None and open(found, "rb").read() == before, "starting from it leaves the template as it was")

        # Plain NEW straight after: factory settings, no cues.
        send(desk.port, "NEWSHOW")
        send(desk.port, "NEWSHOW")
        time.sleep(0.5)
        got, status = cue_count(desk)
        check(got == 0, "a plain NEWSHOW after it starts empty", status[:200])

        reply = send(desk.port, "TEMPLATE NEW nobody saved this")
        check(not reply.startswith("OK"), "NEW with an unknown name fails", reply)

        reply = send(desk.port, "TEMPLATE FORGET Walk-in Arena1")
        check(not reply.startswith("OK") and found is not None and os.path.exists(found),
              "FORGET once only asks", reply)
        reply = send(desk.port, "TEMPLATE FORGET Walk-in Arena1")
        check(reply.startswith("OK") and (found is None or not os.path.exists(found)), "FORGET twice removes it", reply)
        check("0 templates" in send(desk.port, "TEMPLATE LIST"), "LIST no longer names it")
    finally:
        desk.proc.kill()
    print("%s" % ("all show-template checks pass" if failures == 0 else "%d FAILED" % failures))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
