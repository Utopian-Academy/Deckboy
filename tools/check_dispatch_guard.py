"""Nested commands keep the caller's limits, and a command loop is an error, not a crash.

The 2026-10-19 audit (F1, F2) found the local-only check applied to the outer
verb only -- `DECK 1 TRUST x` from another machine changed the trust list, and
`DASH SET 1 Label|UISNAP <path>` (no spaces round the bar) stored and ran a
screenshot -- and that a dashboard slot reaching itself through `DECK 1 DASH 3`
overflowed the stack and closed the app mid-show.

Runs an isolated, hidden instance with dummy video and audio, trusts this
machine's LAN address, and talks to it from that address (a "network peer") and
from 127.0.0.1 (this computer).

    python tools/check_dispatch_guard.py [--exe build/windows/Release/Deckboy.exe]
"""
import argparse
import json
import os
import socket
import struct
from pathlib import Path
import subprocess
import sys
import tempfile
import time

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
from check_control_trust import free_port, lan_address, session  # noqa: E402
from deckboy_testroot import populate  # noqa: E402

failures = 0


def expect(ok, what, reply=""):
    global failures
    print(("ok   " if ok else "FAIL ") + what + ("" if ok else f"  [{reply}]"), flush=True)
    if not ok:
        failures += 1


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", default=str(ROOT / "build/windows/Release/Deckboy.exe"))
    args = parser.parse_args()
    (ROOT / "build").mkdir(exist_ok=True)
    work = Path(tempfile.mkdtemp(prefix="dispatch-", dir=ROOT / "build"))
    populate(str(work))
    port = free_port()
    show = work / "data/default.deckboy"
    show.write_text("update_check\t0\nui_sounds\t0\nallow_remote_network\t1\n", encoding="utf-8")
    env = dict(os.environ, DECKBOY_ROOT=str(work), DECKBOY_STATE_DIR=str(work / "state"),
               DECKBOY_PROJECT=str(show), DECKBOY_COMPANION_PORT=str(port),
               SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy", DECKBOY_RENDERER="software",
               DECKBOY_HIDE_WINDOWS="1")
    log = (work / "app.log").open("w", encoding="utf-8")
    proc = subprocess.Popen([str(Path(args.exe).resolve()), "--allow-multi-instance", str(show)], cwd=work, env=env,
                            stdout=log, stderr=log,
                            creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))

    def send(host, text):
        return (session(host, port, [text], timeout=4) or ["NO_REPLY"])[0]

    try:
        until = time.monotonic() + 45
        while not send("127.0.0.1", "PING").startswith("OK"):
            if time.monotonic() > until:
                raise RuntimeError("app did not answer")
            time.sleep(0.2)
        local = lambda text: send("127.0.0.1", text)  # noqa: E731
        lan = lan_address()
        if not lan:
            print("SKIP no LAN address to act as another machine")
            return 0
        peer = lambda text: send(lan, text)  # noqa: E731
        expect(local("TRUST " + lan).startswith("OK"), "trust this machine's LAN address")

        # F1: local-only verbs, however they are wrapped.
        for command in ["TRUST 192.0.2.77", "DECK 1 TRUST 192.0.2.77", "DECK 1 DECK 1 TRUST 192.0.2.77"]:
            reply = peer(command)
            expect(reply.startswith("ERR") and "this computer" in reply,
                   f"another machine is refused: {command}", reply)
        trusted = local("TRUST LIST")
        expect("192.0.2.77" not in trusted, "the trust list did not change", trusted)

        snap = work / "compact-dash.bmp"
        for spacing in ["|", " | "]:
            reply = peer(f"DASH SET 1 Probe{spacing}UISNAP {snap}")
            expect(reply.startswith("ERR"), f"another machine cannot store UISNAP ('{spacing}')", reply)
        reply = peer(f"SCRIPTCUE ADD DECK 1 UISNAP {snap}")
        expect(reply.startswith("ERR"), "another machine cannot store a wrapped UISNAP in a script", reply)

        # Stored by this computer, fired from another: checked when it runs.
        expect(local(f"DASH SET 2 Snap | UISNAP {snap}").startswith("OK"),
               "this computer may store UISNAP in a slot")
        reply = peer("DASH 2")
        expect(reply.startswith("ERR"), "another machine firing that slot is refused", reply)
        time.sleep(0.5)
        expect(not snap.exists(), "no screenshot was written for another machine")

        # The ordinary things a controller does still work through wrappers.
        for command in ["MASTERVOL 80", "DECK 1 MASTERVOL 80"]:
            reply = peer(command)
            expect(reply.startswith("OK"), f"another machine may still: {command}", reply)

        # Operator lock is additional and opt-in, not an alternative to trust.
        def state():
            return json.loads(local("STATUS JSON"))
        expect(state()["networkOperatorLock"] is False, "lock defaults OFF")
        expect(peer("NAME before-lock").startswith("OK"), "ordinary trusted peer edits still work while off")
        expect(peer("SHOWLOCK ON").startswith("ERR"), "remote cannot enable lock")
        expect(local("DECKADD").startswith("OK"), "second deck")
        expect(local("DECK 1").startswith("OK"), "first deck focused")
        expect(local("DASH SET 5 Edit | DECK 2 NAME blocked").startswith("OK"), "local macro defined")
        expect(peer("SEQ WAIT 1; DECK 2 NAME delayed-edit").startswith("OK"), "peer sequence scheduled before opt-in")
        expect(local("SYNC LEAD ON").startswith("OK"), "local sync leader enabled")
        expect(local("SHOWLOCK ON").startswith("OK"), "local lock activation")
        expect(peer("FOLLOW Backup desk backup").startswith("OK"), "backup registration is not locked out")
        expect(peer("SYNC LEAD OFF").startswith("ERR"), "remote cannot disable leader")
        expect("ON" in peer("SHOWLOCK STATUS"), "authorized peer can read lock state")
        for command in ["NAME blocked", "DECK 2 NAME blocked", "DECK 2 DECK 1 SHOWLOCK OFF",
                        "DASH 5", "SEQ WAIT 0; NAME blocked", "SHOWLOCK OFF", "UNKNOWN_NEW_VERB"]:
            reply = peer(command)
            expect(reply.startswith("ERR"), f"locked peer refused: {command}", reply)
        time.sleep(1.3)
        snapshot = state()
        expect(snapshot["networkOperatorLock"] is True and snapshot["focusedDeck"] == 1,
               "blocked nested command and pre-lock delayed edit did not change focus or unlock", snapshot)
        expect(peer("DECK 1 MASTERVOL 80").startswith("OK"), "transport level still available")
        expect(local("NAME local-edit").startswith("OK"), "desk remains editable")
        expect(local("SHOWLOCK OFF").startswith("OK"), "local recovery")
        expect(peer("NAME after-lock").startswith("OK"), "previous trusted peer rights restored")
        expect(state()["networkOperatorLock"] is False, "status confirms unlocked")
        # F2: loops are an error the app survives.
        reply = local("DASH SET 3 Loop | DASH 3")
        expect(reply.startswith("ERR"), "a slot that fires the dashboard directly is refused", reply)
        expect(local("DASH SET 3 Loop | DECK 1 DASH 3").startswith("OK"),
               "a slot that reaches itself through DECK can be stored (caught when run)")
        reply = local("DASH 3")
        expect(reply.startswith("ERR") and "nested" in reply, "firing that loop returns an error", reply)
        time.sleep(1.0)
        expect(proc.poll() is None, "the app is still running after the loop", proc.poll())
        reply = local("PING")
        expect(reply.startswith("OK"), "and still answers", reply)
        expect(local("DASH SET 4 Ok | DECK 1 MASTERVOL 90").startswith("OK") and local("DASH 4").startswith("OK"),
               "a slot wrapping DECK still works")

        # A locally configured control and the data plane must not become
        # disabled just because text edits from peers are locked.
        def wait_for(predicate, timeout=5):
            deadline = time.monotonic() + timeout
            while time.monotonic() < deadline:
                if predicate():
                    return True
                time.sleep(0.05)
            return predicate()

        def osc_string(value):
            raw = value.encode() + b"\0"
            return raw + b"\0" * ((-len(raw)) % 4)

        def send_osc(value):
            raw = osc_string("/lock/learn") + osc_string(",f") + struct.pack(">f", value)
            with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as udp:
                udp.sendto(raw, (lan, port))

        expect(local("MIDIMAP ADD SHOW src=osc | osc=/lock/learn | read=knob | cmd=MASTERVOL {value} | from=0 | to=200").startswith("OK"),
               "configure mapped OSC from this desk")
        send_osc(0.25)
        expect(wait_for(lambda: state()["masterVolume"] == 50), "authorized remote OSC works by default")
        expect(local("SHOWLOCK ON").startswith("OK"), "lock for learning test")
        expect(local("MIDIMAP LEARN").startswith("OK"), "local operator may arm learn")
        send_osc(0.75)
        time.sleep(0.3)
        expect("waiting" in local("MIDIMAP LEARNED"), "peer OSC may not become the learned mapping")
        for value in (65, 66, 65):
            expect(local(f"MIDIIN CC 21 {value} CH 3").startswith("OK"), "local MIDI sample accepted")
        expect(wait_for(lambda: all(token in local("MIDIMAP LEARNED")
                                    for token in ("src=cc", "num=21", "ch=3"))),
               "local MIDI learning remains available while locked")
        expect(local("MIDIMAP LEARN OFF").startswith("OK") and local("SHOWLOCK OFF").startswith("OK"),
               "return to unlocked state")

        # Real wire-format ArtDMX on the configured fixture port. Channel 5
        # NEXT uses the existing bridge event sink, not remote text privilege.
        art_port = free_port()
        for cmd in ("DECK 1", "PATTERN ADD full-white", "PATTERN ADD checker", "SELECT 1",
                    f"ARTNETPORT {art_port}", "ARTNET ON"):
            expect(local(cmd).startswith("OK"), "prepare hardware fixture: " + cmd)

        def send_dmx(value, sequence):
            packet = (b"Art-Net\0" + struct.pack("<H", 0x5000) + struct.pack(">H", 14) +
                      bytes((sequence, 0, 0, 0)) + struct.pack(">H", 6) +
                      bytes((0, 0, 0, 0, value, 0)))
            with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as udp:
                udp.sendto(packet, ("127.0.0.1", art_port))

        send_dmx(127, 1)
        expect(wait_for(lambda: state()["decks"][0]["selected"] == 2),
               "configured Art-Net NEXT operates by default")
        send_dmx(0, 2)
        time.sleep(0.1)
        expect(local("SELECT 1").startswith("OK") and local("SHOWLOCK ON").startswith("OK"),
               "re-arm hardware test with lock enabled")
        expect(peer("ARTNETEVENT 5 127").startswith("ERR"), "peer text cannot impersonate a hardware command")
        send_dmx(127, 3)
        expect(wait_for(lambda: state()["decks"][0]["selected"] == 2),
               "actual configured Art-Net event still works with text lock on")
        expect(local("ARTNET OFF").startswith("OK") and local("SHOWLOCK OFF").startswith("OK"),
               "stop isolated fixture Art-Net listener")

        # An authorized phone-owned playlist is a configured data source.
        # Keep its socket alive while it sends the list and the desk processes
        # it on the main thread, just as an actual Pocket follower does.
        with socket.create_connection((lan, port), timeout=4) as phone:
            phone.settimeout(4)
            phone.sendall(b"FOLLOW LockFixturePhone pocket fleet\n")
            greeting = b""
            until = time.monotonic() + 5
            while b"OK FOLLOW" not in greeting and time.monotonic() < until and len(greeting) < 65536:
                try:
                    chunk = phone.recv(4096)
                except socket.timeout:
                    break
                if not chunk:
                    break
                greeting += chunk
            expect(b"OK FOLLOW" in greeting, "authorized Pocket socket joins by default")
            expect(local("OUTPUT PHONE LockFixturePhone PLAYS OWN").startswith("OK"),
                   "configure own-list feed locally")
            phone.sendall(b'SYNC LIST BEGIN\nSYNC CUE id=lock-a name="Lock A" kind=pattern dur=1\nSYNC LIST END\n')
            expect(wait_for(lambda: "cues=1" in local("OUTPUT PHONES")),
                   "authorized phone-owned data feed updates by default")
            expect(local("SHOWLOCK ON").startswith("OK"), "lock text edits while feed is connected")
            phone.sendall(b'SYNC LIST BEGIN\nSYNC CUE id=lock-a name="Lock A" kind=pattern dur=1\n'
                          b'SYNC CUE id=lock-b name="Lock B" kind=pattern dur=1\nSYNC LIST END\n')
            expect(wait_for(lambda: "cues=2" in local("OUTPUT PHONES")),
                   "configured phone-owned data feed remains active, as documented")
            expect(local("SHOWLOCK OFF").startswith("OK"), "local recovery after data feed")
            phone.sendall(b"UNFOLLOW\n")
    finally:
        if proc.poll() is None:
            proc.terminate()
            proc.wait(timeout=10)
        log.close()
    print(f"dispatch guard: {failures} failure(s); evidence: {work}")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
