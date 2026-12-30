"""Run against a built Deckboy on an isolated hidden app.

Actual protocol test: default-off, direct-local authorization (including
delayed/wrapped commands), typed transport events, frozen/paged history,
no cue names or free-form text. Physical output/stall acceptance is separate.
"""
import argparse
from pathlib import Path
import tempfile
import time
from check_control_trust import lan_address, session
from example_show_runtime import Runtime, ROOT


def refused(db, command):
    try:
        db.send(command)
    except RuntimeError as error:
        if "ERR" in str(error):
            return
        raise
    raise AssertionError("command unexpectedly accepted: " + command)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", default=str(ROOT / "build/windows/Release/Deckboy.exe"))
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="deckboy-incident-") as temp:
        work = Path(temp)
        show = work / "show.deckboy"
        show.write_text("title\tIncident fixture\nupdate_check\t0\nui_sounds\t0\nallow_remote_network\t1\n",
                        encoding="utf-8")
        with Runtime(args.exe, work / "desk", show) as db:
            status = lambda: db.send("INCIDENT STATUS")
            assert "enabled=no" in status() and "retained=0/" in status()
            db.commands("PATTERN ADD full-white", "RENAME SENSITIVE_FIXTURE_NAME", "SELECT 1", "TAKE", "STOP")
            assert "retained=0/" in status(), "default-off trail collected events"
            db.commands("INCIDENT ON", "INCIDENT MARK", "TAKE", "STOP")
            refused(db, "INCIDENT CLEAR")
            refused(db, "DECK 1 INCIDENT OFF")
            # Delayed top-level dispatch does not inherit the original direct
            # socket capability, even if it is no longer marked as network.
            db.send("SEQ WAIT 0.2; INCIDENT OFF")
            time.sleep(0.5)
            assert "enabled=yes" in status(), "delayed macro controlled recorder"
            lan = lan_address()
            if lan:
                db.send("TRUST " + lan)
                for cmd in ("INCIDENT READ", "INCIDENT OFF", "DECK 1 INCIDENT OFF"):
                    reply = session(lan, db.port, [cmd])
                    assert reply and reply[0].startswith("ERR"), (cmd, reply)
                peer_seq = session(lan, db.port, ["SEQ WAIT 0.2; INCIDENT OFF"])
                assert peer_seq, "peer sequence got no reply"
                time.sleep(0.5)
                assert "enabled=yes" in status(), "peer delayed macro controlled recorder"
            else:
                print("SKIP non-loopback peer cases: no LAN address")
            db.send("INCIDENT OFF")
            frozen = status()
            assert "enabled=no" in frozen
            read = db.send("INCIDENT READ 0 64")
            for kind in ("ENABLED", "MARK", "TAKE_ACCEPTED", "STOP_REQUESTED", "FROZEN"):
                assert kind in read, (kind, read)
            assert "SENSITIVE_FIXTURE_NAME" not in read and "show.deckboy" not in read
            assert "count=2" in db.send("INCIDENT READ 0 2"), "pagination limit not respected"
            refused(db, "INCIDENT READ 0 65")
            refused(db, "INCIDENT MARK")
            db.commands("TAKE", "STOP")
            assert status() == frozen, "frozen status changed"
            db.send("INCIDENT CLEAR")
            assert "retained=0/" in status()
            assert not list((work / "desk" / "state").glob("*incident*")), "unexpected persistent incident file"
            print("incident protocol: default OFF, typed local history, authorization and freeze passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
