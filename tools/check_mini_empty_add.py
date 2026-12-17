#!/usr/bin/env python3
"""Mini started with nothing plays the clip it is then given -- ten times over.

The Pi runner fails this now and then (since 12-12: "ADD -> OK ADD; then NOT
played (decoded=0)", 4 of 5 runs on 12-16), never on Windows or in WSL. One
try a run cannot tell a flake from a fault, so it is tried ten times, and a
failure prints what the engine saw when it ended the cue ("mini: cue ended
..."). --mini-lib puts a library folder in front for Mini alone (an unpacked
build beside /opt/ffmpeg-mini), so the clip is still made by the system ffmpeg.

    python3 tools/check_mini_empty_add.py --exe build/deckboy-mini [--mini-lib /opt/ffmpeg-mini/lib] [--tries 10]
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
    ap.add_argument("--mini-lib", default="")
    ap.add_argument("--tries", type=int, default=10)
    ap.add_argument("--port", type=int, default=5873)
    args = ap.parse_args()
    work = tempfile.mkdtemp(prefix="deckboy-mini-empty-add-")
    clip = os.path.join(work, "clip.mp4")
    subprocess.run(["ffmpeg", "-v", "error", "-y", "-f", "lavfi", "-i", "testsrc2=s=640x360:r=25:d=8",
                    "-f", "lavfi", "-i", "sine=frequency=440:sample_rate=48000", "-t", "8",
                    "-c:v", "libx264", "-pix_fmt", "yuv420p", "-c:a", "aac", clip], check=True)
    env = dict(os.environ, SDL_AUDIO_DRIVER="dummy")
    if sys.platform.startswith("linux") and "SDL_VIDEO_DRIVER" not in os.environ:
        env["SDL_VIDEO_DRIVER"] = "offscreen"
    if args.mini_lib:
        env["LD_LIBRARY_PATH"] = args.mini_lib + os.pathsep + env.get("LD_LIBRARY_PATH", "")

    def send(command):
        with socket.create_connection(("127.0.0.1", args.port), 3) as s:
            s.settimeout(3)
            s.sendall((command + "\n").encode())
            data = b""
            end = time.monotonic() + 3
            while time.monotonic() < end:
                try:
                    chunk = s.recv(65536)
                except socket.timeout:
                    break
                if not chunk:
                    break
                data += chunk
                if command != "STATUS" and b"\n" in data:
                    break
                if command == "STATUS" and b"DECK 1" in data and data.endswith(b"\n"):
                    break
            return data.decode(errors="replace")

    failed = 0
    for i in range(args.tries):
        log_path = os.path.join(work, "try%02d.log" % i)
        with open(log_path, "w") as log:
            proc = subprocess.Popen([os.path.abspath(args.exe), "--plain", "--window", "--volume", "0",
                                     "--port", str(args.port)], env=env, cwd=work,
                                    stdin=subprocess.DEVNULL, stdout=log, stderr=subprocess.STDOUT)
            try:
                for _ in range(120):
                    try:
                        send("PING")
                        break
                    except OSError:
                        if proc.poll() is not None:
                            break
                        time.sleep(0.25)
                added = send("ADD " + clip).strip()
                # Up to 20 s for the first frame (see check_mini_package: the
                # runner's software OpenGL builds its NV12 path at the first
                # picture, 3-8 s), and how long it took.
                added_at = time.monotonic()
                decoded = shown = 0
                status = ""
                while time.monotonic() - added_at < 20.0:
                    time.sleep(0.5)
                    status = send("STATUS")
                    decoded = int((re.search(r"decoded=(\d+)", status) or [0, "0"])[1])
                    shown = int((re.search(r"frames_shown=(\d+)", status) or [0, "0"])[1])
                    if decoded >= 5 and shown >= 1:
                        break
                first_frame = time.monotonic() - added_at
                played = decoded >= 5 and shown >= 1
                try:
                    send("QUIT")
                except OSError:
                    pass
            finally:
                try:
                    proc.wait(timeout=10)
                except subprocess.TimeoutExpired:
                    proc.kill()
        text = open(log_path, errors="replace").read()
        ended = [line for line in text.splitlines() if "cue ended" in line or "end of list" in line or "a frame took" in line or "decoders opened" in line]
        print("try %d: ADD -> %s; %s in %.1f s (decoded=%d, frames_shown=%d) %s"
              % (i + 1, added, "played" if played else "NOT played", first_frame, decoded, shown, " | ".join(ended)))
        if not played:
            failed += 1
            print(text[-1500:])
    print("mini empty add: %s" % ("all %d played" % args.tries if not failed else "%d of %d NOT played" % (failed, args.tries)))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
