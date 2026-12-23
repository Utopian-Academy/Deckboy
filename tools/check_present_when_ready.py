#!/usr/bin/env python3
"""PRESENT WHEN READY: does an output flipped straight to its screen keep that
screen's clock, without its present holding the loop?

The A/B, on the real screens (Windows): a Swirl output full screen on DISPLAY
--display, once with the gate off (DECKBOY_PRESENT_WHEN_READY=0) and once on,
each traced (DECKBOY_PRESENT_TRACE). Per run it prints STATUS's present-clock
fields (paced_hz, target_hz, compositor_hz, dxgi_mode, ready_skips, missed)
and, from the trace, the output's presents a second, how long its presents
waited, and the desk's presents a second.

The gate is only for a window Windows flips straight to its screen (dxgi_mode
overlay or none). A COMPOSED output keeps the plain present, so on a machine
where the output is composed both runs must be the same and nothing else can
be judged: the check says so and passes on that alone. Where it is flipped,
the gated run must have skipped passes (ready_skips > 0), kept the screen's
rate (paced_hz within 0.1% of target_hz), missed no more frames than the
plain run, and waited in its presents no more than 2 ms at the median.

To see the case the gate is for, put the output on a screen at another rate
from the desk's (59.94 beside 60) before running.

    py -3 tools/check_present_when_ready.py [--exe ...] [--display 2] [--seconds 40]

It makes no sound (SDL's dummy audio) and covers the chosen screen while it runs.
"""
import argparse
import os
import shutil
import socket
import statistics
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
failures = 0


def check(ok, name, detail=""):
    global failures
    if not ok:
        failures += 1
    print(("ok    " if ok else "FAIL  ") + name + ("" if ok else "   " + str(detail)[:300]), flush=True)


def send(port, command, timeout=10.0):
    s = socket.create_connection(("127.0.0.1", port), timeout)
    s.sendall((command + "\n").encode())
    s.settimeout(timeout)
    reply = s.recv(32000).decode(errors="replace")
    s.close()
    return reply.strip()


def fields(status, names):
    out = {}
    for word in status.replace("\n", " ").split():
        key, _, value = word.partition("=")
        if key in names and key not in out:
            out[key] = value
    return out


def analyse(path, freq):
    out, desk = [], []
    with open(path) as f:
        for line in f:
            part = line.strip().split(",")
            try:
                if part[0] == "present" and part[1] == "out1":
                    out.append((int(part[2]), int(part[3])))
                elif part[0] == "present" and part[1] == "desk":
                    desk.append((int(part[2]), int(part[3])))
            except (ValueError, IndexError):
                pass   # the last line, cut off when the app was closed

    def rate(xs):
        xs = xs[len(xs) // 4:]   # leave out the start
        return (len(xs) - 1) / ((xs[-1][0] - xs[0][0]) / freq) if len(xs) > 10 else 0.0

    def median_wait(xs):
        xs = xs[len(xs) // 4:]
        return statistics.median((b - a) * 1000.0 / freq for a, b in xs) if xs else 0.0

    return rate(out), median_wait(out), rate(desk)


def run(exe, port, display, seconds, gate, root):
    trace = os.path.join(root, "trace-%s.csv" % gate)
    env = dict(os.environ, SDL_AUDIO_DRIVER="dummy", DECKBOY_COMPANION_PORT=str(port),
               DECKBOY_STATE_DIR=os.path.join(root, "state-" + gate), DECKBOY_PRESENT_TRACE=trace,
               DECKBOY_PRESENT_WHEN_READY=gate)
    log = open(os.path.join(root, "log-%s.txt" % gate), "w")
    proc = subprocess.Popen([exe, "--allow-multi-instance"], cwd=os.path.dirname(exe), env=env, stdout=log,
                            stderr=subprocess.STDOUT)
    status = ""
    try:
        for _ in range(300):
            try:
                send(port, "STATUS", 1.0)
                break
            except OSError:
                time.sleep(0.2)
        for command in ["PATTERN ADD swirl", "SELECT 1", "OUTPUT 1", "DISPLAY %d" % display, "OUTPUT ON", "TAKE"]:
            send(port, command)
            time.sleep(1.0)
        time.sleep(seconds)
        status = send(port, "STATUS")
    finally:
        try:
            send(port, "QUIT", 2.0)
        except OSError:
            pass
        try:
            proc.wait(timeout=20)
        except subprocess.TimeoutExpired:
            proc.kill()
        log.close()
    return status, trace


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--exe", default=os.path.join(HERE, "..", "build", "windows", "Release", "Deckboy.exe"))
    ap.add_argument("--port", type=int, default=5903)
    ap.add_argument("--display", type=int, default=2)
    ap.add_argument("--seconds", type=int, default=40)
    args = ap.parse_args()
    if sys.platform != "win32":
        print("Windows only: the gate is for Direct3D 11 swap chains")
        return 0
    import ctypes
    freq_value = ctypes.c_int64()
    ctypes.windll.kernel32.QueryPerformanceFrequency(ctypes.byref(freq_value))
    freq = float(freq_value.value)
    exe = os.path.abspath(args.exe)
    root = tempfile.mkdtemp(prefix="deckboy-present-ready-")
    keys = ("paced_hz", "target_hz", "compositor_hz", "dxgi_mode", "ready_skips", "missed", "hitches")
    results = {}
    for gate in ("0", "1"):
        status, trace = run(exe, args.port, args.display, args.seconds, gate, root)
        f = fields(status, keys)
        out_rate, wait_ms, desk_rate = analyse(trace, freq)
        results[gate] = (f, out_rate, wait_ms, desk_rate)
        print("gate %s: %s | output %.2f presents/s, present wait median %.2f ms | desk %.2f presents/s"
              % ("on " if gate == "1" else "off", " ".join("%s=%s" % (k, f.get(k, "?")) for k in keys),
                 out_rate, wait_ms, desk_rate))
        time.sleep(3)
    off, on = results["0"], results["1"]
    mode = on[0].get("dxgi_mode", "unknown")
    check(off[0].get("ready_skips") == "0", "gate off: no pass skipped")
    if mode in ("overlay", "none"):
        target = float(on[0].get("target_hz", "0") or 0)
        paced = float(on[0].get("paced_hz", "0") or 0)
        check(int(on[0].get("ready_skips", "0")) > 0, "flipped output: the gate skipped passes")
        check(target > 0 and abs(paced - target) <= target * 0.001, "it kept its screen's rate", (paced, target))
        check(int(on[0].get("missed", "0")) <= int(off[0].get("missed", "0")),
              "it missed no more frames than the plain present", (on[0].get("missed"), off[0].get("missed")))
        check(on[2] <= 2.0, "its presents waited 2 ms or less at the median", on[2])
    else:
        print("      the output is %s: the gate does not apply, so only sameness is judged" % mode)
        check(on[0].get("ready_skips") == "0", "gate on, composed output: no pass skipped")
        check(abs(on[1] - off[1]) < 1.0, "the output's rate is the same", (on[1], off[1]))
    shutil.rmtree(root, ignore_errors=True)
    print("%s: %d failure(s)" % ("PASS" if failures == 0 else "FAIL", failures))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
