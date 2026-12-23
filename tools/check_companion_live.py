#!/usr/bin/env python3
"""Does a running Deckboy take what the Companion module's new buttons send?

The module's own tests say what each action sends. Only the desk can say
whether it takes it, and whether STATUS then lights the button. So this starts
a desk with two playlists and a tone on each, and has the module's own code
press its buttons (companion-module-utopianacademy-deckboy/tools/
live-actions.js): the DJ decks, the turntable, the music tracker, scores, end
actions and the rest. Then again with Encryption (HTTPS) on, which must not
touch the control port.

    xvfb-run -a python3 tools/check_companion_live.py --exe ./build/Deckboy

Needs Node (any version the module's code runs on); no npm packages.
"""

import os
import shutil
import subprocess
import sys

import deckboy_harness as harness

MODULE = os.path.join(harness.REPO, "companion-module-utopianacademy-deckboy")


def main():
    args = harness.parse_args(__doc__, 5643)
    fails = []
    node = shutil.which("node")
    if not node:
        print("FAIL: no node on PATH")
        return 1
    with harness.Deckboy(args, "companion-live-") as desk:
        desk.send("DECKADD")
        for deck in (1, 2):
            desk.send("DECK %d" % deck)
            desk.send("TONECUE")
            desk.send("SELECT LAST")
        desk.send("DECK 1")
        for https in ("OFF", "ON"):
            reply = desk.send("WEBMONITOR HTTPS " + https)
            print("Encryption %s: %s" % (https, reply[:80]))
            if not reply.startswith("OK"):
                fails.append("WEBMONITOR HTTPS %s was refused" % https)
            script = "live-actions.js" if https == "OFF" else "live-check.js"
            run = subprocess.run([node, os.path.join(MODULE, "tools", script), "127.0.0.1", str(args.port)],
                                 capture_output=True, text=True, timeout=150)
            print(run.stdout[-7000:] + run.stderr[-1500:])
            if run.returncode != 0:
                fails.append("%s, with encryption %s" % (script, https.lower()))
    return harness.finish("companion live", fails, [])


if __name__ == "__main__":
    sys.exit(main())
