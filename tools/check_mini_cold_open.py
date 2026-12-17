#!/usr/bin/env python3
"""A short first clip survives a decoder open longer than the clip itself."""
import argparse
import os
from pathlib import Path
import re
import socket
import subprocess
import tempfile
import time


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--exe", required=True)
    # A library folder for Mini alone (an unpacked build beside /opt/ffmpeg-mini):
    # the clip is still made by the system ffmpeg, which has an H.264 encoder.
    ap.add_argument("--mini-lib", default="")
    args = ap.parse_args()
    work = Path(tempfile.mkdtemp(prefix="deckboy-mini-cold-"))
    clip = work / "short.mp4"
    subprocess.run(["ffmpeg", "-v", "error", "-y", "-f", "lavfi", "-i",
                    "testsrc2=s=320x180:r=25:d=0.4", "-c:v", "libx264", str(clip)], check=True)
    with socket.socket() as reservation:
        reservation.bind(("127.0.0.1", 0))
        port = reservation.getsockname()[1]
    env = dict(os.environ, SDL_VIDEO_DRIVER="dummy", SDL_AUDIO_DRIVER="dummy",
               SDL_AUDIODRIVER="dummy", DECKBOY_RENDERER="software",
               DECKBOY_TEST_INPROC_OPEN_DELAY_MS="1500", DECKBOY_ROOT=str(work))
    if args.mini_lib:
        env["LD_LIBRARY_PATH"] = args.mini_lib + os.pathsep + env.get("LD_LIBRARY_PATH", "")

    def send(command):
        with socket.create_connection(("127.0.0.1", port), 3) as sock:
            sock.settimeout(3)
            sock.sendall((command + "\n").encode())
            data = b""
            while True:
                chunk = sock.recv(65536)
                if not chunk:
                    break
                data += chunk
                if (command != "STATUS" and b"\n" in data) or data.count(b"\n") >= 3:
                    break
            return data.decode(errors="replace")

    with (work / "app.log").open("w") as log:
        proc = subprocess.Popen([str(Path(args.exe).resolve()), "--plain", "--window",
                                 "--volume", "0", "--hold", "--port", str(port)],
                                env=env, cwd=work, stdin=subprocess.DEVNULL, stdout=log, stderr=log)
        try:
            deadline = time.monotonic() + 20
            while time.monotonic() < deadline:
                try:
                    if send("PING").startswith("OK"):
                        break
                except OSError:
                    time.sleep(.1)
            assert send("ADD " + str(clip)).startswith("OK"), str(work)
            started = time.monotonic()
            time.sleep(.8)
            waiting = send("STATUS")
            assert "pos=00:00.0" in waiting and "status=Playing" in waiting, (waiting, str(work))
            shown = 0
            while time.monotonic() - started < 8:
                status = send("STATUS")
                shown = int((re.search(r"frames_shown=(\d+)", status) or [0, "0"])[1])
                if shown:
                    break
                time.sleep(.05)
            assert shown > 0, (status, str(work))
            send("QUIT")
        finally:
            if proc.poll() is None:
                proc.terminate()
            proc.wait(timeout=10)
    print("PASS: 0.4-second first clip displays after a 1.5-second decoder open; " + str(work))


if __name__ == "__main__":
    main()
