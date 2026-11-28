#!/usr/bin/env python3
"""NDI tally as the cue: a real NDI receiver puts the desk's output on program.

Settings > Network > TALLY TRIGGERS > NDI receiver WATCHING makes the desk
TAKE when a receiver puts its NDI output on program, and do the "when taken
off air" action when it comes off. This drives it with a real receiver made
from the installed NDI runtime (ctypes), on this computer:

  - a receiver that connects with the output OFF program, then cuts to it:
    the desk takes (before 2026-11-28 the first cut was swallowed);
  - the cut away: the off-air action (STOP here) runs;
  - a receiver that connects with the output already ON program (a switcher
    that had it on air when the desk started): no take, that is a state;
  - a receiver that goes away while on program: no off-air action, that is
    the network, not the operator;
  - a renamed sender (made again) starts from its own first reading.

DECKBOY_NDI_TALLY_LOG makes the desk write each change of tally and receiver
count with its own clock; the join and leave delays are printed from it.

Needs the NDI runtime (or SDK) installed and a Deckboy built with the NDI SDK.

    py -3 tools/check_ndi_tally.py [--exe build/windows/Release/Deckboy.exe]
"""
import argparse
import ctypes
import os
import re
import subprocess
import sys
import tempfile
import time
import uuid

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import deckboy_testroot  # noqa: E402
from check_loop_seam import build_clip, send  # noqa: E402

failures = 0


def check(ok, name, detail=""):
    global failures
    print("  %-66s %s" % (name, "ok" if ok else "FAIL  %s" % (detail,)), flush=True)
    if not ok:
        failures += 1


class Source(ctypes.Structure):
    _fields_ = [("p_ndi_name", ctypes.c_char_p), ("p_url_address", ctypes.c_char_p)]


class FindCreate(ctypes.Structure):
    _fields_ = [("show_local_sources", ctypes.c_bool), ("p_groups", ctypes.c_char_p),
                ("p_extra_ips", ctypes.c_char_p)]


class RecvCreate(ctypes.Structure):
    _fields_ = [("source_to_connect_to", Source), ("color_format", ctypes.c_int),
                ("bandwidth", ctypes.c_int), ("allow_video_fields", ctypes.c_bool),
                ("p_ndi_recv_name", ctypes.c_char_p)]


class Tally(ctypes.Structure):
    _fields_ = [("on_program", ctypes.c_bool), ("on_preview", ctypes.c_bool)]


def load_ndi():
    names = []
    for env in ("NDI_RUNTIME_DIR_V6", "NDI_RUNTIME_DIR_V5"):
        if os.environ.get(env):
            names.append(os.path.join(os.environ[env], "Processing.NDI.Lib.x64.dll"))
    if os.environ.get("NDI_SDK_DIR"):
        names.append(os.path.join(os.environ["NDI_SDK_DIR"], "Bin", "x64", "Processing.NDI.Lib.x64.dll"))
    names += [r"C:\Program Files\NDI\NDI 6 Runtime\v6\Processing.NDI.Lib.x64.dll",
              "libndi.so.6", "libndi.so", "/usr/local/lib/libndi.dylib"]
    for name in names:
        try:
            lib = ctypes.CDLL(name)
        except OSError:
            continue
        lib.NDIlib_initialize.restype = ctypes.c_bool
        lib.NDIlib_find_create_v2.restype = ctypes.c_void_p
        lib.NDIlib_find_create_v2.argtypes = [ctypes.POINTER(FindCreate)]
        lib.NDIlib_find_wait_for_sources.argtypes = [ctypes.c_void_p, ctypes.c_uint32]
        lib.NDIlib_find_get_current_sources.restype = ctypes.POINTER(Source)
        lib.NDIlib_find_get_current_sources.argtypes = [ctypes.c_void_p, ctypes.POINTER(ctypes.c_uint32)]
        lib.NDIlib_find_destroy.argtypes = [ctypes.c_void_p]
        lib.NDIlib_recv_create_v3.restype = ctypes.c_void_p
        lib.NDIlib_recv_create_v3.argtypes = [ctypes.POINTER(RecvCreate)]
        lib.NDIlib_recv_destroy.argtypes = [ctypes.c_void_p]
        lib.NDIlib_recv_set_tally.restype = ctypes.c_bool
        lib.NDIlib_recv_set_tally.argtypes = [ctypes.c_void_p, ctypes.POINTER(Tally)]
        lib.NDIlib_recv_get_no_connections.restype = ctypes.c_int
        lib.NDIlib_recv_get_no_connections.argtypes = [ctypes.c_void_p]
        if lib.NDIlib_initialize():
            return lib
    return None


