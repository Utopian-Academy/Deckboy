#!/usr/bin/env python3
"""This desk's name: one name other machines see for this computer.

Settings > Network > THIS DESK, or DESKNAME. A desk setting (kept with the
computer, never in a show). Each surface is read over its own wire:

  - not set: everything keeps its old name (STATUS desk="Deckboy", OSC Query
    "Deckboy OSC Query", the phone page "Deckboy");
  - set: STATUS and STATUS JSON, OSC Query's page and document, the phone
    remote page's title, the NMOS node's label (and its id does NOT change:
    controllers patched to it keep it), and FOLLOW's handshake to a leader;
  - a quote, a tab or a long name is cleaned (apostrophe, space, 40 chars);
  - it comes back after a restart, and a show opened does not change it;
  - CLEAR puts every surface back.

    py -3 tools/check_desk_name.py [--exe build/windows/Release/Deckboy.exe]
"""
import argparse
import json
import os
import re
import socket
import subprocess
import sys
import tempfile
import threading
import time
import urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import deckboy_testroot  # noqa: E402
from check_loop_seam import send  # noqa: E402

failures = 0


def check(ok, name, detail=""):
    global failures
    print("  %-66s %s" % (name, "ok" if ok else "FAIL  %s" % (detail,)), flush=True)
    if not ok:
        failures += 1


def free_port():
    """A port free for TCP and for UDP: Deckboy listens on both. Windows keeps
    ranges of each back for itself, and a port that was only tried for TCP could
    be in one of UDP's ("could not bind", three checks in one run, 2026-12-24)."""
    for _ in range(100):
        with socket.socket() as tcp, socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as udp:
            tcp.bind(("0.0.0.0", 0))
            port = tcp.getsockname()[1]
            try:
                udp.bind(("0.0.0.0", port))
            except OSError:
                continue
            return port
    raise RuntimeError("no port is free for both TCP and UDP")


def http(url, timeout=5.0):
    try:
        with urllib.request.urlopen(url, timeout=timeout) as r:
            return r.read().decode("utf-8", "replace")
    except Exception as e:  # noqa: BLE001 - the reason is the detail
        return "ERROR %s" % e


def title(page):
    m = re.search(r"<title>(.*?)</title>", page, re.S)
    return m.group(1) if m else page[:80]


def status_desk(port):
    m = re.search(r' desk="([^"]*)"', send(port, "STATUS").splitlines()[0])
    return m.group(1) if m else None


def follow_line(port, deck_port):
    """Play a leading desk on a free port; return the first line the desk sends."""
    got = {}
    srv = socket.socket()
    srv.bind(("127.0.0.1", 0))
    srv.listen(1)
    srv.settimeout(8.0)
    lead = srv.getsockname()[1]

    def accept():
        try:
            conn, _ = srv.accept()
            conn.settimeout(5.0)
            data = b""
            while b"\n" not in data:
                chunk = conn.recv(256)
                if not chunk:
                    break
                data += chunk
            got["line"] = data.split(b"\n")[0].decode("utf-8", "replace")
            conn.close()
        except OSError as e:
            got["line"] = "ERROR %s" % e

    t = threading.Thread(target=accept)
    t.start()
    send(port, "SYNC FOLLOW 127.0.0.1:%d" % lead)
    t.join(10.0)
    send(port, "SYNC STOP")
    srv.close()
    return got.get("line", "")


