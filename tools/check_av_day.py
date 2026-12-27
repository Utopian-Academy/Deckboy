#!/usr/bin/env python3
"""Sample the generated A/V Sync card on a real, explicitly named silent output.

No media fixture or media recording. SCOPES AVSYNC measures the playlist picture
and the played-audio tap; its bounded trace supplies exact flash/beep timestamps.
This is an internal self-check, not a measurement of a physical HDMI return or
of Web Monitor. Periods are fitted against rounded marker seconds (missing
markers do not change the numbering). Positive offset means sound late.

WHAT IS JUDGED: the drift and each window's result, not single readings
(James, 2026-12-23). The first version required EVERY pair within +/-5 ms and
the whole run's spread within 5 ms. A single pair is quantised by the picture's
frame (16.7 ms at 60 Hz) and the audio buffer, so a perfect machine fails that
rule: the first 24-hour run (2026-12-22) drifted 2 ms in the day and failed it
on a 42 ms spread of single pairs. A run now passes when:
  - its fitted change over the requested duration is within 5 ms (DRIFT_LIMIT_MS);
  - every window's median stays within one frame (--frame-ms, 1000/60) of the
    run's median: a slip of a whole frame or more fails, wherever it happens;
  - every window's median is inside EBU R37's lip sync range: sound no more
    than 40 ms early or 60 ms late (R37_EARLY_MS / R37_LATE_MS).
Single pairs are still recorded and reported (max_abs_offset_ms,
max_excursion_ms), never judged. A limit is never widened to fit a result.

Reusing --out resumes the evidence, with a fresh isolated playback segment.
Downtime is excluded. A restarted run cannot pass the continuous-playback gate;
use a fresh folder for an uninterrupted qualification. summary.json is updated
after each window; samples.csv is flushed and fsynced. No 24-hour extrapolation
is called a measured pass. Temporary trace data is removed when the app exits.

Example (30 minutes only):
  python tools/check_av_day.py --hours .5 --every 5 --window 30 --out av-day-proof
"""

import argparse
import csv
import datetime as dt
import json
import math
import os
from pathlib import Path
import re
import shutil
import socket
import statistics
import subprocess
import sys
import time

from deckboy_harness import default_exe

ROOT = Path(__file__).resolve().parents[1]
DEVICE = "MACROSILICON (NVIDIA High Definition Audio)"
DRIFT_LIMIT_MS = 5.0     # fitted change over the requested duration
FRAME_MS = 1000.0 / 60   # a window may sit this far from the run's median
R37_EARLY_MS = 40.0      # EBU R37: sound at most 40 ms before the picture
R37_LATE_MS = 60.0       # ...and at most 60 ms after it
# Trace is just timestamp/luma metadata, never PCM or pixels. Stop far below
# the user's 5 GB ceiling, including assets, logs and all prior evidence.
BUDGET = 1_000_000_000
FIELDS = ("utc", "segment", "elapsed_s", "segment_s", "window_s", "offset_ms",
          "min_ms", "max_ms", "pairs", "flashes", "beeps", "flash_period_s",
          "beep_period_s", "av_err_ms", "clock_trim_ppm", "av_steps",
          "bytes_on_disk", "valid", "reason", "status", "analyser")


def utc():
    return dt.datetime.now(dt.timezone.utc).isoformat()


def fit(xs, ys):
    if len(xs) < 2:
        return None
    mx, my = statistics.mean(xs), statistics.mean(ys)
    den = sum((x - mx) ** 2 for x in xs)
    return sum((x - mx) * (y - my) for x, y in zip(xs, ys)) / den if den else None


def period(events):
    if len(events) < 3:
        return None
    return fit([round(t - events[0]) for t in events], events)


def markers(text):
    events = {"F": [], "B": []}
    for line in text.splitlines():
        parts = line.split()
        if len(parts) == 2 and parts[0] in events:
            events[parts[0]].append(int(parts[1]) / 1e9)
    return events["F"], events["B"]


