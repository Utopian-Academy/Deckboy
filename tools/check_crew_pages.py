#!/usr/bin/env python3
"""Exercise crew pages on an isolated desk, including 10-second pacing samples.

No private address means explicit SKIPPED page cases, never an implicit pass.
The saved phone level is legacy on branches that removed PHONE LEVEL: this
test reports that fact and still checks the actual command refusal path.
"""
import argparse
import html
import json
import os
import re
import sys
import tempfile
import time
import urllib.error
import urllib.request
import wave

import deckboy_testroot
from check_desk_name import Desk, free_port, title
from check_loop_seam import send

failures = 0


def check(ok, name, detail=""):
    global failures
    print("  %s: %s%s" % (name, "ok" if ok else "FAIL", (" - " + str(detail)) if detail else ""), flush=True)
    failures += not ok


def http(base, path, pin=None, command=None, extra=None):
    headers = {"X-Deckboy-Pin": pin} if pin is not None else {}
    headers.update(extra or {})
    req = urllib.request.Request(base + path, headers=headers,
                                 data=command.encode() if command is not None else None)
    try:
        with urllib.request.urlopen(req, timeout=5) as response:
            return response.status, response.read().decode()
    except urllib.error.HTTPError as error:
        return error.code, error.read().decode()


def metric(port):
    # The desk's frame counters are on the per-playlist reply (buildDeckStatusSnapshot).
    text = send(port, "STATUS 1")
    return {key: float(value) for key, value in re.findall(r"(desk_presents|desk_worst_gap_ms)=([0-9.]+)", text)}


