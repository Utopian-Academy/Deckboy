"""A new user's first fifteen minutes, on a machine that has never had Deckboy.

WHY THIS EXISTS. Every other check runs the build tree on a machine that
already has everything: the SDKs, ffmpeg on PATH, a state folder from earlier
runs. A fault that only shows on someone else's computer -- a runtime that is
not there, a path that exists only here, a first launch that differs from a
returning one -- passes them all. This one takes the DOWNLOAD (the portable
zip, as published) onto a fresh Windows runner, with NDI Tools installed the
way a user installs them, and does what a new user does in their first
session. James approved it as the audit's third safeguard (2026-12-12; NDI
Tools' licence accepted in CI: "i ok").

What it does, in order, with a screenshot at each step (--shots):
  1. unpack the zip and start Deckboy.exe from it, with nothing set but the
     remote port it already listens on (5510): no DECKBOY_ROOT, no state
     folder, so the portable build keeps its state beside its own data;
  2. the version it reports is the zip's, and its bundled ffmpeg and ffprobe
     run (the startup check says so);
  3. drop a clip onto the desk (real OS drop events) and take it;
  4. turn the output on: the clip is on it;
  5. turn NDI on: an NDI receiver (NDI Tools' runtime) finds the source and
     gets frames;
  6. record three seconds: a file that holds video;
  7. confirm autosave, close the window: it exits cleanly, no crash log;
  8. start it again: the show comes back with the clip in it.
The sound device is SDL's dummy (a runner has none); everything else is as
shipped.

    python tools/check_fresh_machine.py --zip Deckboy-0.99.436-windows-x64.zip [--shots dir]
"""

import argparse
import ctypes
import glob
import os
import re
import socket
import subprocess
import sys
import tempfile
import time
import zipfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

PORT = 5510
fails = []


def note(name, ok, info=""):
    print("  %-60s %s" % (name, "ok" if ok else "FAIL  " + str(info)), flush=True)
    if not ok:
        fails.append(name)


def send(command, timeout=10.0):
    with socket.create_connection(("127.0.0.1", PORT), timeout=timeout) as s:
        s.settimeout(timeout)
        s.sendall((command + "\n").encode())
        try:
            return s.recv(65536).decode(errors="replace").strip()
        except OSError:
            return ""


def wait_answering(proc, seconds=120):
    end = time.time() + seconds
    while time.time() < end:
        if proc.poll() is not None:
            return False
        try:
            if send("HELP", 2.0):
                return True
        except OSError:
            time.sleep(0.5)
    return False


def close_windows_of(pid):
    """WM_CLOSE to every top-level window of the process: the window's X."""
    user32 = ctypes.windll.user32
    user32.GetWindowThreadProcessId.argtypes = [ctypes.c_void_p, ctypes.POINTER(ctypes.c_ulong)]
    user32.IsWindowVisible.argtypes = [ctypes.c_void_p]
    user32.PostMessageW.argtypes = [ctypes.c_void_p, ctypes.c_uint, ctypes.c_size_t, ctypes.c_ssize_t]
    found = []

    @ctypes.WINFUNCTYPE(ctypes.c_bool, ctypes.c_void_p, ctypes.c_void_p)
    def each(hwnd, _):
        owner = ctypes.c_ulong()
        user32.GetWindowThreadProcessId(hwnd, ctypes.byref(owner))
        if owner.value == pid and user32.IsWindowVisible(hwnd):
            found.append(hwnd)
        return True
    user32.EnumWindows(each, 0)
    for hwnd in found:
        user32.PostMessageW(hwnd, 0x0010, 0, 0)   # WM_CLOSE
    return len(found)


