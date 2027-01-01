#!/usr/bin/env python3
"""Every add is undoable (James 2026-11-29: "why cant a cue be undone now?").

Undo restores a copy of the show that each edit saves before it changes
anything. Most of the functions that add a cue saved no copy, so UNDO after an
add did nothing. Each case here adds one cue by its remote verb, then UNDO
must take it away again, and REDO must put it back for the first case.

The last case is a watch folder: an edit, then a file arrives. The arrival is
its own undo step, so UNDO takes away the file and keeps the edit. Removing
a different playlist must not make that same arrival reappear.

    py -3 tools/check_undo_add.py [--exe build/windows/Release/Deckboy.exe]
"""
import argparse
import os
import struct
import subprocess
import sys
import tempfile
import time
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import deckboy_testroot  # noqa: E402
from check_loop_seam import send  # noqa: E402

# One verb for each add function the remote reaches.
ADDS = [
    "PATTERN ADD full-blue",
    "MEMO hello",
    "SEPARATOR Act 2",
    "WAIT 3",
    "TEXTCUE NEW",
    "LOWERTHIRD",
    "ADDTIMER 10",
    "TONECUE",
    "CHIP ADD NES",
    "SYNTH ADD",
    "MIC ADD TEST",
    "STREAM ADD srt://127.0.0.1:9",
    "DMXCUE NEW",
    "FADE NEW",
    "MIDICUE NEW",
    "NETCUE NEW",
    "SCRIPTCUE NEW",
    "TARGET NEW",
    "TCCUE NEW",
    "VOICE SAY hello",
]

failures = 0


def check(ok, name, detail=""):
    global failures
    print("  %-66s %s" % (name, "ok" if ok else "FAIL  %s" % (detail,)), flush=True)
    if not ok:
        failures += 1


def count_cues(port):
    # Bare DROPTEST: every playlist's cues, without moving the selection.
    reply = send(port, "DROPTEST")
    for part in reply.split():
        if part.startswith("cues="):
            return int(part[5:])
    raise RuntimeError("DROPTEST gave no cues=: " + reply)


def watch_scans(port):
    reply = send(port, "WATCH")
    for part in reply.split():
        if part.startswith("scans="):
            return int(part[6:])
    raise RuntimeError("WATCH gave no scans=: " + reply)


def wait_watch_scans(port, want, seconds):
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        if watch_scans(port) >= want:
            return True
        time.sleep(0.25)
    return watch_scans(port) >= want


def write_png(path, w=64, h=36):
    raw = b"".join(b"\x00" + bytes((200, 40, 40)) * w for _ in range(h))
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF)
    with open(path + ".part", "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) +
                chunk(b"IDAT", zlib.compress(raw)) + chunk(b"IEND", b""))
    os.replace(path + ".part", path)