class Desk:
    def __init__(self, exe, root, show, port):
        env = dict(os.environ, DECKBOY_ROOT=root, DECKBOY_COMPANION_PORT=str(port), DECKBOY_HIDE_WINDOWS="1",
                   DECKBOY_SURF_MOON_AGE="14.77")
        self.out = open(os.path.join(root, "log-%d.txt" % int(time.time() * 1000)), "w")
        # Its own port and root, so it may run beside another desk: without
        # --allow-multi-instance a desk from the check before, still closing,
        # made this one refuse to start (exit 2), and the check waited three
        # minutes for a desk that had gone (Windows CI, 2026-12-19).
        self.proc = subprocess.Popen([exe, show, "--allow-multi-instance"], env=env, cwd=os.path.dirname(exe),
                                     stdout=self.out, stderr=subprocess.STDOUT)
        for _ in range(120):
            if self.proc.poll() is not None:
                raise RuntimeError("the desk exited during start-up (code %s); its log: %s"
                                   % (self.proc.returncode, self.out.name))
            try:
                send(port, "HELP", timeout=1.0)
                break
            except OSError:
                time.sleep(0.5)
        time.sleep(1.0)

    def close(self):
        self.proc.terminate()
        try:
            self.proc.wait(timeout=15)
        except subprocess.TimeoutExpired:
            self.proc.kill()
        self.out.close()


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--exe", default=os.path.join(HERE, "..", "build", "windows", "Release", "Deckboy.exe"))
    ap.add_argument("--port", type=int, default=5654)
    args = ap.parse_args()
    exe = os.path.abspath(args.exe)
    print("check: this desk's name\n")

    root = tempfile.mkdtemp(prefix="deckboy-desk-name-")
    os.makedirs(os.path.join(root, "data"), exist_ok=True)
    deckboy_testroot.populate(root)
    show = os.path.join(root, "a.deckboy")
    with open(show, "w", encoding="utf-8") as f:
        f.write("title\tShow A\nupdate_check\t0\n")
    port = args.port
    osc, web, nmos = free_port(), free_port(), free_port()

    desk = Desk(exe, root, show, port)
    try:
        # The phone's server listens on this computer's network address, as
        # in check_web_monitor_load.py; PHONE STATUS says which.
        for cmd in ("OSCQUERYPORT %d" % osc, "OSCQUERY ON", "WEBMONITOR PORT %d" % web,
                    "WEBMONITOR PIN desk-name-check-4821", "WEBMONITOR SHARE ON", "WEBMONITOR ON",
                    "WEBMONITOR CONTROL ON", "SET nmos_port %d" % nmos, "NMOS ON"):
            reply = send(port, cmd)
            check(reply.startswith("OK"), "set up: " + cmd, reply)
        time.sleep(2.0)
        phone = send(port, "PHONE STATUS")
        host = phone.split("http://", 1)[1].split(":", 1)[0] if "http://" in phone else "127.0.0.1"
        remote_url = "http://%s:%d/remote" % (host, web)
        has_phone = "http://" in phone
        if not has_phone:
            print("    SKIPPED: the phone page cases -- this computer has no private network address (%s)" % phone)
        node_url = "http://127.0.0.1:%d/x-nmos/node/v1.3/self" % nmos

        # 1. Not set: every surface keeps its old name.
        check(send(port, "DESKNAME").startswith("OK") and "not set" in send(port, "DESKNAME"),
              "not set at first", send(port, "DESKNAME"))
        check(status_desk(port) == "Deckboy", "STATUS desk=\"Deckboy\"", status_desk(port))
        check(title(http("http://127.0.0.1:%d/" % osc)) == "Deckboy OSC Query", "OSC Query page: Deckboy OSC Query",
              title(http("http://127.0.0.1:%d/" % osc)))
        if has_phone:
            check(title(http(remote_url)) == "Deckboy", "phone page: Deckboy", title(http(remote_url)))
        before = http(node_url)
        node_before = json.loads(before) if before.startswith("{") else {}
        check(node_before.get("label") == "Deckboy", "NMOS node: Deckboy", before[:120])

        # 2. Set: every surface says it.
        reply = send(port, "DESKNAME STAGE LEFT")
        check(reply.startswith("OK") and "STAGE LEFT" in reply, "DESKNAME STAGE LEFT", reply)
        time.sleep(2.5)   # NMOS re-registers on its next service
        check(status_desk(port) == "STAGE LEFT", "STATUS desk=\"STAGE LEFT\"", status_desk(port))
        status_json = json.loads(send(port, "STATUS JSON"))
        check(status_json.get("deskName") == "STAGE LEFT", "STATUS JSON deskName", status_json.get("deskName"))
        check(title(http("http://127.0.0.1:%d/" % osc)) == "STAGE LEFT OSC Query", "OSC Query page title",
              title(http("http://127.0.0.1:%d/" % osc)))
        doc = http("http://127.0.0.1:%d/oscquery" % osc)
        check(doc.startswith("{") and json.loads(doc).get("name") == "STAGE LEFT OSC Query",
              "OSC Query document name", doc[:120])
        if has_phone:
            check(title(http(remote_url)) == "STAGE LEFT", "phone page title", title(http(remote_url)))
        after = http(node_url)
        node_after = json.loads(after) if after.startswith("{") else {}
        check(node_after.get("label") == "STAGE LEFT", "NMOS node label", after[:120])
        check(node_after.get("id") and node_after.get("id") == node_before.get("id"),
              "NMOS node id unchanged by the rename", (node_before.get("id"), node_after.get("id")))
        line = follow_line(port, port)
        check(line.startswith("FOLLOW STAGE-LEFT desk "), "FOLLOW handshake: FOLLOW STAGE-LEFT desk ...", line)

        # 3. Cleaned: a quote, a tab, too long.
        send(port, 'DESKNAME Bob "the" desk\twith a very long name indeed, far too long')
        name = send(port, "DESKNAME").split(":", 1)[-1].strip()
        check('"' not in name and "\t" not in name and len(name) <= 40 and name.startswith("Bob 'the' desk"),
              "a quote, a tab and length are cleaned", name)
        send(port, "DESKNAME STAGE LEFT")
        time.sleep(0.8)
    finally:
        desk.close()

    # 4. Back after a restart; a show opened (with its own old name line) does not change it.
    show_b = os.path.join(root, "b.deckboy")
    with open(show_b, "w", encoding="utf-8") as f:
        f.write("title\tShow B\nupdate_check\t0\ndesk_name\tOTHER DESK\n")
    desk = Desk(exe, root, show_b, port + 1)
    try:
        check(status_desk(port + 1) == "STAGE LEFT", "after a restart into another show: still STAGE LEFT",
              status_desk(port + 1))
        send(port + 1, "DESKNAME CLEAR")
        # the reply comes before the frame that applies it: wait for it, up to 2 s
        named = status_desk(port + 1)
        for _ in range(20):
            if named == "Deckboy":
                break
            time.sleep(0.1)
            named = status_desk(port + 1)
        check(named == "Deckboy", "CLEAR: back to Deckboy", named)
    finally:
        desk.close()

    print()
    if failures:
        print("desk name: %d FAILED (run folder kept: %s)" % (failures, root))
        return 1
    print("desk name: all cases pass")
    return 0


if __name__ == "__main__":
    sys.exit(main())