def pair_markers(flashes, beeps):
    """Same nearest-within-half-a-second rule as AvSyncAnalyser::pair."""
    available = list(beeps)
    pairs = []
    for flash in flashes:
        if not available:
            break
        best = min(range(len(available)), key=lambda i: abs(available[i] - flash))
        if abs(available[best] - flash) < .5:
            pairs.append((available.pop(best) - flash) * 1000)
    return pairs


def numbers(reply):
    return {k: float(v) for k, v in re.findall(r"\b(\w+)=([+-]?[\d.]+)(?=\s|$)", reply)}


def atomic_json(path, value):
    tmp = path.with_suffix(".tmp")
    tmp.write_text(json.dumps(value, indent=2, allow_nan=False) + "\n", encoding="utf-8")
    tmp.replace(path)


def disk_bytes(folder):
    return sum(p.stat().st_size for p in folder.rglob("*") if p.is_file())


def sample_targets(duration, every, window):
    """Start immediately, use fixed spacing, and finish at the run's endpoint."""
    targets = [0.0]
    target = every * 60
    while target + window + 2 < duration:
        targets.append(target)
        target += every * 60
    if len(targets) > 1 and duration - window - targets[-1] < window + 2:
        targets.pop()
    targets.append(duration - window)
    return targets


def summarise(rows, config, completed=False, error=None):
    valid = [r for r in rows if str(r["valid"]) == "1"]
    xs = [float(r["elapsed_s"]) / 3600 for r in valid]
    ys = [float(r["offset_ms"]) for r in valid]
    slope = fit(xs, ys)
    lo = min((float(r["min_ms"]) for r in valid), default=None)
    hi = max((float(r["max_ms"]) for r in valid), default=None)
    continuous = len({str(r["segment"]) for r in rows}) == 1
    targets = sample_targets(config["hours"] * 3600, config["every"], config["window"])
    coverage = len(rows) == len(targets) and all(
        abs(float(row["elapsed_s"]) - float(row["window_s"]) / 2 - target) <= 2
        and float(row["window_s"]) == config["window"] for row, target in zip(rows, targets))
    frame_ms = float(config.get("frame_ms", FRAME_MS))
    centre = statistics.median(ys) if ys else None
    steady = bool(valid) and all(abs(y - centre) <= frame_ms for y in ys)
    in_r37 = bool(valid) and all(-R37_EARLY_MS <= y <= R37_LATE_MS for y in ys)
    drift_ok = slope is not None and abs(slope * config["hours"]) <= DRIFT_LIMIT_MS
    strict = bool(valid) and len(valid) == len(rows) and steady and in_r37 and drift_ok
    segment_fits = {}
    for segment in sorted({str(r["segment"]) for r in valid}):
        subset = [r for r in valid if str(r["segment"]) == segment]
        segment_fits[segment] = fit([float(r["elapsed_s"]) / 3600 for r in subset],
                                    [float(r["offset_ms"]) for r in subset])
    return dict(updated=utc(), verdict="PASS" if completed and continuous and coverage and strict and not error
                else "FAIL" if completed or error else "RUNNING",
                completed=completed, continuous=continuous, scheduled_coverage=coverage, error=error,
                method="generated av-sync card; playlist picture vs played-audio tap; internal self-check",
                scope="Sampled windows only; gaps and physical output latency are not measured.",
                drift_limit_ms=DRIFT_LIMIT_MS, frame_ms=frame_ms, r37_early_ms=R37_EARLY_MS, r37_late_ms=R37_LATE_MS,
                limit_basis="drift over the run within 5 ms; every window median within one frame of the run's "
                            "median and inside EBU R37 (sound <=40 ms early, <=60 ms late); single pairs reported only",
                drift_ok=drift_ok, windows_steady=steady, windows_in_r37=in_r37,
                window_median_range_ms=[min(ys), max(ys)] if ys else None,
                drift_over_run_ms=slope * config["hours"] if slope is not None else None,
                windows=len(rows), valid_windows=len(valid), drift_ms_per_hour=slope,
                segment_drift_ms_per_hour=segment_fits,
                max_abs_offset_ms=max(abs(lo), abs(hi)) if valid else None,
                max_excursion_ms=hi - lo if valid else None,
                median_offset_ms=statistics.median(ys) if ys else None,
                sampled_span_hours=max(xs) - min(xs) if len(xs) > 1 else 0,
                measured_playback_s=max((float(r["elapsed_s"]) + float(r["window_s"]) / 2
                                         for r in rows), default=0),
                config=config)


