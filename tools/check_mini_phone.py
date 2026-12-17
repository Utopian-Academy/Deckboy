"""Deckboy Mini's phone control: the pairing card, the phone page and its gate.

Mini runs in a window with its own state folder, and this talks to it the way
a phone does (HTTP on the phone port) and the way a script does (the remote
port). It checks:

  - the page is served, and nothing is answered for another Host or Origin;
  - the pairing code works only while the card is up, and only once; a wrong
    one burns it and the card shows another; five wrong tries lock the address
    out for a while;
  - a paired phone's key works, a made-up one gets 401, and the key survives a
    restart;
  - phone control is off at first; Shift+I turns it on and Mini remembers it
    across a restart; PHONES OFF turns it off and the show carries on;
    --no-phone keeps it off whatever Shift+I said;
  - a phone may run the show (GO, take, standby and queue a cue, seek, skip,
    volume, blackout, loop, mute, shuffle, stop after, crossfade) and nothing
    else (QUIT, OUTSNAP, PAIR SHOW and the like are refused);
  - the card is drawn on the output, never shows while something plays, and
    closes when something does;
  - "pair another phone" from a paired phone, and forgetting one phone;
  - PHONES FORGET ALL forgets every phone, and so does a deckboy-forget-phones
    file in the state folder at the next start;
  - --pair-card always holds the first cue under the card until it closes.

    python tools/check_mini_phone.py [--exe build/windows/Release/deckboy-mini.exe]
    python3 tools/check_mini_phone.py --exe build/deckboy-mini --headless [--mini-lib DIR]
"""

import argparse
import json
import os
import re
import shutil
import socket
import struct
import subprocess
import sys
import tempfile
import time

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PORT = 5824
PHONE = 8094


def send(command, timeout=5.0):
    with socket.create_connection(("127.0.0.1", PORT), timeout=timeout) as s:
        s.settimeout(timeout)
        s.sendall((command + "\n").encode())
        data = b""
        end = time.time() + timeout
        while time.time() < end:
            try:
                chunk = s.recv(65536)
            except socket.timeout:
                break
            if not chunk:
                break
            data += chunk
            if data.endswith(b"\n"):
                time.sleep(0.05)
                s.settimeout(0.2)
        return data.decode(errors="replace").strip()


def field(key, text=None):
    m = re.search(r"\b%s=(\S+)" % key, text if text is not None else send("STATUS"))
    return m.group(1) if m else None


def pair_status():
    return send("PAIR STATUS")


def wait_for(get, want, seconds=3.0):
    end = time.time() + seconds
    got = get()
    while time.time() < end and got != want:
        time.sleep(0.1)
        got = get()
    return got


def http(method, path, headers=None, body="", host=None):
    """One request, as a phone's browser sends it; (status, headers, body)."""
    head = "%s %s HTTP/1.1\r\nHost: %s\r\n" % (method, path, host or "127.0.0.1:%d" % PHONE)
    for k, v in (headers or {}).items():
        head += "%s: %s\r\n" % (k, v)
    data = body.encode()
    if method == "POST":
        head += "Content-Length: %d\r\n" % len(data)
    with socket.create_connection(("127.0.0.1", PHONE), timeout=5) as s:
        s.sendall(head.encode() + b"\r\n" + data)
        out = b""
        while True:
            chunk = s.recv(65536)
            if not chunk:
                break
            out += chunk
    top, _, rest = out.partition(b"\r\n\r\n")
    lines = top.decode(errors="replace").split("\r\n")
    status = int(lines[0].split()[1]) if lines and len(lines[0].split()) > 1 else 0
    hdrs = {}
    for line in lines[1:]:
        k, _, v = line.partition(":")
        hdrs[k.strip().lower()] = v.strip()
    return status, hdrs, rest.decode(errors="replace")


def pair(code, agent="Mozilla/5.0 (iPhone; CPU iPhone OS 18_0 like Mac OS X)"):
    return http("POST", "/mini/pair", {"X-Deckboy-Pair": code, "User-Agent": agent})


def state(key, known=None):
    h = {"X-Deckboy-Key": key}
    if known:
        h["X-Deckboy-List"] = known
    status, _, body = http("POST", "/mini/state", h)
    return status, (json.loads(body) if status == 200 else body)


