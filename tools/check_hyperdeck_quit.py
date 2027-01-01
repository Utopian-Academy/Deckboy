#!/usr/bin/env python3
"""Deckboy quits while a HyperDeck controller stays connected and says nothing,
as a switcher does all show.

    python3 tools/check_hyperdeck_quit.py [--exe PATH]     (Linux and Mac)
"""
import argparse
import os
import signal
import socket
import subprocess
import sys
import tempfile
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from check_control_trust import free_port, session  # noqa: E402
from deckboy_testroot import populate  # noqa: E402

ROOT = Path(__file__).resolve().parent.parent


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--exe", default=str(ROOT / "build/Deckboy"))
    args = parser.parse_args()
    if sys.platform == "win32":
        print("SKIP: no gentle way to ask a headless Deckboy to quit on Windows")
        return 0
    (ROOT / "build").mkdir(exist_ok=True)
    work = Path(tempfile.mkdtemp(prefix="hyperdeck-quit-", dir=ROOT / "build"))
    populate(str(work))
    show = work / "data/default.deckboy"
    show.write_text("update_check\t0\nui_sounds\t0\nhyperdeck_enabled\t1\n", encoding="utf-8")
    port, deck_port = free_port(), free_port()
    env = dict(os.environ, DECKBOY_ROOT=str(work), DECKBOY_STATE_DIR=str(work / "state"), DECKBOY_PROJECT=str(show),
               DECKBOY_COMPANION_PORT=str(port), DECKBOY_HYPERDECK_PORT=str(deck_port),
               SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy", DECKBOY_RENDERER="software")
    with (work / "app.log").open("w", encoding="utf-8") as log:
        app = subprocess.Popen([args.exe, "--allow-multi-instance", str(show)], env=env, cwd=ROOT, stdout=log, stderr=log)
        try:
            deadline = time.time() + 60
            while True:
                try:
                    if (session("127.0.0.1", port, ["PING"]) or [""])[0].startswith("OK"):
                        break
                except OSError:
                    pass
                if time.time() > deadline or app.poll() is not None:
                    print("FAIL: Deckboy did not answer")
                    return 1
                time.sleep(0.3)
            with socket.create_connection(("127.0.0.1", deck_port), timeout=5) as controller:
                controller.settimeout(5)
                greeted = controller.recv(100).startswith(b"500")
                time.sleep(1)
                controller.sendall(b"stop\r\n")          # still listened to after a quiet second
                answered = b"200 ok" in controller.recv(100) or b"200 ok" in controller.recv(100)
                app.send_signal(signal.SIGTERM)
                try:
                    app.wait(timeout=8)
                    left = True
                except subprocess.TimeoutExpired:
                    left = False
        finally:
            app.kill()
            app.wait()
    for ok, label in ((greeted, "the controller was greeted"), (answered, "and answered after a quiet second"),
                      (left, "Deckboy quit with it still connected")):
        print(("ok   " if ok else "FAIL ") + label)
    return 0 if greeted and answered and left else 1


if __name__ == "__main__":
    sys.exit(main())