class Desk:
    def __init__(self, exe, folder):
        self.folder = folder
        self.trace = folder / "trace.tmp"
        self.proc = None
        with socket.socket() as s:
            s.bind(("127.0.0.1", 0))
            self.port = s.getsockname()[1]
        data = folder / "data"
        data.mkdir(parents=True)
        (data / "desk-settings.deckboy").write_text("ui_sounds\t0\nupdate_check\t0\n", encoding="utf-8")
        # Copy only assets, without testroot.populate's unrelated temp pruning.
        for name in ("themes", "ui", "sprites", "fonts", "lang"):
            source = ROOT / "data" / name
            if source.is_dir():
                shutil.copytree(source, data / name)
        for source in (ROOT / "data").glob("*"):
            if source.suffix.lower() in (".ttf", ".otf"):
                shutil.copy2(source, data / source.name)
        env = dict(os.environ)
        # Never inherit dummy audio, another test's recording hooks, or a
        # state directory pointing into the operator's show.
        for key in list(env):
            if key.startswith("DECKBOY_") or key in ("SDL_AUDIO_DRIVER", "SDL_AUDIODRIVER", "FFREPORT"):
                del env[key]
        show = data / "day.deckboy"
        env.update(DECKBOY_ROOT=str(folder), DECKBOY_STATE_DIR=str(data),
                   DECKBOY_PROJECT=str(show), DECKBOY_COMPANION_PORT=str(self.port),
                   DECKBOY_AVSYNC_TRACE=str(self.trace))
        self.log = (folder / "app.log").open("w", encoding="utf-8")
        self.proc = subprocess.Popen([str(exe), "--allow-multi-instance", str(show)],
                                     cwd=exe.parent, env=env, stdout=self.log,
                                     stderr=subprocess.STDOUT)
        atomic_json(folder / "process.json", dict(pid=self.proc.pid, port=self.port, started=utc()))

    def send(self, command):
        if self.proc.poll() is not None:
            raise RuntimeError("Deckboy exited: %s" % self.proc.returncode)
        with socket.create_connection(("127.0.0.1", self.port), timeout=3) as sock:
            sock.settimeout(3)
            sock.sendall((command + "\n").encode())
            chunks = []
            while True:
                try:
                    data = sock.recv(65536)
                except socket.timeout:
                    if chunks:
                        break
                    raise
                if not data:
                    break
                chunks.append(data)
                sock.settimeout(.1)
        reply = b"".join(chunks).decode("utf-8", errors="replace").strip()
        if not reply.startswith("OK") and command not in ("STATUS", "HELP"):
            raise RuntimeError(command + ": " + reply)
        return reply

    def start(self, device):
        deadline = time.monotonic() + 60
        while True:
            try:
                self.send("HELP")
                break
            except OSError:
                if time.monotonic() > deadline:
                    raise RuntimeError("Deckboy startup timed out")
                time.sleep(.5)
        for cmd in ("MASTERVOL 0", "AUDIO " + device,
                    "OUTPUTS CLEAR", "OUTPUTS ADD DAY SILENT CH 1-2 DEVICE " + device,
                    "PATCH 1 DAY SILENT 0", "AUDIOALSO CLEAR", "SHUFFLE OFF",
                    "PATTERN ADD av-sync", "SELECT LAST", "STILLDUR 0",
                    "OUTPUT SELECT 1", "OUTPUT ON", "SCOPES AVSYNC CALIBRATE OFF"):
            self.send(cmd)
        route = self.send("PATCH ROUTE 1")
        audio = self.send("AUDIO")
        (self.folder / "routing.txt").write_text(route + "\n" + audio + "\n", encoding="utf-8")
        if device not in route or "unpatched" in route.lower():
            raise RuntimeError("Silent patch unavailable: " + route)
        if "| on " + device + " |" not in audio:
            raise RuntimeError("Requested hardware did not open: " + audio)
        self.send("TAKE")
        self.send("MASTERVOL 100")

    def close(self):
        if self.proc and self.proc.poll() is None:
            self.proc.terminate()
            try:
                self.proc.wait(timeout=10)
            except subprocess.TimeoutExpired:
                self.proc.kill()
                self.proc.wait(timeout=10)
        self.log.close()
        self.trace.unlink(missing_ok=True)