def find_source(lib, name, timeout=20.0):
    find = lib.NDIlib_find_create_v2(ctypes.byref(FindCreate(True, None, None)))
    try:
        end = time.time() + timeout
        while time.time() < end:
            lib.NDIlib_find_wait_for_sources(find, 500)
            count = ctypes.c_uint32(0)
            sources = lib.NDIlib_find_get_current_sources(find, ctypes.byref(count))
            for i in range(count.value):
                full = sources[i].p_ndi_name.decode("utf-8", "replace")
                if full.endswith("(" + name + ")"):
                    return full, (sources[i].p_url_address or b"").decode()
        return None, None
    finally:
        lib.NDIlib_find_destroy(find)


class Receiver:
    """A switcher's input: connects (metadata only) and reports its tally."""

    def __init__(self, lib, source, url, on_program):
        self.lib = lib
        self.keep = (source.encode(), url.encode() if url else None, b"deckboy-tally-check")
        create = RecvCreate(Source(self.keep[0], self.keep[1]), 0, -10, False, self.keep[2])
        self.recv = lib.NDIlib_recv_create_v3(ctypes.byref(create))
        # Set before it connects: the SDK sends it "the moment that we do connect".
        self.tally(on_program)

    def tally(self, on_program):
        self.lib.NDIlib_recv_set_tally(self.recv, ctypes.byref(Tally(on_program, False)))

    def connected(self, timeout=10.0):
        end = time.time() + timeout
        while time.time() < end:
            if self.lib.NDIlib_recv_get_no_connections(self.recv) > 0:
                return True
            time.sleep(0.05)
        return False

    def close(self):
        if self.recv:
            self.lib.NDIlib_recv_destroy(self.recv)
            self.recv = None


def deck_status(port):
    line = next((l for l in send(port, "STATUS").splitlines() if l.startswith("DECK 1 ")), "")
    m = re.search(r"\bstatus=(\S+)", line)
    return m.group(1).lower() if m else line


def playing(port):
    return deck_status(port).startswith("play")


def wait_until(fn, timeout):
    end = time.time() + timeout
    while time.time() < end:
        if fn():
            return True
        time.sleep(0.1)
    return False