def performance(port, label, poll=None, seconds=10):
    before = metric(port)
    start = time.monotonic()
    while time.monotonic() - start < seconds:
        if poll:
            poll()
        time.sleep(.25)
    after = metric(port)
    elapsed = time.monotonic() - start
    count = after.get("desk_presents", 0) - before.get("desk_presents", 0)
    average = elapsed * 1000 / count if count > 0 else None
    print("PERFORMANCE %s: seconds=%.3f presents=%d average_frame_ms=%s desk_worst_gap_ms=%s -> %s (cumulative maximum)" %
          (label, elapsed, count, "%.3f" % average if average else "unavailable",
           before.get("desk_worst_gap_ms"), after.get("desk_worst_gap_ms")), flush=True)
    check(count > 0, label + " has measured presents")
    return average


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--exe", default="build/windows/Release/Deckboy.exe")
    ap.add_argument("--port", type=int)
    args = ap.parse_args()
    exe = os.path.abspath(args.exe)
    if not os.path.isfile(exe):
        print("BLOCKED: executable does not exist: " + exe)
        return 2
    if deckboy_testroot.warn_if_stale(exe):
        print("BLOCKED: rebuild before testing crew pages")
        return 2
    root = tempfile.mkdtemp(prefix="deckboy-crew-")
    deckboy_testroot.populate(root)
    audio = os.path.join(root, "silence.wav")
    with wave.open(audio, "wb") as wav:
        wav.setnchannels(1)
        wav.setsampwidth(2)
        wav.setframerate(48000)
        for _ in range(180):
            wav.writeframes(b"\0" * 96000)
    show = os.path.join(root, "crew.deckboy")
    with open(show, "w", encoding="utf-8") as out:
        out.write("title\tCrew test\nupdate_check\t0\n")
        # SPEED applies to file-backed audio/video, not generated patterns.
        out.write("\t".join(["cue", "0", audio.replace("\\", "/"), "On air", "audio", "180",
                             "0", "0", "0", "wav", "", "pcm_s16le", "1", "0", "#ffffff",
                             "0", "0", "0", "1", "crew-audio"]) + "\n")
    port, web = args.port or free_port(), free_port()
    pin = "crew-check-4821"
    desk = Desk(exe, root, show, port)
    try:
        def command(text):
            reply = send(port, text)
            check(reply.startswith("OK"), text, reply if not reply.startswith("OK") else "")
            return reply

        # The passphrase first, as for phone control: the pages carry the show.
        reply = send(port, "CREW ON")
        check(reply.startswith("ERR") and "passphrase" in reply, "CREW ON without a passphrase is refused", reply)
        for text in ("DESKNAME CREW TEST", "WEBMONITOR PORT %d" % web,
                     "WEBMONITOR PIN " + pin, "WEBMONITOR SHARE ON", "WEBMONITOR ON",
                     "WEBMONITOR CONTROL ON"):
            command(text)
        time.sleep(2)
        phone = send(port, "PHONE STATUS")
        match = re.search(r"http://([^:/]+):", phone)
        base = "http://%s:%d" % (match[1], web) if match else None
        if not base:
            print("SKIPPED: page, authentication, SPEED and polling cases: no private network address (%s)" % phone)
        else:
            paths = ("/crew", "/crew/countdown", "/crew/playlist", "/crew/api", "/crew/state", "/crew/help")
            for path in paths:
                check(http(base, path, pin)[0] == 404, "off -> 404 " + path)
            command("CREW ON")
            for path in paths[:4]:
                code, body = http(base, path)
                check(code == 200 and html.unescape(title(body)) == "CREW TEST", "page and desk title " + path)
            check(http(base, "/crew/state")[0] == 401, "state requires passphrase")
            check(http(base, "/crew/help")[0] == 401, "API reference requires passphrase")
            check(http(base, "/crew/state", pin, extra={"Origin": "http://untrusted.invalid"})[0] == 403,
                  "foreign origin refused")

            def state():
                code, body = http(base, "/crew/state", pin)
                if code != 200:
                    raise RuntimeError(body)
                return json.loads(body)

            state()
            time.sleep(.6)
            check(state().get("remaining") is None, "nothing on air -> null remaining")
            for text in ("DECK 1", "PATTERN ADD full-white", "RENAME Next cue", "SELECT 1", "SEPARATOR ABOVE ACT ONE",
                         "SELECT 3", "WAIT AFTER 7", "SELECT 2", "SPEED 2", "TAKE"):
                command(text)
            state()
            time.sleep(.6)
            s = state()
            cues = s.get("cues", [])
            live = next((c for c in cues if c["index"] == s.get("active")), {})
            nxt = next((c for c in cues if c["index"] == s.get("next")), {})
            check(live.get("name") == "On air" and s.get("remaining") is not None, "on-air cue and room seconds", s)
            check(s.get("remaining") is not None and 70 < s["remaining"] < 91, "SPEED 2 halves file time left")
            check(nxt.get("name") == "Next cue", "next cue", nxt)
            check(any(c.get("separator") and c.get("number") == 0 and c.get("name") == "ACT ONE" for c in cues),
                  "separator heading is not numbered")
            check(any(c.get("wait") == 7 for c in cues), "WAIT memo seconds")
            page = http(base, "/crew/playlist")[1]
            check("document.createElement('h2')" in page, "separator renderer uses a heading")
            start, left = time.monotonic(), s.get("remaining")
            for _ in range(12):
                time.sleep(.25)
                s = state()
            elapsed = time.monotonic() - start
            decrease = left - s["remaining"] if left is not None and s.get("remaining") is not None else -1
            check(abs(decrease - elapsed) < .65, "SPEED 2 falls one room second per wall second",
                  "wall=%.3f remaining decrease=%.3f" % (elapsed, decrease))
            command("DECKADD")
            command("DECK 2")
            time.sleep(.6)
            focused = state()
            check(focused.get("focus") == 2 and focused.get("active") == 0,
                  "snapshot follows focus, not another playlist's live cue", focused)
            command("DECK 1")
            # STATUS is NOT a phone command (it carries stream URLs and keys);
            # try-it uses one the phone is allowed: move the selection.
            code, reply = http(base, "/remote/command", pin, "DECK 1 NEXT")
            check(code == 200 and reply.startswith("OK"), "try-it DECK 1 NEXT", reply[:120])
            code, reply = http(base, "/remote/command", pin, "STATUS")
            check(code >= 400, "try-it refuses STATUS (stream URLs stay on the desk)", reply.strip()[:120])
            code, reply = http(base, "/remote/command", pin, "TRUST CLEAR")
            check(code >= 400 and "not allowed" in reply, "try-it refuses restricted command", reply.strip())
            level = send(port, "PHONE LEVEL 0")
            if "removed" in level:
                print("SKIPPED: level-specific refusal: this branch removed PHONE LEVEL; actual allowlist refusal checked")
            else:
                check(level.startswith("OK"), "set lowest phone level", level)
                code, reply = http(base, "/remote/command", pin, "RECORD ON")
                check(code >= 400 or reply.startswith("ERR"), "lowest level refuses RECORD ON", reply)
                send(port, "RECORD OFF")
            data = json.loads(http(base, "/crew/help", pin)[1])
            check("CREW" in data["listing"] and "CREW [STATUS] | ON | OFF" in data["help"], "API reference uses current HELP")
            command("WEBMONITOR CONTROL OFF")
            time.sleep(.5)
            check(http(base, "/crew/state", pin)[0] == 200, "view needs no control rights")
            check(http(base, "/remote/command", pin, "DECK 1 NEXT")[0] == 403, "try-it needs control rights")
            command("WEBMONITOR CONTROL ON")
        # FOUR WINDOWS, AND THE TWO BASELINES TAKEN BEFORE AND AFTER: the pages
        # off, then off with the same client polling the same address (each
        # answer a 404: the client's own work on a two-core runner cost the
        # desk ~1.1 ms a frame, which the gate once charged to the pages);
        # then on idle and on polled; then both baselines again. Each ON window
        # is judged against the mean of its baseline's two readings, so a
        # runner that slows down over the minute (bfe82c86: 29.0, 30.1, 30.1,
        # 32.0 ms, rising window by window) is not read as the pages' cost.
        #
        # ONE DESK STATE FOR ALL SIX: the cases above leave the 180 s cue
        # playing at SPEED 2, which runs out 90 s after its take, partway
        # through these windows. Playing it cost the runner ~10 ms a frame, so
        # its end moved the baseline under the gate (CI on cf4a132e: 32.4,
        # 32.7, 32.3, 32.0 ms, then 22.8 and 24.7 once it had stopped). Stop it
        # first and confirm, so every window measures the same idle desk.
        command("DECK 1")
        command("STOP")
        time.sleep(1)
        st = send(port, "STATUS")
        check("status=Playing" not in st, "nothing plays during the timing windows",
              "" if "status=Playing" not in st else st[:200])
        poll_404 = (lambda: http(base, "/crew/state", pin)) if base else None
        # ALTERNATING PAIRS, JUDGED ON THE MEDIAN. One long stretch each (off,
        # on, off again) still charged a runner's slowdown to the pages when it
        # fell on the ON stretch: the release build of 0.99.432 read 24.2 ms
        # off, 31.6 on, and 30.0 off AGAIN (the runner had slowed, not the
        # pages). Now four rounds, each an OFF and an ON window back to back
        # (idle, and with the same client polling), the order swapped every
        # round so slow drift lands on both sides alike; the gate reads the
        # median of the four differences, which one slow round cannot move.
        # A STEADY BASELINE FIRST. On a runner that stalls on its own (CI on
        # d27a17a1: the OFF windows alone read 26.9, 28.6, 33.2 and 28.5 ms,
        # while steady Linux runs keep them within about a millisecond), no
        # gate of a millisecond can tell the pages from the machine. So the
        # four rounds are measured again, up to twice, until the OFF windows
        # agree within OFF_SPREAD (a share of their mean: Windows runners
        # spread about 10% with nothing wrong), and that set is judged on its
        # median. Unsteadiness is reported, never failed on its own.
        #
        # A RUNNER THAT NEVER SETTLES IS JUDGED ON ALL TWELVE PAIRS. Some flip
        # between two speeds, 22-25 and 31-32 ms a frame, with the pages on or
        # off alike (CI on c965bcd6 and 624d66a3, 2026-12-23), so a pair reads
        # -8, 0 or +9 ms by where the flip fell, and the median of four is a
        # toss: the first of those two runs read -0.2 ms and passed, the second
        # +2.2 and failed. What such a machine can still show is a cost that is
        # there nearly every time: ten of the twelve pairs slower by more than
        # the gate, which chance alone brings one time in fifty.
        OFF_SPREAD = 0.15

        def rounds(attempt):
            idle, polled, offs = [], [], []
            for rnd in range(4):
                order = ("off", "on") if rnd % 2 == 0 else ("on", "off")
                got = {}
                for state_name in order:
                    command("CREW ON" if state_name == "on" else "CREW OFF")
                    time.sleep(1.5)
                    tag = "%s, round %d%s" % (state_name.upper(), rnd + 1,
                                               "" if attempt == 1 else " (attempt %d)" % attempt)
                    got[state_name] = performance(port, tag, seconds=5)
                    if base:
                        poller = state if state_name == "on" else poll_404
                        got[state_name + "_poll"] = performance(
                            port, tag.replace(",", " polled,", 1), poller, seconds=5)
                if got.get("off") is not None:
                    offs.append(got["off"])
                if got.get("on") is not None and got.get("off") is not None:
                    idle.append(got["on"] - got["off"])
                if base and got.get("on_poll") is not None and got.get("off_poll") is not None:
                    polled.append(got["on_poll"] - got["off_poll"])
            return idle, polled, offs

        every_idle, every_polled, steady = [], [], False
        for attempt in range(1, 4):
            idle, polled, offs = rounds(attempt)
            spread = (max(offs) - min(offs)) / (sum(offs) / len(offs)) if len(offs) == 4 else None
            steady = spread is not None and spread <= OFF_SPREAD
            print("  OFF windows %s ms: spread %s of their mean (steady at <= %.0f%%): %s" %
                  (" ".join("%.1f" % v for v in offs), "%.0f%%" % (spread * 100) if spread is not None else "?",
                   OFF_SPREAD * 100,
                   "steady" if steady else "unsteady, measuring again" if attempt < 3 else
                   "unsteady; judging every pair"), flush=True)
            every_idle += idle
            every_polled += polled
            if steady:
                break
        idle_diffs, poll_diffs = (idle, polled) if steady else (every_idle, every_polled)
        command("CREW OFF")
        if base:
            check(http(base, "/crew/state", pin)[0] == 404, "disable closes state immediately")

        def median(xs):
            xs = sorted(xs)
            return None if not xs else (xs[len(xs) // 2] if len(xs) % 2 else (xs[len(xs) // 2 - 1] + xs[len(xs) // 2]) / 2.0)
        print("  pairs, ON minus OFF (ms): idle %s; polled %s" %
              (" ".join("%+.2f" % d for d in idle_diffs), " ".join("%+.2f" % d for d in poll_diffs)))

        def judge(diffs, what):
            m = median(diffs)
            if m is None:
                check(False, what, "no pairs")
            elif steady:
                check(m <= 1, "%s, median of 4 pairs <= 1 ms" % what, "%.3f ms" % m)
            else:
                slower = sum(d > 1 for d in diffs)
                check(slower * 6 < len(diffs) * 5, "%s, on an unsteady machine: not in 10 of 12 pairs" % what,
                      "%d of %d over 1 ms, median %.3f ms" % (slower, len(diffs), m))
        judge(idle_diffs, "idle frame-time increase")
        if base:
            judge(poll_diffs, "polling frame-time increase (against the same polling, off)")
    finally:
        desk.close()
    print("crew pages: %d failures; run folder: %s" % (failures, root))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
