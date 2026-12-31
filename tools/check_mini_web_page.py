#!/usr/bin/env python3
"""A web page open on the same computer cannot drive Deckboy Mini.

Runs the real Mini headless and sends its control port what a browser sends
when a page POSTs to it, with a command as the body. Mini must drop it, and
still answer a real controller.

    python3 tools/check_mini_web_page.py --exe PATH/deckboy-mini
"""
import argparse
import os
import socket
import subprocess
import sys
import tempfile
import time


def ask(port, text, wait=1.5):
    data = b""
    try:
        with socket.create_connection(("127.0.0.1", port), timeout=3) as sock:
            sock.settimeout(wait)
            sock.sendall(text.encode())
            while len(data) < 65536:
                chunk = sock.recv(4096)
                if not chunk:
                    break
                data += chunk
    except OSError:
        pass
    return data.decode(errors="replace")


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--exe", required=True)
    exe = os.path.abspath(parser.parse_args().exe)
    with socket.socket() as probe:
        probe.bind(("127.0.0.1", 0))
        port = probe.getsockname()[1]
    work = tempfile.mkdtemp(prefix="mini-web-page-")
    env = dict(os.environ, SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy")
    failures = 0
    with open(os.path.join(work, "mini.log"), "w", encoding="utf-8") as log:
        mini = subprocess.Popen([exe, "--port", str(port)], env=env, cwd=work, stdout=log, stderr=log)
        try:
            deadline = time.time() + 30
            while "OK" not in ask(port, "PING\n", 0.4):
                if time.time() > deadline or mini.poll() is not None:
                    print("FAIL: Mini did not answer; see " + log.name)
                    return 1
                time.sleep(0.3)
            body = "BLACKOUT ON\n"
            ask(port, "POST / HTTP/1.1\r\nHost: 127.0.0.1\r\nOrigin: https://example.com\r\n"
                      f"Content-Type: text/plain\r\nContent-Length: {len(body)}\r\n\r\n{body}")
            for ok, label in (("blackout=off" in ask(port, "STATUS\n"), "a web page's command was not run"),
                              ("OK" in ask(port, "BLACKOUT ON\n") and "blackout=on" in ask(port, "STATUS\n"),
                               "a real controller's was")):
                failures += not ok
                print(("ok   " if ok else "FAIL ") + label)
        finally:
            mini.kill()
            mini.wait()
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
