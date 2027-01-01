#!/usr/bin/env python3
"""Nobody outside can make themselves a controller, or reach a verb that only
this computer may use by wrapping it in another one.

Runs the real app headless and talks to it from this machine's own LAN address,
which arrives as another machine's connection would (tools/check_control_trust.py):

  - an ATEM packet or an NDI event is a trigger: it takes and stops cues, and
    "DECK 1 <anything else>" does not get past it;
  - a trusted machine cannot SET who is trusted, or read the passphrases;
  - a sequence's later steps are still the machine's that sent it;
  - with a passphrase set, plain lines over UDP are refused;
  - a web page open on this computer cannot drive the vMix or HyperDeck ports.

    python3 tools/check_outside_commands.py [--exe PATH]
"""
import argparse
import os
import re
import socket
import subprocess
import sys
import tempfile
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from check_control_trust import free_port, lan_address, session  # noqa: E402
from deckboy_testroot import populate  # noqa: E402

ROOT = Path(__file__).resolve().parent.parent
FOREIGN = "10.200.200.200"      # nobody: only ever looked for in the trusted list


def http(port, request):
    try:
        with socket.create_connection(("127.0.0.1", port), timeout=3) as sock:
            sock.settimeout(1.5)
            sock.sendall(request.replace("\n", "\r\n").encode())
            data = b""
            while len(data) < 65536:
                chunk = sock.recv(4096)
                if not chunk:
                    break
                data += chunk
    except OSError:
        pass
    return data.decode(errors="replace")


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--exe", default=str(ROOT / "build/windows/Release/Deckboy.exe"))
    args = parser.parse_args()
    lan = lan_address()
    if not lan:
        print("SKIP: this machine has no non-loopback IPv4 address to test from")
        return 0
    (ROOT / "build").mkdir(exist_ok=True)
    work = Path(tempfile.mkdtemp(prefix="outside-commands-", dir=ROOT / "build"))
    populate(str(work))
    ports = {name: free_port() for name in ("companion", "hyperdeck", "vmix_http", "vmix_tcp", "atem")}
    show = work / "data/default.deckboy"
    show.write_text(
        "update_check\t0\nui_sounds\t0\nallow_remote_network\t1\nhyperdeck_enabled\t1\n"
        "integration_atem_trigger\t1\nintegration_ndi_trigger\t1\nweb_monitor_pin\tpin-for-this-test\n"
        f"vmix_api_enabled\t1\nvmix_http_port\t{ports['vmix_http']}\nvmix_tcp_port\t{ports['vmix_tcp']}\n",
        encoding="utf-8")
    env = dict(os.environ, DECKBOY_ROOT=str(work), DECKBOY_STATE_DIR=str(work / "state"),
               DECKBOY_PROJECT=str(show), DECKBOY_COMPANION_PORT=str(ports["companion"]),
               DECKBOY_HYPERDECK_PORT=str(ports["hyperdeck"]), DECKBOY_ATEM_BRIDGE_PORT=str(ports["atem"]),
               SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy", DECKBOY_RENDERER="software")
    log = (work / "app.log").open("w", encoding="utf-8")
    app = subprocess.Popen([args.exe, "--allow-multi-instance", str(show)], env=env, cwd=ROOT,
                           stdout=log, stderr=log, creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
    checks = failures = 0

    def expect(condition, label, detail=""):
        nonlocal checks, failures
        checks += 1
        failures += not condition
        print(("ok   " if condition else "FAIL ") + label + (f"  [{detail}]" if detail and not condition else ""),
              flush=True)

    def local(line):
        return (session("127.0.0.1", ports["companion"], [line]) or [""])[0]

    def remote(*lines):
        return session(lan, ports["companion"], list(lines)) or [""]

    def packet(port, text):
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as udp:
            udp.sendto(text.encode(), (lan, port))
        time.sleep(0.6)

    def blackout():
        found = re.search(r"\bblackout=(\w+)", local("STATUS"))
        return found.group(1) if found else "?"

    try:
        until = time.monotonic() + 60
        while not local("PING").startswith("OK"):
            if time.monotonic() > until:
                raise AssertionError("app did not answer on loopback")
            time.sleep(0.3)
        time.sleep(1.0)

        # 1. A trigger is a trigger. Nobody is trusted yet.
        for wrapped in (f"DECK 1 TRUST {FOREIGN}", f"DECKBOY DECK 1 TRUST {FOREIGN}", f"DECK 1 DECK 1 TRUST {FOREIGN}"):
            packet(ports["atem"], wrapped)
            expect(FOREIGN not in local("TRUST LIST"), f"ATEM packet '{wrapped.split(' TRUST')[0]} TRUST' trusts nobody",
                   local("TRUST LIST"))
            local(f"TRUST REMOVE {FOREIGN}")
        for event in (f"DECK 1 TRUST {FOREIGN}", f'<x command="DECK 1 TRUST {FOREIGN}"/>',
                      f"<deckboy>CMD: DECK 1 TRUST {FOREIGN}</deckboy>"):
            local("NDIEVENT " + event)
            time.sleep(0.3)
            expect(FOREIGN not in local("TRUST LIST"), "NDI event trusts nobody", event)
            local(f"TRUST REMOVE {FOREIGN}")
        packet(ports["atem"], "DECK 1 DASH SET 9 X | STOP")
        expect("STOP" not in local("DASH 9 STATUS") + local("DASH"), "a trigger cannot write a dashboard button", local("DASH"))
        local("DASH CLEAR 9")
        local("DECKADD")
        packet(ports["atem"], "DECK 2")
        expect("focus=2" in local("STATUS"), "a trigger still does its job: DECK 2 focuses it", local("STATUS")[:60])

        # 2. A trusted machine drives the show; it does not decide who else may.
        local(f"TRUST {lan}")
        expect(remote("PING")[0].startswith("OK"), "a trusted machine is answered")
        for line in (f"SET trusted_controllers {lan}, {FOREIGN}", "SET allow_remote_network 0", "SET companion_passphrase x",
                     "GET companion_passphrase", "GET web_monitor_pin", "GET WEB_MONITOR_PIN", "DECK 1 GET web_monitor_pin",
                     "SET recording_dir /tmp", f"DASH SET 3 A | SET trusted_controllers {FOREIGN}",
                     "WATCH 1 /", "BROWSE /", "MUSIC RENDER x.mp4", "SHORTCUTS EXPORT x", "CUEPICTURE FILE x",
                     "SCOREFEED FILE x", f"SEQ WAIT 0.2 ; TRUST {FOREIGN}"):
            reply = remote(line)[0]
            expect(reply.startswith("ERR") and "this computer" in reply and "pin-for" not in reply,
                   f"'{' '.join(line.split()[:2])}' refused from another machine", reply)
        expect(remote("GET theme")[0].startswith("OK"), "an ordinary setting is still readable", remote("GET theme")[0])
        expect(remote("SEQ WAIT 0.1 ; BLACKOUT ON")[0].startswith("OK"), "a sequence of ordinary steps still runs")
        time.sleep(0.8)
        expect(blackout() == "on", "and did what it says", blackout())
        local("BLACKOUT OFF")
        local("DASH SET 5 Later | WAIT 0.2 ; COMPANIONPASS from-a-button")
        remote("DASH 5")
        time.sleep(1.0)
        expect(local("COMPANIONPASS").endswith("off"), "a button's later steps stay the caller's", local("COMPANIONPASS"))
        expect(FOREIGN not in local("TRUST LIST"), "the list is as it was", local("TRUST LIST"))

        # 3. A passphrase cannot be walked round over UDP.
        packet(ports["companion"], "BLACKOUT ON\n")
        expect(blackout() == "on", "with no passphrase, a trusted machine's UDP line works", blackout())
        local("BLACKOUT OFF")
        local("COMPANIONPASS correct-horse")
        time.sleep(0.4)
        packet(ports["companion"], "BLACKOUT ON\n")
        expect(blackout() == "off", "with one, it is refused", blackout())
        local("COMPANIONPASS OFF")

        # 4. A web page open in a browser on this computer.
        page = "Host: 127.0.0.1\nOrigin: https://example.com\nContent-Type: text/plain\n"
        for header in ("Origin: https://example.com", "Referer: https://example.com/", "Sec-Fetch-Site: cross-site"):
            reply = http(ports["vmix_http"], f"GET /api?Function=FadeToBlack HTTP/1.1\nHost: 127.0.0.1\n{header}\n\n")
            time.sleep(0.4)
            expect(" 403 " in reply.split("\r\n")[0] and blackout() == "off",
                   f"vMix HTTP refuses a web page ({header.split(':')[0]})", reply[:40] + blackout())
            local("BLACKOUT OFF")
        reply = http(ports["vmix_tcp"], f"POST / HTTP/1.1\n{page}\nFUNCTION FadeToBlack\n")
        time.sleep(0.4)
        expect("OK" not in reply and blackout() == "off", "vMix TCP drops a web page", reply[-60:])
        local("BLACKOUT OFF")
        reply = http(ports["hyperdeck"], f"POST / HTTP/1.1\n{page}\nstop\n")
        expect("200 ok" not in reply, "HyperDeck drops a web page", reply[-60:])
        reply = http(ports["hyperdeck"], "device info\n")
        expect("204 device info" in reply, "HyperDeck still answers a controller", reply[-60:])
        reply = http(ports["vmix_http"], "GET /api?Function=FadeToBlack HTTP/1.1\nHost: 127.0.0.1\n\n")
        time.sleep(0.4)
        expect(" 200 " in reply.split("\r\n")[0] and blackout() == "on", "vMix HTTP still answers a panel", reply[:40])
        expect(app.poll() is None, "Deckboy is still running")
    finally:
        app.kill()
        app.wait(timeout=10)
        log.close()
    print(f"outside commands: {checks} checks, {failures} failures; evidence: {work}")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