def main():
    global PORT
    ap = argparse.ArgumentParser()
    ap.add_argument("--zip", required=True)
    ap.add_argument("--shots", default="fresh-machine-shots")
    ap.add_argument("--port", type=int, default=PORT, help="isolated local control port (default: 5510)")
    args = ap.parse_args()
    if not 1 <= args.port <= 65535:
        ap.error("--port must be between 1 and 65535")
    PORT = args.port
    zips = glob.glob(args.zip)
    if not zips:
        print("no zip matches %s" % args.zip)
        return 1
    zpath = os.path.abspath(zips[0])
    version = re.search(r"Deckboy-([0-9.]+)-windows", os.path.basename(zpath))
    version = version.group(1) if version else ""
    shots = os.path.abspath(args.shots)
    os.makedirs(shots, exist_ok=True)
    appdata = os.path.join(os.environ.get("APPDATA", ""), "Deckboy")
    print("check: a new user's first fifteen minutes (%s)\n" % os.path.basename(zpath))
    note("this machine has never run Deckboy (%APPDATA%\\Deckboy absent)", not os.path.exists(appdata), appdata)
    if fails:
        return 1
    with socket.socket() as probe:
        if probe.connect_ex(("127.0.0.1", PORT)) == 0:
            note("the test port is unused", False, PORT)
            return 1

    # Never delete an existing Desktop/Deckboy when run by a developer.
    desktop = os.path.join(os.path.expanduser("~"), "Desktop")
    os.makedirs(desktop, exist_ok=True)
    home = tempfile.mkdtemp(prefix="Deckboy-fresh-", dir=desktop)
    with zipfile.ZipFile(zpath) as z:
        z.extractall(home)
    exes = glob.glob(os.path.join(home, "**", "Deckboy.exe"), recursive=True)
    note("the zip holds Deckboy.exe", bool(exes), home)
    if not exes:
        return 1
    exe = exes[0]
    bundled = os.path.dirname(exe)
    state = os.path.join(bundled, "data")
    ffmpeg = next(iter(glob.glob(os.path.join(bundled, "**", "ffmpeg.exe"), recursive=True)), "")
    ffprobe = next(iter(glob.glob(os.path.join(bundled, "**", "ffprobe.exe"), recursive=True)), "")
    note("it carries its own ffmpeg and ffprobe", bool(ffmpeg) and bool(ffprobe))
    if fails:
        return 1
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", SDL_AUDIO_DRIVER="dummy")
    env["DECKBOY_COMPANION_PORT"] = str(PORT)
    for leak in ("DECKBOY_ROOT", "DECKBOY_STATE_DIR", "DECKBOY_PROJECT", "DECKBOY_FFMPEG", "DECKBOY_FFPROBE",
                 "DECKBOY_HIDE_WINDOWS"):
        env.pop(leak, None)
    # ffmpeg is not on a user's PATH: take every ffmpeg folder off this one.
    env["PATH"] = os.pathsep.join(p for p in env.get("PATH", "").split(os.pathsep)
                                  if not glob.glob(os.path.join(p, "ffmpeg*.exe")))

    def snap(name):
        path = os.path.join(shots, name + ".bmp")
        send("UISNAP " + path)
        time.sleep(1.5)
        note("screenshot: " + name, os.path.isfile(path), path)
        return path

    proc = subprocess.Popen([exe], cwd=bundled, env=env)
    try:
        started = wait_answering(proc)
        note("it starts and answers", started, "never answered on %d" % PORT)
        if not started:
            return 1
        time.sleep(3.0)
        snap("01-first-launch")

        # 2. Who it is, and its own tools.
        said = subprocess.run([exe, "--version"], capture_output=True, text=True, env=env).stdout.strip()
        note("it reports the zip's version", bool(version) and said.endswith(version), (version, said))
        logs = glob.glob(os.path.join(state, "**", "deckboy-render.log"), recursive=True)
        log = open(logs[0], encoding="utf-8", errors="replace").read() if logs else ""
        note("the portable build keeps its state beside its data", bool(logs), state)
        note("its bundled ffmpeg and ffprobe run", "media tools: ffmpeg and ffprobe run" in log,
             [l for l in log.splitlines() if "media tools" in l][-1:] or "no line")
        send("KEY Escape")
        time.sleep(1.0)
        snap("02-desk")

        # 3. A clip, dropped on the desk the way a user drags one in.
        work = tempfile.mkdtemp(prefix="fresh-")
        clip = os.path.join(work, "my first clip.mp4")
        subprocess.run([ffmpeg, "-v", "error", "-y", "-f", "lavfi", "-i", "color=c=blue:s=1280x720:r=30:d=30",
                        "-f", "lavfi", "-i", "sine=frequency=440:duration=30", "-c:v", "libx264",
                        "-pix_fmt", "yuv420p", "-c:a", "aac", "-shortest", clip], check=True)
        listing = os.path.join(work, "drop.txt")
        open(listing, "w", encoding="utf-8").write(clip + "\n")
        m = re.search(r"cues=(\d+)", send("DROPTEST"))
        before = int(m.group(1)) if m else 0
        send("DROPTEST " + listing + " 400 300")
        cues = before
        for _ in range(60):
            m = re.search(r"cues=(\d+)", send("DROPTEST"))
            cues = int(m.group(1)) if m else cues
            if cues > before:
                break
            time.sleep(0.5)
        note("a dropped clip becomes a cue", cues > before, (before, cues))
        send("SELECT %d" % cues)
        send("TAKE")
        time.sleep(2.0)
        playing = "status=Playing" in send("STATUS")
        note("TAKE plays it", playing, send("STATUS")[:160])
        snap("03-playing")

        # 4. The output.
        send("OUTPUT SELECT 1")
        send("OUTPUT ON")
        rgb = (-1.0, -1.0, -1.0)
        for _ in range(20):
            m = re.search(r"r=([\d.]+) g=([\d.]+) b=([\d.]+)", send("OUTPROBE 1 0.5 0.5"))
            rgb = tuple(float(v) for v in m.groups()) if m else rgb
            if rgb[2] > 0.7 and rgb[0] < 0.3:
                break
            time.sleep(0.5)
        note("the output shows the clip (blue)", rgb[2] > 0.7 and rgb[0] < 0.3, rgb)
        snap("04-output")

        # 5. NDI, through the runtime NDI Tools installed.
        import check_ndi_only
        lib, tally = check_ndi_only.ndi_library()
        note("NDI Tools' runtime loads here", lib is not None)
        name = "fresh-machine-%d" % os.getpid()
        send("NDINAME " + name)
        reply = send("NDI ON")
        note("NDI ON", reply.startswith("OK"), reply[:100])
        time.sleep(2.0)
        out = [l for l in send("STATUS").splitlines() if l.startswith("OUTPUT 1 ")]
        note("STATUS: the output sends NDI", bool(out) and "ndi=on" in out[0], out[0][:200] if out else "")
        if lib:
            full, url = tally.find_source(lib, name)
            note("an NDI receiver finds it", full is not None, full or "not found")
            if full:
                keep = (full.encode(), url.encode() if url else None, b"fresh-machine")
                receiver = lib.NDIlib_recv_create_v3(ctypes.byref(
                    tally.RecvCreate(tally.Source(keep[0], keep[1]), 0, 100, False, keep[2])))
                frames, end = 0, time.time() + 4.0
                while time.time() < end:
                    frame = check_ndi_only.VideoFrame()
                    if lib.NDIlib_recv_capture_v2(receiver, ctypes.byref(frame), None, None, 200) == 1:
                        frames += 1
                        lib.NDIlib_recv_free_video_v2(receiver, ctypes.byref(frame))
                lib.NDIlib_recv_destroy(receiver)
                note("and gets frames (over 10 a second)", frames / 4.0 > 10, "%.1f/s" % (frames / 4.0))
        snap("05-ndi")

        # 6. A recording.
        recordings = glob.glob(os.path.join(state, "**", "recordings"), recursive=True)
        before_files = set(glob.glob(os.path.join(recordings[0], "*"))) if recordings else set()
        send("RECORD START")
        time.sleep(3.0)
        send("RECORD STOP")
        made, size = "", 0
        for _ in range(40):
            recordings = glob.glob(os.path.join(state, "**", "recordings"), recursive=True)
            new = sorted(set(glob.glob(os.path.join(recordings[0], "*"))) - before_files) if recordings else []
            if new and os.path.getsize(new[-1]) > 0 and os.path.getsize(new[-1]) == size:
                made = new[-1]
                break
            size = os.path.getsize(new[-1]) if new else 0
            time.sleep(0.5)
        frames = 0
        if made:
            probe = subprocess.run([ffprobe, "-v", "error", "-count_frames", "-select_streams", "v:0",
                                    "-show_entries", "stream=nb_read_frames", "-of", "csv=p=0", made],
                                   capture_output=True, text=True)
            frames = int(probe.stdout.strip() or 0) if probe.stdout.strip().isdigit() else 0
        note("RECORD makes a file with video in it", frames > 30, (made, frames))

        # 7. The scratch show is autosaved. There is no SAVE remote verb;
        # Ctrl+S on an unnamed show opens a native Save As dialog.
        saved = os.path.join(state, "default.deckboy")
        saved_clip = False
        for _ in range(40):
            if os.path.isfile(saved):
                with open(saved, encoding="utf-8", errors="replace") as handle:
                    saved_clip = "my first clip.mp4" in handle.read()
                if saved_clip:
                    break
            time.sleep(0.25)
        note("autosave holds the imported clip", saved_clip, saved)
        send("STOP")
        send("NDI OFF")
        send("OUTPUT OFF")
        time.sleep(1.0)
        note("the window closes when asked", close_windows_of(proc.pid) > 0)
        try:
            code = proc.wait(timeout=30)
        except subprocess.TimeoutExpired:
            code = None
        note("and Deckboy exits cleanly", code == 0, code)
        if code is None:
            return 1  # Keep ownership so finally can stop this process.
        crashes = glob.glob(os.path.join(state, "**", "*crash*.log"), recursive=True)
        note("no crash log", not crashes, crashes)

        # 8. The next day: it opens again, with the show.
        proc = subprocess.Popen([exe], cwd=bundled, env=env)
        started = wait_answering(proc)
        note("it starts a second time", started, "never answered")
        if not started:
            return 1
        time.sleep(3.0)
        m = re.search(r"cues=(\d+)", send("DROPTEST"))
        note("the show comes back with the clip in it", m is not None and int(m.group(1)) >= cues,
             m.group(0) if m else send("DROPTEST")[:80])
        snap("06-second-launch")
    finally:
        if proc.poll() is None:
            close_windows_of(proc.pid)
            try:
                proc.wait(timeout=20)
            except subprocess.TimeoutExpired:
                proc.kill()

    # Screens as PNG for the artifact, when the bundled ffmpeg can.
    for bmp in glob.glob(os.path.join(shots, "*.bmp")):
        subprocess.run([ffmpeg, "-v", "error", "-y", "-i", bmp, bmp[:-4] + ".png"])
        if os.path.exists(bmp[:-4] + ".png"):
            os.remove(bmp)
    print()
    if fails:
        print("FAIL: %d: %s" % (len(fails), ", ".join(fails)))
        return 1
    print("all ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
