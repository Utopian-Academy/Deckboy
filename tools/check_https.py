#!/usr/bin/env python3
"""HTTPS for the Web Monitor and the phone remote, on the real app.

WHY THIS EXISTS. The roadmap's "encrypted connections (HTTPS) for the Web
Monitor and the phone remote": until now a phone's passphrase and its every
command crossed the venue's Wi-Fi in plain text. With Encryption on, the same
pages are served over HTTPS on a port of their own, and the network is sent
there from plain HTTP.

The checks use Python's own TLS client, which checks the certificate the way
a browser does once it has been told to trust it:

  * WEBMONITOR HTTPS ON opens the port and names the certificate's fingerprint
  * a client that trusts that certificate connects (TLS 1.2), the fingerprint
    it sees is the one Deckboy names, and the certificate names this address
  * the Web Monitor's page comes over HTTPS
  * plain HTTP from the network is sent to HTTPS (301), a command over plain
    HTTP is refused, and plain HTTP sent to the HTTPS port is sent there too
  * phone control over HTTPS sees the phone's real address: on a private
    network the passphrase works over HTTPS; on any other the remote refuses
    the address, as it does over HTTP (it never takes the phone for this
    computer)
  * a client that does not trust the certificate is refused by its own check
  * HTTPS OFF closes the port; a given certificate (CERT) is used, and OWN
    goes back to the desk's own
  * the desk's key is kept in its state folder, readable by its owner only,
    and never in the show file

    python3 tools/check_https.py --exe build/linux/Deckboy
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import socket
import ssl
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from deckboy_testroot import populate  # noqa: E402

ROOT = Path(__file__).resolve().parent.parent
PIN = "https-test-4826"


def free_port():
    with socket.socket() as sock:
        sock.bind(("127.0.0.1", 0))
        return sock.getsockname()[1]


def command(port, line):
    with socket.create_connection(("127.0.0.1", port), timeout=10) as sock:
        sock.sendall((line + "\n").encode())
        result = b""
        while b"\n" not in result:
            chunk = sock.recv(65536)
            if not chunk:
                raise ConnectionError("control socket closed without a reply")
            result += chunk
        return result.decode().strip()


SOURCE = {"address": None}   # where the "phone" connects from (--phone)


def connect(host, port, timeout=10):
    source = (SOURCE["address"], 0) if SOURCE["address"] else None
    return socket.create_connection((host, port), timeout=timeout, source_address=source)


def raw_http(host, port, request, context=None):
    """Sends a request as written; the status line, headers and body."""
    sock = connect(host, port)
    if context is not None:
        sock = context.wrap_socket(sock, server_hostname=host)
    try:
        sock.sendall(request.encode())
        data = b""
        while True:
            chunk = sock.recv(65536)
            if not chunk:
                break
            data += chunk
    finally:
        sock.close()
    head, _, body = data.partition(b"\r\n\r\n")
    lines = head.decode(errors="replace").split("\r\n")
    status = int(lines[0].split()[1]) if lines and len(lines[0].split()) > 1 else 0
    headers = {}
    for line in lines[1:]:
        if ":" in line:
            k, v = line.split(":", 1)
            headers[k.strip().lower()] = v.strip()
    return status, headers, body.decode(errors="replace")


def private(address):
    a = [int(x) for x in address.split(".")]
    return a[0] == 10 or (a[0] == 172 and 16 <= a[1] <= 31) or (a[0] == 192 and a[1] == 168)


def wait_for(fn, seconds=20):
    until = time.monotonic() + seconds
    while time.monotonic() < until:
        try:
            result = fn()
            if result:
                return result
        except (OSError, ValueError, ssl.SSLError):
            pass
        time.sleep(0.2)
    raise AssertionError("timed out")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", default=str(ROOT / "build/linux/Deckboy"))
    parser.add_argument("--desk", help="this computer's network address to serve on (default: its own)")
    parser.add_argument("--phone", help="a second address of this computer to connect from, as a phone on the "
                                        "network would (CI adds two private addresses for this)")
    args = parser.parse_args()
    SOURCE["address"] = args.phone
    work = Path(tempfile.mkdtemp(prefix="deckboy-https-"))
    populate(str(work))
    show = work / "data/default.deckboy"
    show.write_text("update_check\t0\n", encoding="utf-8")
    state_dir = work / "state"
    # The server follows this computer's network address; name it, so the
    # check runs the same on a runner whose address is not a private one.
    lan = args.desk
    if not lan:
        probe = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        try:
            probe.connect(("192.0.2.1", 9))
            lan = probe.getsockname()[0]
        finally:
            probe.close()
    lan_file = work / "lan-address.txt"
    lan_file.write_text(lan + "\n", encoding="utf-8")
    port, web, secure = free_port(), free_port(), free_port()
    env = dict(os.environ, DECKBOY_ROOT=str(work), DECKBOY_STATE_DIR=str(state_dir),
               DECKBOY_PROJECT=str(show), DECKBOY_COMPANION_PORT=str(port),
               DECKBOY_TEST_LAN_ADDRESS_FILE=str(lan_file),
               SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy", DECKBOY_RENDERER="software")
    log = (work / "app.log").open("w", encoding="utf-8")
    app = subprocess.Popen([str(Path(args.exe).resolve()), "--allow-multi-instance", str(show)],
                           env=env, cwd=ROOT, stdout=log, stderr=log,
                           creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
    fails = []

    def note(name, ok, detail=""):
        print("  %-62s %s" % (name, "ok" if ok else "FAIL  " + str(detail)[:200]), flush=True)
        if not ok:
            fails.append(name)

    try:
        wait_for(lambda: command(port, "PING").startswith("OK"), 60)
        print("check: HTTPS for the Web Monitor and the phone remote")
        print()
        command(port, "OUTPUT OFF")
        command(port, f"WEBMONITOR PORT {web}")
        command(port, "WEBMONITOR PIN " + PIN)
        command(port, "WEBMONITOR SHARE ON")
        command(port, "WEBMONITOR ON")
        command(port, "WEBMONITOR CONTROL ON")
        reply = command(port, f"WEBMONITOR HTTPS PORT {secure}")
        note("HTTPS PORT answers", reply.startswith("OK"), reply)
        reply = command(port, "WEBMONITOR HTTPS ON")
        note("HTTPS ON opens the port", "state=on" in reply, reply)
        fingerprint = reply.split("sha256=", 1)[1].split()[0] if "sha256=" in reply else ""
        note("and names the certificate's SHA-256 fingerprint", len(fingerprint) == 95, reply)
        phone = command(port, "PHONE STATUS")
        note("the phone's address is https", "https://" in phone, phone)
        host = phone.split("https://", 1)[1].split(":", 1)[0] if "https://" in phone else "127.0.0.1"

        # The certificate, as a browser gets it.
        pem = wait_for(lambda: ssl.get_server_certificate((host, secure), timeout=5))
        der = ssl.PEM_cert_to_DER_cert(pem)
        seen = ":".join("%02X" % b for b in hashlib.sha256(der).digest())
        note("the fingerprint a browser sees is the one the desk names", seen == fingerprint, seen)
        trusted = ssl.create_default_context(cadata=pem)
        trusted.check_hostname = True
        with trusted.wrap_socket(connect(host, secure), server_hostname=host) as s:
            version = s.version()
        note("a browser that trusts it connects, and the certificate names " + host, version == "TLSv1.2", version)

        status, headers, body = raw_http(host, secure, f"GET / HTTP/1.1\r\nHost: {host}:{secure}\r\n"
                                         "Connection: close\r\n\r\n", trusted)
        note("the Web Monitor's page comes over HTTPS", status in (200, 401) and "<" in body, status)

        if args.phone:
            status, headers, _ = raw_http(host, web, f"GET /remote HTTP/1.1\r\nHost: {host}:{web}\r\n"
                                          "Connection: close\r\n\r\n")
            note("plain HTTP from the network is sent to HTTPS",
                 status == 301 and headers.get("location") == f"https://{host}:{secure}/remote", (status, headers))
            status, _, body = raw_http(host, web, f"POST /remote/command HTTP/1.1\r\nHost: {host}:{web}\r\n"
                                       f"X-Deckboy-Pin: {PIN}\r\nContent-Length: 9\r\nConnection: close\r\n\r\n"
                                       "DECK 1 GO")
            note("a command over plain HTTP from the network is refused", status == 403 and "HTTPS only" in body,
                 (status, body))
        else:
            status, headers, _ = raw_http(host, web, f"GET /remote HTTP/1.1\r\nHost: {host}:{web}\r\n"
                                          "Connection: close\r\n\r\n")
            note("this computer itself is not sent to HTTPS", status != 301, (status, headers))
            print("  (no --phone address, so the network's side of plain HTTP was not checked)")
        status, headers, _ = raw_http(host, secure, f"GET /remote HTTP/1.1\r\nHost: {host}:{secure}\r\n"
                                      "Connection: close\r\n\r\n")
        note("plain HTTP sent to the HTTPS port is sent to HTTPS", status == 301 and
             headers.get("location", "").startswith("https://"), (status, headers))

        state = (f"POST /remote/state HTTP/1.1\r\nHost: {host}:{secure}\r\nOrigin: https://{host}:{secure}\r\n"
                 f"X-Deckboy-Pin: {PIN}\r\nContent-Type: text/plain\r\nContent-Length: 0\r\nConnection: close\r\n\r\n")
        status, _, body = raw_http(host, secure, state, trusted)
        if private(args.phone or host):
            note("phone control over HTTPS: the passphrase works", status == 200 and body.startswith("{"),
                 (status, body))
            json.loads(body)
            wrong = state.replace(PIN, "wrong-pass")
            status, _, _ = raw_http(host, secure, wrong, trusted)
            note("and a wrong passphrase is refused", status == 401, status)
            foreign = state.replace(f"Origin: https://{host}", "Origin: http://" + host)
            status, _, _ = raw_http(host, secure, foreign, trusted)
            note("an http:// origin is not this page's origin over HTTPS", status == 403, status)
        else:
            note("phone control over HTTPS sees the phone's real address (%s is not private)" % host,
                 status == 403 and "private LAN" in body, (status, body))

        untrusting = ssl.create_default_context()
        try:
            with untrusting.wrap_socket(connect(host, secure), server_hostname=host):
                refused = False
        except ssl.SSLCertVerificationError:
            refused = True
        note("a browser that has not accepted the certificate is stopped by its own check", refused)

        key = state_dir / "web-https-key.pem"
        note("the desk's key is in its state folder", key.exists())
        if os.name == "posix":
            note("readable by its owner only", key.exists() and (key.stat().st_mode & 0o077) == 0,
                 oct(key.stat().st_mode) if key.exists() else "missing")
        command(port, "SAVE")
        time.sleep(0.5)
        desk = (state_dir / "desk-settings.deckboy").read_text(encoding="utf-8")
        saved = show.read_text(encoding="utf-8")
        note("the setting is the desk's, and no key is in a show or settings file",
             "web_https\t1" in desk and "PRIVATE KEY" not in saved + desk)

        # A certificate the operator gives (here one made by the check itself,
        # as `tailscale cert` would make one).
        other = work / "given"
        other.mkdir()
        made = subprocess.run(["openssl", "req", "-x509", "-newkey", "ec", "-pkeyopt", "ec_paramgen_curve:prime256v1",
                               "-nodes", "-days", "30", "-subj", "/CN=given", "-addext", f"subjectAltName=IP:{host}",
                               "-keyout", str(other / "key.pem"), "-out", str(other / "cert.pem")],
                              capture_output=True)
        if made.returncode == 0:
            reply = command(port, f"WEBMONITOR HTTPS CERT {other / 'cert.pem'} {other / 'key.pem'}")
            note("CERT takes a given certificate", "certificate=given" in reply, reply)
            given = (other / "cert.pem").read_text()
            pem2 = wait_for(lambda: ssl.get_server_certificate((host, secure), timeout=5))
            note("and serves it", ssl.PEM_cert_to_DER_cert(pem2) == ssl.PEM_cert_to_DER_cert(given))
            reply = command(port, f"WEBMONITOR HTTPS CERT {other / 'cert.pem'} {other / 'cert.pem'}")
            note("a key that is not a key is refused", reply.startswith("ERR"), reply)
            reply = command(port, "WEBMONITOR HTTPS OWN")
            pem3 = wait_for(lambda: ssl.get_server_certificate((host, secure), timeout=5))
            note("OWN goes back to the desk's own, made fresh", "certificate=own" in reply and pem3 != pem2 and
                 pem3 != pem, reply)
        else:
            print("  (no openssl here, so a given certificate was not checked)")

        reply = command(port, "WEBMONITOR HTTPS OFF")
        try:
            connect(host, secure, timeout=3).close()
            closed = False
        except OSError:
            closed = True
        note("HTTPS OFF closes the port", closed and "https=off" in reply, reply)
        status, _, _ = raw_http(host, web, f"GET / HTTP/1.1\r\nHost: {host}:{web}\r\nConnection: close\r\n\r\n")
        note("and plain HTTP serves again", status in (200, 401), status)
    finally:
        app.terminate()
        try:
            app.wait(timeout=15)
        except subprocess.TimeoutExpired:
            app.kill()
    print()
    if fails:
        for f in fails:
            print("FAIL:", f)
        print("log:", work / "app.log")
        return 1
    print("HTTPS: all cases pass")
    return 0


if __name__ == "__main__":
    sys.exit(main())
