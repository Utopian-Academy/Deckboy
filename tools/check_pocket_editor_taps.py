#!/usr/bin/env python3
"""Pocket: a tap while a text is being typed does not press what is under it.

James 2026-12-16: setting the REMOTE PASSPHRASE "takes me out of the menu".
The editor is drawn over the page it was opened from, and a tap went
through it to the control below -- "< MENU" sits at the bottom of the page,
where a thumb lands -- so the PHONE page was gone. Now a tap away from the
editor finishes the text as Enter does and presses nothing.

On the desktop Pocket, in a folder of its own (DECKBOY_POCKET_HOME):
MENU > PHONE, REMOTE EDIT (the editor, as SET A PASSPHRASE opens it), a tap
on "< MENU"; the page must still be PHONE and the editor closed.

    py -3 tools/check_pocket_editor_taps.py --exe build/windows/Release/deckboy-pocket.exe
"""
import argparse
import os
import re
import socket
import subprocess
import sys
import tempfile
import time


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--exe", required=True)
    ap.add_argument("--port", type=int, default=5543)
    args = ap.parse_args()
    home = tempfile.mkdtemp(prefix="deckboy-pocket-taps-")
    env = dict(os.environ, DECKBOY_POCKET_HOME=home, DECKBOY_POCKET_PORT=str(args.port))

    def send(command):
        with socket.create_connection(("127.0.0.1", args.port), 3) as s:
            s.settimeout(3)
            s.sendall((command + "\n").encode())
            data = b""
            while b"\n" not in data:
                chunk = s.recv(65536)
                if not chunk:
                    break
                data += chunk
            return data.decode(errors="replace").strip()

    def view():
        m = re.search(r"menu=(\S+) editing=(\S+)", send("REMOTE STATUS"))
        return (m.group(1), m.group(2)) if m else None

    proc = subprocess.Popen([os.path.abspath(args.exe)], env=env, cwd=os.path.dirname(os.path.abspath(args.exe)),
                            stdout=open(os.path.join(home, "out.txt"), "w"), stderr=subprocess.STDOUT)
    failures = []
    try:
        for _ in range(60):
            try:
                send("PING")
                break
            except OSError:
                time.sleep(0.5)
        time.sleep(2)
        send("VIEW MENU PHONE")
        time.sleep(0.5)
        send("REMOTE EDIT")
        time.sleep(0.5)
        before = view()
        if before != ("4", "pass"):
            failures.append("the passphrase editor did not open on PHONE: %s" % (before,))
        # "< MENU": the left half of the button row at the bottom of the
        # menu panel (480x1040 window: about 137, 990).
        send("TOUCH DOWN 137 990")
        time.sleep(0.15)
        send("TOUCH UP 137 990")
        time.sleep(0.6)
        after = view()
        print("before the tap: %s, after: %s" % (before, after))
        if after != ("4", "none"):
            failures.append("after a tap on < MENU while typing: %s (want the PHONE page kept, the editor closed)"
                            % (after,))
    finally:
        try:
            send("QUIT")
        except OSError:
            pass
        time.sleep(1)
        if proc.poll() is None:
            proc.terminate()
    for f in failures:
        print("FAIL: " + f)
    print("PASS" if not failures else "pocket editor taps: %d FAILED" % len(failures))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
