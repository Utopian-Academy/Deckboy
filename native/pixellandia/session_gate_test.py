#!/usr/bin/env python3
"""Process-level session exclusion with a private temporary lock, no app/SDL."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile

def main():
    exe = Path(sys.argv[1]).resolve()
    with tempfile.TemporaryDirectory(prefix="pixellandia-gate-") as folder:
        path = Path(folder) / "only-this-test.lock"
        active = []
        def start(mode):
            proc = subprocess.Popen([str(exe), mode, str(path)],
                stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
            active.append(proc)
            return proc
        def holder(mode):
            proc = start(mode)
            assert proc.stdout.readline().strip() == "READY"
            return proc
        def blocked(mode):
            proc = start(mode)
            assert proc.stdout.readline().strip() == "BUSY"
            assert proc.wait(timeout=3) == 2
        def close(proc):
            proc.stdin.close()
            assert proc.wait(timeout=3) == 0
        try:
            a = holder("desk")
            b = holder("desk")  # legitimate multi-instance remains shared
            blocked("game")
            close(a)
            blocked("game")
            close(b)
            game = holder("game")
            blocked("desk")
            blocked("game")
            game.kill()  # process death releases ownership without stale lock removal
            game.wait(timeout=3)
            close(holder("desk"))
            close(holder("game"))
            assert path.is_file()
            # A stale regular file (even arbitrary bytes from a prior version)
            # does not constitute ownership. The gate is kernel state only.
            path.write_bytes(b"stale prior gate bytes")
            close(holder("game"))
            assert path.read_bytes() == b"stale prior gate bytes"
            # Race several contenders before reading any result: exactly one
            # exclusive winner, or multiple shared Desk winners; never both.
            for attempt in range(12):
                contenders = [(m, start(m)) for m in ("desk", "game", "desk", "game")]
                winners = []
                for mode, proc in contenders:
                    response = proc.stdout.readline().strip()
                    if response == "READY":
                        winners.append((mode, proc))
                    else:
                        assert response == "BUSY", response
                        assert proc.wait(timeout=3) == 2
                assert winners
                assert len(winners) == 1 or all(m == "desk" for m, _ in winners)
                for _, proc in winners:
                    close(proc)
            # Directory misuse must refuse without replacing it. Test-only path.
            path.unlink()
            path.mkdir()
            error = start("game")
            assert error.stdout.readline().strip() == "ERROR"
            assert error.wait(timeout=3) == 3 and path.is_dir()
            path.rmdir()
            # Hard-linked files are not eligible gate identities.
            target = Path(folder)/"ordinary-file"
            target.write_bytes(b"keep")
            try:
                os.link(target, path)
            except OSError:
                print("SKIP hardlink (filesystem does not support fixture)")
            else:
                error = start("game")
                assert error.stdout.readline().strip() == "ERROR"
                assert error.wait(timeout=3) == 3
                assert target.read_bytes() == b"keep"
                path.unlink()
            if os.name == "nt":
                # Windows denies deleting the lock file while held (no
                # FILE_SHARE_DELETE): an accidental cleanup cannot split it.
                gate = holder("game")
                try:
                    path.unlink()
                except OSError:
                    pass
                else:
                    raise AssertionError("Windows live lock unexpectedly deleted")
                close(gate)
            else:
                path.touch(mode=0o600)
            if os.name != "nt":
                path.unlink()  # no live process, fixture only
                target = Path(folder)/"do-not-modify"
                target.write_text("preserved")
                path.symlink_to(target)
                error = start("game")
                assert error.stdout.readline().strip() == "ERROR"
                assert error.wait(timeout=3) == 3
                assert target.read_text()=="preserved"
                path.unlink()
                # FIFO should fail promptly instead of hanging open().
                os.mkfifo(path, 0o600)
                error = start("game")
                assert error.stdout.readline().strip() == "ERROR"
                assert error.wait(timeout=3) == 3
                path.unlink()
                path.touch(mode=0o600)
                path.chmod(0o666)
                error = start("game")
                assert error.stdout.readline().strip() == "ERROR"
                assert error.wait(timeout=3) == 3
            print("PASS process-level shared Desk/exclusive Game, multi-instance, close/crash recovery, private lock path, 12 simultaneous races, stale contents, invalid file types")
        finally:
            for proc in active:
                if proc.poll() is None:
                    proc.kill()
                    proc.wait(timeout=3)
                if proc.stdin and not proc.stdin.closed: proc.stdin.close()
                if proc.stdout: proc.stdout.close()
if __name__=="__main__":
    main()