def command(key, text):
    status, _, body = http("POST", "/mini/command", {"X-Deckboy-Key": key}, text)
    return status, body.strip()


def pixel(path, fx, fy):
    """The colour at a fraction of the way across and down an SDL BMP."""
    with open(path, "rb") as f:
        data = f.read()
    offset = struct.unpack("<I", data[10:14])[0]
    width, height = struct.unpack("<ii", data[18:26])
    bpp = struct.unpack("<H", data[28:30])[0] // 8
    row = (width * bpp + 3) & ~3
    x = int(width * fx)
    y = int(abs(height) * fy)
    if height > 0:
        y = height - 1 - y
    at = offset + y * row + x * bpp
    b, g, r = data[at], data[at + 1], data[at + 2]
    return r, g, b


def snap(work, name):
    path = os.path.join(work, name)
    if os.path.exists(path):
        os.remove(path)
    send("OUTSNAP " + path)
    end = time.time() + 5
    while time.time() < end:
        try:
            with open(path, "rb") as f:
                head = f.read(6)
            if len(head) == 6 and os.path.getsize(path) == struct.unpack("<I", head[2:])[0]:
                return path
        except OSError:
            pass
        time.sleep(0.1)
    return None


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--exe", default=os.path.join(REPO, "build", "windows", "Release", "deckboy-mini.exe"))
    # Linux CI (the Pi's own build): no display, and Mini's own small ffmpeg.
    ap.add_argument("--headless", action="store_true")
    ap.add_argument("--mini-lib", default="")
    args = ap.parse_args()
    exe = os.path.abspath(args.exe)
    work = tempfile.mkdtemp(prefix="deckboy-mini-phone-")
    statedir = os.path.join(work, "state")
    os.makedirs(statedir)
    clips = []
    for n in range(3):
        path = os.path.join(work, "clip%d.wav" % (n + 1))
        subprocess.run(["ffmpeg", "-y", "-v", "error", "-f", "lavfi", "-i",
                        "anullsrc=r=48000:cl=stereo", "-t", "30", path], capture_output=True)
        clips.append(path)
    fails = []

    def note(name, ok, info=""):
        print("  %-60s %s" % (name, "ok" if ok else "FAIL  " + str(info)), flush=True)
        if not ok:
            fails.append(name)

    env = dict(os.environ)
    env.pop("NO_COLOR", None)
    env["DECKBOY_STATE_DIR"] = statedir
    env.setdefault("SDL_AUDIO_DRIVER", "dummy")
    if args.headless:
        env.update(SDL_VIDEO_DRIVER="dummy", SDL_AUDIODRIVER="dummy", DECKBOY_RENDERER="software")
    if args.mini_lib:
        env["LD_LIBRARY_PATH"] = args.mini_lib + os.pathsep + env.get("LD_LIBRARY_PATH", "")
    proc = None

    def start(extra=()):
        nonlocal proc
        proc = subprocess.Popen([exe, "--window", "--paused", "--plain", "--port", str(PORT),
                                 "--phone-port", str(PHONE)] + list(extra) + clips,
                                cwd=os.path.dirname(exe), env=env,
                                stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, stdin=subprocess.DEVNULL)
        for _ in range(60):
            try:
                send("PING", 1.0)
                return
            except OSError:
                time.sleep(0.5)

    def stop():
        nonlocal proc
        if proc is None:
            return
        try:
            send("QUIT", 2.0)
        except OSError:
            pass
        try:
            proc.wait(10)
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait()
        proc = None

    try:
        print("check: Deckboy Mini's phone control\n")
        start()
        st = pair_status()
        note("phone control is off at first", field("phone", st) == "off", st)
        try:
            http("GET", "/")
            listening = True
        except OSError:
            listening = False
        note("and nothing answers on the phone port", not listening)
        send("PRESS I")
        st = pair_status()
        note("Shift+I turns it on", field("phone", st) == "on", st)
        stop()
        start()
        st = pair_status()
        note("phone control is on after a restart (remembered), port %d, nothing paired" % PHONE,
             field("phone", st) == "on" and field("port", st) == str(PHONE) and field("phones", st) == "0", st)
        note("no card at start in a window", field("card", st) == "down", st)

        status, hdrs, body = http("GET", "/")
        note("the page is served", status == 200 and "text/html" in hdrs.get("content-type", "") and "/mini/pair" in body,
             status)
        note("with a content security policy", "default-src 'self'" in hdrs.get("content-security-policy", ""), hdrs)
        status, _, _ = http("GET", "/", host="evil.example:%d" % PHONE)
        note("the page is served for any Host (it holds nothing)", status == 200, status)
        status, _, _ = pair("AAAAAA")
        note("no card, no pairing", status == 403, status)
        status, _, _ = http("POST", "/mini/state", {"X-Deckboy-Key": "0" * 32})
        note("a made-up key gets 401", status == 401, status)
        status, _, _ = http("POST", "/mini/state", {"X-Deckboy-Key": "0" * 32}, host="evil.example:%d" % PHONE)
        note("another Host gets 403 (DNS rebinding)", status == 403, status)
        status, _, _ = http("POST", "/mini/state", {"X-Deckboy-Key": "0" * 32, "Origin": "http://evil.example"})
        note("another Origin gets 403", status == 403, status)
        status, _, _ = http("OPTIONS", "/mini/state")
        note("no preflight answered", status == 405, status)

        # ── The card ──
        send("PLAY")
        wait_for(lambda: field("status"), "Playing")
        reply = send("PAIR SHOW")
        note("no card while something plays", reply.startswith("ERR") and field("card", pair_status()) == "down", reply)
        send("PAUSE")
        reply = send("PAIR SHOW")
        st = pair_status()
        code = field("code", st)
        note("the card shows when nothing plays", reply.startswith("OK") and field("card", st) == "up", reply + " | " + st)
        note("with a six-letter code", bool(code) and re.fullmatch(r"[ACDEFGHJKMNPQRTUVWXY34679]{6}", code) is not None, code)
        time.sleep(0.3)
        shot = snap(work, "card.bmp")
        note("the card is drawn on the output", shot is not None and pixel(shot, 0.97, 0.03) == (15, 56, 15),
             shot and pixel(shot, 0.97, 0.03))
        send("PLAY")
        note("and closes when something plays", wait_for(lambda: field("card", pair_status()), "down") == "down",
             pair_status())
        send("PAUSE")
        send("PRESS i")
        st = pair_status()
        note("I on the keyboard shows it", field("card", st) == "up", st)
        send("PRESS i")
        note("and I again closes it", field("card", pair_status()) == "down", pair_status())

        # ── Pairing ──
        send("PAIR SHOW")
        first = field("code", pair_status())
        wrong = ("C" if first[0] != "C" else "D") + first[1:]
        status, _, body = pair(wrong)
        second = field("code", pair_status())
        note("a wrong code is refused", status == 403, "%s %s" % (status, body))
        note("and the card shows another", field("card", pair_status()) == "up" and second and second != first,
             (first, second))
        status, _, _ = pair(first)
        note("the burnt code no longer works", status == 403, status)
        third = field("code", pair_status())
        status, _, key = pair(third[:3].lower() + " " + third[3:].lower())
        key = key.strip()
        note("the code on the card pairs (typed loosely)", status == 200 and re.fullmatch(r"[0-9a-f]{32}", key) is not None,
             "%s %s" % (status, key))
        st = pair_status()
        note("pairing closes the card, one phone paired", field("card", st) == "down" and field("phones", st) == "1", st)
        status, _, _ = pair(third)
        note("a code works once", status == 403, status)

        status, s = state(key)
        note("a paired phone reads the state", status == 200 and s.get("count") == 3 and len(s.get("cues", [])) == 3, s)
        note("its name and itself in the list",
             s.get("phones") and s["phones"][0]["name"] == "iPhone 1" and s["phones"][0]["you"] is True, s.get("phones"))
        status, again = state(key, s.get("list"))
        note("the cue list only when it changed", status == 200 and "cues" not in again and again.get("list") == s.get("list"),
             again)

        # ── Commands ──
        status, body = command(key, "TAKE 2")
        note("TAKE 2", status == 200 and field("active") == "2", "%s %s" % (status, body))
        status, body = command(key, "PLAY")
        note("PLAY", status == 200 and wait_for(lambda: field("status"), "Playing") == "Playing", "%s %s" % (status, body))
        status, s = state(key)
        note("the phone sees it playing, and no pairing then", s.get("state") == "playing" and s.get("pairable") is False, s)
        status, body = command(key, "PAIR ANOTHER")
        note("pair another refused while playing", status == 409, "%s %s" % (status, body))
        status, body = command(key, "PAUSE")
        note("PAUSE", status == 200 and wait_for(lambda: field("status"), "Paused") == "Paused", "%s %s" % (status, body))
        status, body = command(key, "VOLUME 40")
        note("VOLUME 40", status == 200 and field("vol") == "40", "%s %s" % (status, body))
        status, body = command(key, "BLACKOUT TOGGLE")
        note("BLACKOUT TOGGLE", status == 200 and field("blackout") == "on", "%s %s" % (status, body))
        command(key, "BLACKOUT OFF")
        status, body = command(key, "SKIP")
        note("SKIP takes the next cue", status == 200 and field("active") == "3", "%s %s" % (status, body))
        status, body = command(key, "SKIPBACK")
        note("SKIPBACK the one before", status == 200 and field("active") == "2", "%s %s" % (status, body))
        _, s = state(key)
        note("the phone sees what plays next", s.get("next") == 3 and s.get("nextName"), s.get("next"))
        status, body = command(key, "SELECT 1")
        note("SELECT 1 picks cue 1", status == 200 and field("selected") == "1", "%s %s" % (status, body))
        status, body = command(key, "QUEUE 1")
        note("QUEUE 1 queues a cue", status == 200 and field("queued") == "1", "%s %s" % (status, body))
        command(key, "QUEUE 1")
        status, body = command(key, "SEEK 2")
        note("SEEK 2", status == 200, "%s %s" % (status, body))
        status, body = command(key, "SEEK -2")
        note("SEEK -2", status == 200, "%s %s" % (status, body))
        flags = {}
        for verb, key_ in [("LOOP", "loop"), ("MUTE", "muted"), ("SHUFFLE", "shuffle"), ("ENDAFTER", "endAfter")]:
            before = state(key)[1].get(key_)
            status, _ = command(key, verb + " TOGGLE")
            after = state(key)[1].get(key_)
            command(key, verb + " TOGGLE")
            flags[verb] = (status, before, after)
        note("LOOP, MUTE, SHUFFLE and ENDAFTER toggle, and the phone sees them",
             all(st_ == 200 and isinstance(b, bool) and a is (not b) for st_, b, a in flags.values()), flags)
        status, _ = command(key, "CROSSFADE NEXT")
        xf = state(key)[1].get("crossfade")
        note("CROSSFADE NEXT, and the phone sees it", status == 200 and isinstance(xf, (int, float)) and xf > 0, (status, xf))
        send("CROSSFADE 0")
        send("PAUSE")
        wait_for(lambda: field("status"), "Paused")
        status, body = command(key, "GO")
        note("GO plays the cue on air", status == 200 and wait_for(lambda: field("status"), "Playing") == "Playing",
             "%s %s %s" % (status, body, field("status")))
        command(key, "PAUSE")
        wait_for(lambda: field("status"), "Paused")
        refused = []
        for text in ["QUIT", "OUTSNAP " + os.path.join(work, "x.bmp"), "PAIR SHOW", "PHONES FORGET ALL",
                     "WATCH " + work, "SYNC FOLLOW 127.0.0.1", "VOLUME 101", "TAKE 0", "play", "GO\nQUIT",
                     "PHONES OFF", "SEEK 601", "CROSSFADE 3", "SPEED 2"]:
            status, _ = command(key, text)
            if status != 400:
                refused.append((text, status))
        note("everything else refused", not refused and proc.poll() is None, refused)
        status, body = command(key, "TAKE 9")
        note("a cue that is not there: 409", status == 409, "%s %s" % (status, body))

        # ── Pair another, forget one ──
        command(key, "STOP")
        status, body = command(key, "PAIR ANOTHER")
        st = pair_status()
        note("pair another from a paired phone", status == 200 and field("card", st) == "up", "%s %s | %s" % (status, body, st))
        status, _, key2 = pair(field("code", st), "Mozilla/5.0 (Linux; Android 15)")
        key2 = key2.strip()
        status2, s = state(key2)
        names = sorted(p["name"] for p in s.get("phones", [])) if status2 == 200 else []
        note("a second phone pairs", status == 200 and names == ["Android 1", "iPhone 1"], names)
        other = [p["id"] for p in s["phones"] if not p["you"]][0]
        status, body = command(key2, "PHONES FORGET " + other)
        note("a phone forgets another", status == 200 and state(key)[0] == 401 and state(key2)[0] == 200,
             "%s %s" % (status, body))
        status, body = command(key2, "PHONES FORGET 00000000")
        note("forgetting a phone that is not there: 404", status == 404, "%s %s" % (status, body))

        # ── Lockout ──
        send("PAIR SHOW")
        codes = []
        for _ in range(5):
            status, _, _ = pair("ZZZZZZ")
            codes.append(status)
        right = field("code", pair_status())
        status, _, _ = pair(right)
        note("five wrong codes lock the address out", codes == [403] * 5 and status == 429, (codes, status))
        time.sleep(2.2)
        status, _, key3 = pair(field("code", pair_status()))
        key3 = key3.strip()
        note("for two seconds the first time", status == 200, status)
        send("PHONES FORGET ALL")

        # ── Kept across a restart; off and on; forgetting them all ──
        send("PAIR SHOW")
        status, _, key = pair(field("code", pair_status()))
        key = key.strip()
        stop()
        start()
        note("a paired phone stays paired after a restart", state(key)[0] == 200, state(key)[0])
        send("PLAY")
        wait_for(lambda: field("status"), "Playing")
        reply = send("PHONES OFF")
        try:
            http("GET", "/")
            listening = True
        except OSError:
            listening = False
        note("PHONES OFF: the phone port closes and the show plays on",
             reply.startswith("OK") and not listening and field("status") == "Playing", reply)
        send("PAUSE")
        stop()
        start()
        note("and Mini remembers it is off", field("phone", pair_status()) == "off", pair_status())
        reply = send("PAIR SHOW")
        st = pair_status()
        note("asking for the pairing code turns it on", reply.startswith("OK") and field("phone", st) == "on" and
             field("card", st) == "up", reply + " | " + st)
        send("PAIR HIDE")
        note("with the phone still paired", state(key)[0] == 200, state(key)[0])
        send("PHONES FORGET ALL")
        note("PHONES FORGET ALL forgets every phone", state(key)[0] == 401 and field("phones", pair_status()) == "0",
             pair_status())
        send("PAIR SHOW")
        status, _, key = pair(field("code", pair_status()))
        key = key.strip()
        stop()
        with open(os.path.join(statedir, "deckboy-forget-phones"), "w") as f:
            f.write("forget them\n")
        start()
        note("a deckboy-forget-phones file forgets them at start",
             state(key)[0] == 401 and not os.path.exists(os.path.join(statedir, "deckboy-forget-phones")),
             state(key)[0])
        stop()

        # ── The card at start ──
        start(["--pair-card", "always"])
        st = pair_status()
        note("--pair-card always: the card at start", field("card", st) == "up", st)
        note("the first cue waits under it", field("active") == "1" and field("status") == "Paused", send("STATUS"))
        stop()
        proc = subprocess.Popen([exe, "--window", "--plain", "--port", str(PORT), "--phone-port", str(PHONE),
                                 "--pair-card", "always"] + clips,
                                cwd=os.path.dirname(exe), env=env,
                                stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, stdin=subprocess.DEVNULL)
        for _ in range(60):
            try:
                send("PING", 1.0)
                break
            except OSError:
                time.sleep(0.5)
        note("not paused: still waiting under the card", field("status") == "Paused" and field("card", pair_status()) == "up",
             send("STATUS"))
        status, _, _ = pair(field("code", pair_status()))
        note("and it plays when a phone pairs", status == 200 and wait_for(lambda: field("status"), "Playing") == "Playing",
             send("STATUS"))
        stop()

        start(["--no-phone"])
        st = pair_status()
        note("--no-phone: off though Mini remembers it on, and PAIR SHOW says why",
             field("phone", st) == "off" and send("PAIR SHOW").startswith("ERR"), st)
        send("PRESS I")
        reply = send("PHONES ON")
        note("and Shift+I and PHONES ON cannot turn it on", reply.startswith("ERR") and field("phone", pair_status()) == "off",
             reply)
        stop()
    finally:
        stop()
        shutil.rmtree(work, ignore_errors=True)

    print()
    if fails:
        print("FAILED: %d" % len(fails))
        for f in fails:
            print("  " + f)
        return 1
    print("all mini phone checks passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