def log_lines(path):
    if not os.path.exists(path):
        return []
    out = []
    with open(path, encoding="utf-8", errors="replace") as f:
        for line in f:
            m = re.match(r"tally output (\d+) program (\d) receivers (\d+) ms (\d+)", line)
            if m:
                out.append(tuple(int(x) for x in m.groups()))
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--exe", default=os.path.join(HERE, "..", "build", "windows", "Release", "Deckboy.exe"))
    ap.add_argument("--port", type=int, default=5646)
    args = ap.parse_args()
    exe = os.path.abspath(args.exe)
    print("check: NDI tally as the cue\n")
    lib = load_ndi()
    if not lib:
        print("  no NDI runtime on this computer: nothing to test")
        return 0

    root = tempfile.mkdtemp(prefix="deckboy-ndi-tally-")
    os.makedirs(os.path.join(root, "data"), exist_ok=True)
    deckboy_testroot.populate(root)
    clip = os.path.join(root, "clip.mkv")
    build_clip(clip, "30", 20.0)
    show = os.path.join(root, "tally.deckboy")
    with open(show, "w", encoding="utf-8") as f:
        f.write("ndi_tally_trigger\t1\ntally_switch_off\tstop\nupdate_check\t0\nui_sounds\t0\n")
    log = os.path.join(root, "tally.log")
    name = "tally-check-" + uuid.uuid4().hex[:8]   # ours alone on the network
    port = args.port
    env = dict(os.environ, DECKBOY_ROOT=root, DECKBOY_COMPANION_PORT=str(port), DECKBOY_HIDE_WINDOWS="1",
               DECKBOY_NDI_TALLY_LOG=log, DECKBOY_SURF_MOON_AGE="14.77")
    out = open(os.path.join(root, "app.txt"), "w")
    proc = subprocess.Popen([exe, show, "--import", clip], env=env, cwd=os.path.dirname(exe),
                            stdout=out, stderr=subprocess.STDOUT)
    receivers = []

    def receiver(on_program):
        full, url = find_source(lib, name)
        if not full:
            return None
        r = Receiver(lib, full, url, on_program)
        receivers.append(r)
        return r

    try:
        for _ in range(120):
            try:
                send(port, "HELP", timeout=1.0)
                break
            except OSError:
                time.sleep(0.5)
        time.sleep(1.5)
        send(port, "MASTERVOL 0")
        for cmd in ("OUTPUT ON", "NDI ON", "NDI NAME " + name):
            reply = send(port, cmd)
            check(reply.startswith("OK"), cmd, reply)
        send(port, "SELECT 1")
        check(not playing(port), "nothing on air at the start", deck_status(port))

        # 1. Connected OFF program, then a cut to it: the first cut takes.
        r = receiver(False)
        check(r is not None and r.connected(), "a receiver finds and connects to the output")
        time.sleep(2.0)
        check(not playing(port), "connected, not on program: no take", deck_status(port))
        r.tally(True)
        check(wait_until(lambda: playing(port), 3.0), "the first cut to it takes", deck_status(port))

        # 2. The cut away: STOP (the show's off-air action).
        time.sleep(1.0)
        r.tally(False)
        check(wait_until(lambda: not playing(port), 3.0), "the cut away runs the off-air action (STOP)",
              deck_status(port))

        # 3. On program, the receiver goes away: the network, not a cut.
        r.tally(True)
        wait_until(lambda: playing(port), 3.0)
        time.sleep(1.0)
        r.close()
        time.sleep(3.0)
        check(playing(port), "the receiver goes away while on program: still playing", deck_status(port))
        send(port, "STOP")
        wait_until(lambda: not playing(port), 3.0)

        # 4. A switcher that already has it on program connects: no take.
        r = receiver(True)
        check(r is not None and r.connected(), "a receiver already on program connects")
        time.sleep(3.0)
        check(not playing(port), "joining already on program: no take", deck_status(port))
        r.tally(False)
        time.sleep(1.0)
        check(not playing(port), "  and its cut away: nothing to stop", deck_status(port))
        r.tally(True)
        check(wait_until(lambda: playing(port), 3.0), "  and its next cut takes", deck_status(port))
        r.tally(False)
        wait_until(lambda: not playing(port), 3.0)
        r.close()

        # 5. The sender is made again (renamed); a receiver joins on program.
        name = name + "b"
        send(port, "NDI NAME " + name)
        time.sleep(1.0)
        r = receiver(True)
        check(r is not None and r.connected(), "after a rename, a receiver on program connects")
        time.sleep(3.0)
        check(not playing(port), "a new sender's first reading is not a cut", deck_status(port))
        r.close()
    finally:
        for r in receivers:
            r.close()
        proc.terminate()
        try:
            proc.wait(timeout=15)
        except subprocess.TimeoutExpired:
            proc.kill()
        out.close()

    # How long after the receiver count changes does the tally follow? The
    # desk ignores a change for 500 ms after one (kNdiTallyReceiverChangeMs),
    # so every join and leave on program must land inside that, measured by
    # the desk's own clock.
    lines = log_lines(log)
    delays = []
    for i in range(1, len(lines)):
        prev, cur = lines[i - 1], lines[i]
        if cur[0] != prev[0] or cur[2] == prev[2]:
            continue
        want = 1 if cur[2] > prev[2] else 0          # joined: ON follows; left: OFF follows
        if (want == 1 and prev[1] == 1) or (want == 0 and prev[1] == 0):
            continue                                 # the tally had nothing to change
        follow = next((l[3] - cur[3] for l in lines[i:] if l[1] == want and l[3] - cur[3] < 3000), None)
        if follow is not None:
            delays.append(("join" if want else "leave", follow))
    # Case 1's receiver joins OFF program: the ON after it is the cut made
    # two seconds later on purpose, not a tally that came with the join.
    delays = delays[1:]
    print("    tally after a receiver joins or leaves, ms: %s" % delays)
    check(bool(delays) and all(ms < 500 for _, ms in delays),
          "each joining or leaving tally lands inside the 500 ms window", delays)

    print()
    if failures:
        print("ndi tally: %d FAILED (run folder kept: %s)" % (failures, root))
        return 1
    print("ndi tally: all cases pass")
    return 0


if __name__ == "__main__":
    sys.exit(main())