def sample(db, seconds, guard):
    db.send("SCOPES AVSYNC ON")
    db.send("SCOPES AVSYNC RESET")
    trace_start = db.trace.stat().st_size if db.trace.exists() else 0
    began = time.monotonic()
    telemetry = []
    while time.monotonic() - began < seconds:
        guard()
        status = db.send("STATUS")
        deck = next((line for line in status.splitlines() if line.startswith("DECK 1 ")), "")
        if not deck:
            raise RuntimeError("STATUS has no deck 1")
        telemetry.append(deck)
        time.sleep(min(1, max(0, seconds - (time.monotonic() - began))))
    analyser = db.send("SCOPES AVSYNC")
    # Read the flushed trace before OFF resets the analyser. No media capture.
    with db.trace.open("rb") as stream:
        stream.seek(trace_start)
        text = stream.read().decode("ascii")
    db.send("SCOPES AVSYNC OFF")
    flashes, beeps = markers(text)
    offsets = pair_markers(flashes, beeps)
    vals = numbers(analyser)
    required = max(5, int(seconds * .8))
    reasons = []
    if len(offsets) < required:
        reasons.append("too few paired markers")
    if min(len(flashes), len(beeps)) < required:
        reasons.append("missing flash/beep train")
    if vals.get("calibration") != 0 or "source=self-check" not in analyser:
        reasons.append("unexpected calibration/source")
    if max(vals.get("flash_age", 999), vals.get("burst_age", 999)) > 2:
        reasons.append("stale analyser")
    for events in (flashes, beeps):
        if any(b - a > 2.1 for a, b in zip(events, events[1:])):
            reasons.append("marker gap over two seconds")
    engine = [numbers(t) for t in telemetry]
    metrics = {}
    for key in ("av_err_ms", "clock_trim_ppm", "av_steps"):
        values = [v[key] for v in engine if key in v]
        metrics[key] = statistics.mean(values) if values else ""
        if not values:
            reasons.append("missing " + key)
    return dict(offset_ms=statistics.median(offsets) if offsets else "",
                min_ms=min(offsets) if offsets else "", max_ms=max(offsets) if offsets else "",
                pairs=len(offsets), flashes=len(flashes), beeps=len(beeps),
                flash_period_s=period(flashes), beep_period_s=period(beeps),
                valid=int(not reasons), reason="; ".join(reasons),
                status=json.dumps(telemetry), analyser=analyser, **metrics)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--hours", type=float, default=24)
    ap.add_argument("--every", type=float, default=30, help="sample spacing in minutes")
    ap.add_argument("--window", type=float, default=60, help="sample duration in seconds")
    ap.add_argument("--exe", default=default_exe())
    ap.add_argument("--audio-device", default=DEVICE, help="real output known to be silent in the room")
    ap.add_argument("--out", type=Path, default=Path("av-day"), help="resumable evidence folder")
    ap.add_argument("--frame-ms", type=float, default=FRAME_MS,
                    help="how far a window's median may sit from the run's: one frame of the card (default 60 Hz)")
    args = ap.parse_args()
    if not all(math.isfinite(v) and v > 0 for v in (args.hours, args.every, args.window)):
        ap.error("hours/every/window must be positive finite numbers")
    if args.window < 10 or args.window > 600 or args.every * 60 < args.window + 2:
        ap.error("window must be 10..600 seconds and spacing must exceed it by at least 2 seconds")
    if not (math.isfinite(args.frame_ms) and 0 < args.frame_ms <= 50):
        ap.error("--frame-ms must be one frame's length, 0..50 ms")
    if args.hours * 3600 < args.window * 2 + 2:
        ap.error("duration must accommodate at least two windows")
    exe = Path(args.exe).resolve()
    if not exe.is_file() or not args.audio_device.strip():
        ap.error("existing --exe and explicit silent --audio-device required")
    out = args.out.resolve()
    out.mkdir(parents=True, exist_ok=True)
    config = dict(hours=args.hours, every=args.every, window=args.window,
                  exe=str(exe), audio_device=args.audio_device, frame_ms=args.frame_ms)
    config_path = out / "config.json"
    if config_path.exists() and json.loads(config_path.read_text(encoding="utf-8")) != config:
        ap.error("resume configuration differs; use the original options or a fresh folder")
    atomic_json(config_path, config)
    # An exclusive lock prevents two runners from sharing a show or CSV. A stale
    # lock after an OS crash must be removed manually after checking the PID.
    lock = out / "runner.lock"
    try:
        lock_fd = os.open(lock, os.O_CREAT | os.O_EXCL | os.O_WRONLY)
    except FileExistsError:
        ap.error("runner.lock exists; check its PID before removing a stale lock")
    os.write(lock_fd, str(os.getpid()).encode())
    os.close(lock_fd)
    rows = []
    csv_path = out / "samples.csv"
    if csv_path.exists():
        with csv_path.open(newline="", encoding="utf-8") as stream:
            rows = list(csv.DictReader(stream))
    completed_s = max((float(r["elapsed_s"]) + float(r["window_s"]) / 2 for r in rows), default=0)
    db = None
    error = None
    completed = False
    try:
        remaining = args.hours * 3600 - completed_s
        if remaining < args.window * 2 + 2:
            if remaining <= 2:
                completed = True
                return 0 if summarise(rows, config, True)["verdict"] == "PASS" else 1
            raise RuntimeError("Too little time left for two resumed windows; use a fresh folder")
        segment = 1 + max((int(r["segment"]) for r in rows), default=0)
        folder = out / ("segment-%03d" % segment)
        # A partial startup has no CSV rows, but its folder remains evidence.
        while folder.exists():
            segment += 1
            folder = out / ("segment-%03d" % segment)

        def guard():
            used = disk_bytes(out)
            if used > BUDGET or shutil.disk_usage(out).free < 1_000_000_000:
                raise RuntimeError("storage guard: %d bytes in test folder" % used)
            if db and db.proc.poll() is not None:
                raise RuntimeError("Deckboy exited during playback")
            return used

        guard()
        db = Desk(exe, folder)
        db.start(args.audio_device)
        # Let the route and renderer settle before starting the measured clock.
        time.sleep(3)
        began = time.monotonic()
        targets = sample_targets(remaining, args.every, args.window)
        atomic_json(out / "summary.json", summarise(rows, config))
        for target in targets:
            while time.monotonic() - began < target:
                guard()
                time.sleep(max(0, min(1, target - (time.monotonic() - began))))
            start = time.monotonic() - began
            result = sample(db, args.window, guard)
            result.update(utc=utc(), segment=segment, elapsed_s=completed_s + start + args.window / 2,
                          segment_s=start + args.window / 2, window_s=args.window, bytes_on_disk=guard())
            with csv_path.open("a", newline="", encoding="utf-8") as stream:
                writer = csv.DictWriter(stream, fieldnames=FIELDS)
                if stream.tell() == 0:
                    writer.writeheader()
                writer.writerow(result)
                stream.flush()
                os.fsync(stream.fileno())
            rows.append(result)
            atomic_json(out / "summary.json", summarise(rows, config))
            print("%s window %d: offset=%s ms range=[%s, %s] pairs=%d valid=%s" %
                  (utc(), len(rows), result["offset_ms"], result["min_ms"], result["max_ms"],
                   result["pairs"], result["valid"]), flush=True)
        completed = True
    except (Exception, KeyboardInterrupt) as exc:
        error = str(exc) or type(exc).__name__
        print("Stopped: " + error, file=sys.stderr, flush=True)
    finally:
        if db:
            db.close()
        summary = summarise(rows, config, completed, error)
        atomic_json(out / "summary.json", summary)
        lock.unlink(missing_ok=True)
        print(json.dumps(summary, indent=2), flush=True)
    return 0 if summary["verdict"] == "PASS" else 1


if __name__ == "__main__":
    sys.exit(main())