def wait_for(port, want, seconds):
    end = time.time() + seconds
    while time.time() < end:
        n = count_cues(port)
        if n == want:
            return n
        time.sleep(0.25)
    return count_cues(port)


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--exe", default=os.path.join(HERE, "..", "build", "windows", "Release", "Deckboy.exe"))
    ap.add_argument("--port", type=int, default=5693)
    args = ap.parse_args()
    exe = os.path.abspath(args.exe)
    print("check: every add is undoable\n")

    root = tempfile.mkdtemp(prefix="deckboy-undoadd-")
    os.makedirs(os.path.join(root, "data"), exist_ok=True)
    deckboy_testroot.populate(root)
    show = os.path.join(root, "undo.deckboy")
    with open(show, "w", encoding="utf-8") as f:
        f.write("title\tUndo\nupdate_check\t0\n")
    port = args.port
    env = dict(os.environ, DECKBOY_ROOT=root, DECKBOY_COMPANION_PORT=str(port), DECKBOY_HIDE_WINDOWS="1",
               DECKBOY_SURF_MOON_AGE="14.77")
    log = open(os.path.join(root, "log.txt"), "w")
    proc = subprocess.Popen([exe, show], env=env, cwd=os.path.dirname(exe), stdout=log, stderr=subprocess.STDOUT)
    try:
        for _ in range(120):
            try:
                send(port, "HELP", timeout=1.0)
                break
            except OSError:
                time.sleep(0.5)
        time.sleep(1.5)
        send(port, "MASTERVOL 0")
        send(port, "PATTERN ADD full-red")
        time.sleep(0.3)

        for n, verb in enumerate(ADDS):
            before = count_cues(port)
            reply = send(port, verb)
            time.sleep(0.3)
            after = count_cues(port)
            if not reply.startswith("OK") or after != before + 1:
                check(False, verb + ": adds a cue", (reply, before, after))
                continue
            send(port, "UNDO")
            undone = wait_for(port, before, 2.0)
            check(undone == before, "%-30s UNDO takes it away" % verb, (before, after, undone))
            if n == 0:
                send(port, "REDO")
                redone = wait_for(port, after, 2.0)
                check(redone == after, "%-30s REDO puts it back" % verb, (after, redone))
                send(port, "UNDO")
                wait_for(port, before, 2.0)

        # Files dropped on the list: one undo step for the whole drop.
        pics = [os.path.join(root, "drop%d.png" % i) for i in range(3)]
        for pic in pics:
            write_png(pic)
        listfile = os.path.join(root, "drop.txt")
        with open(listfile, "w", encoding="utf-8") as f:
            f.write("\n".join(pics) + "\n")
        before = count_cues(port)
        reply = send(port, "DROPTEST " + listfile)
        dropped = wait_for(port, before + 3, 15.0)
        check(dropped == before + 3, "DROPTEST: three files dropped", (reply, before, dropped))
        send(port, "UNDO")
        check(wait_for(port, before, 3.0) == before, "UNDO takes the whole drop away", count_cues(port))

        # A watch folder: an edit, then a file arrives. UNDO takes the file only.
        folder = os.path.join(root, "watch")
        os.makedirs(folder)
        reply = send(port, "WATCH 1 " + folder)
        check(reply.startswith("OK"), "WATCH 1 <folder>", reply)
        time.sleep(1.0)
        base = count_cues(port)
        send(port, "MEMO my edit")
        time.sleep(0.3)
        edited = count_cues(port)
        write_png(os.path.join(folder, "arrived.png"))
        arrived = wait_for(port, edited + 1, 15.0)
        check(arrived == edited + 1, "the file arrives as a cue", (base, edited, arrived))
        send(port, "UNDO")
        after_undo = wait_for(port, edited, 2.0)
        check(after_undo == edited, "UNDO takes the arrival away and keeps the edit", (edited, after_undo))
        send(port, "UNDO")
        check(wait_for(port, base, 2.0) == base, "UNDO again takes the edit away", count_cues(port))
        send(port, "WATCH 1 OFF")

        # The watcher belongs to a playlist, not its position. Give deck 2
        # a folder, undo its arrival (the path is still on disk), then
        # remove deck 1. Moving deck 2 into slot 1 used to throw away its
        # seen set; the file was re-imported behind the operator's back.
        reply = send(port, "DECKADD")
        check(reply.startswith("OK"), "add another playlist", reply)
        base = count_cues(port)
        reply = send(port, "WATCH 2 " + folder)
        check(reply.startswith("OK"), "watch from playlist 2", reply)
        check(wait_for(port, base + 1, 15.0) == base + 1,
              "the existing file arrives on playlist 2", count_cues(port))
        send(port, "UNDO")
        check(wait_for(port, base, 2.0) == base,
              "undo the arrival on playlist 2", count_cues(port))
        reply = send(port, "DECKREMOVE 1")
        check(reply.startswith("OK"), "remove only playlist 1", reply)
        # Count completed scans instead of hoping a busy runner got two.
        want = watch_scans(port) + 2
        check(wait_watch_scans(port, want, 15.0), "the moved watcher completes two scans")
        check(count_cues(port) == 0, "moved playlist does not re-import its undone arrival", count_cues(port))
        write_png(os.path.join(folder, "new-after-move.png"))
        check(wait_for(port, 1, 15.0) == 1,
              "moved playlist still takes genuinely new files", count_cues(port))
    finally:
        proc.terminate()
        try:
            proc.wait(timeout=15)
        except subprocess.TimeoutExpired:
            proc.kill()
        log.close()

    print()
    if failures:
        print("undo add: %d FAILED (run folder kept: %s)" % (failures, root))
        return 1
    print("undo add: all cases pass")
    return 0


if __name__ == "__main__":
    sys.exit(main())
