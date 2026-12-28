#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Pocket as a backup: it carries the show, stays dark in step, and takes over.

A desk leads three clips; a desktop Pocket follows it as a BACKUP, each in a
folder of its own. The check walks what a backup has to do on a show:

- it fetches the desk's playlists (the playlists alone: none of the desk's
  settings or passphrases reach the phone) and a copy of every clip into its own media
  folder, and opens that copy as its show;
- it plays the desk's cue in step with its output dark and its sound at 0;
- an edit on the desk reaches it as a new copy;
- DRILL lifts the dark at once, RE-ARM puts it back and it follows again;
- a desk that stops leading on purpose (SYNC LEAD OFF) is not taken over;
- a desk that freezes is taken over after the phone's TAKE OVER AFTER
  (1 s), and RE-ARM puts it back once the desk answers again;
- a desk that dies (killed, no goodbye) is taken over at once, on the same
  cue and still playing, and GO then runs the phone's copy;
- it cannot be switched back to PLAY ALONG while live; stopped, PLAY ALONG
  brings back the show that was open before.

    GALLIUM_DRIVER=softpipe xvfb-run -a python3 tools/check_pocket_backup.py --exe build/linux/Deckboy --pocket build/linux/deckboy-pocket
"""
import argparse
import hashlib
import os
import re
import signal
import socket
import subprocess
import struct
import sys
import tempfile
import threading
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
from example_show_runtime import Runtime  # noqa: E402
from pocket_backup_test_platform import cue_links, own_links, frozen_process, kill_process  # noqa: E402

fails = []


def note(name, ok, info=""):
    print("  %-64s %s" % (name, "ok" if ok else "FAIL  " + str(info)), flush=True)
    if not ok:
        fails.append(name)


def clips(folder):
    out = []
    for i, colour in enumerate(("red", "lime", "blue")):
        # Two different clips deliberately have the same basename.
        path = folder / colour / ("red.mp4" if colour == "blue" else f"{colour}.mp4")
        path.parent.mkdir(exist_ok=True)
        subprocess.run(["ffmpeg", "-y", "-v", "error", "-f", "lavfi", "-i", f"color=c={colour}:s=320x180:r=25:d=90",
                        "-f", "lavfi", "-i", f"sine=f={440 * (i + 1)}:r=48000:d=90", "-c:v", "libx264",
                        "-pix_fmt", "yuv420p", "-c:a", "aac", "-shortest", str(path)], check=True)
        if i == 0:
            # A valid, unused MP4 free atom makes this file larger than a
            # TCP send buffer without adding minutes of encoded content.
            with path.open("ab") as f:
                size = 16 * 1024 * 1024
                f.write(struct.pack(">I4s", size, b"free"))
                f.truncate(f.tell() + size - 8)
        out.append(path)
    return out


def ask(port, text, timeout=5.0):
    with socket.create_connection(("127.0.0.1", port), timeout) as s:
        s.sendall((text + "\n").encode())
        data = b""
        s.settimeout(timeout)
        while b"\n" not in data:
            part = s.recv(65536)
            if not part:
                break
            data += part
        s.settimeout(0.15)
        try:
            while True:
                part = s.recv(65536)
                if not part:
                    break
                data += part
        except socket.timeout:
            pass
    return data.decode(errors="replace")


def stalled_media_requests(port, cue_id):
    """Keep three real file transfers blocked without blocking the desk."""
    peers = []
    try:
        for _ in range(3):
            peer = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
            peers.append(peer)
            peer.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 4096)
            peer.settimeout(5)
            peer.connect(("127.0.0.1", port))
            peer.sendall(f"SYNC MEDIA {cue_id}\n".encode())
            head = bytearray()
            while not head.endswith(b"\n") and len(head) < 1024:
                byte = peer.recv(1)
                if not byte:
                    break
                head.extend(byte)
            if not head.startswith(b"OK MEDIA "):
                raise RuntimeError(f"transfer did not start: {head!r}")
        note("a fourth media request is refused without blocking",
             "three phones are already fetching" in ask(port, f"SYNC MEDIA {cue_id}"))
        note("desk still answers remote control during blocked transfers", ask(port, "PING").startswith("OK"))
    finally:
        for peer in peers:
            peer.close()


def fields(line):
    out = {}
    for k, v in re.findall(r'(\w+)=("[^"]*"|\S+)', line):
        out[k] = v.strip('"')
    return out


class Pocket:
    def __init__(self, exe, home, port):
        self.port = port
        env = dict(os.environ, DECKBOY_POCKET_HOME=str(home), DECKBOY_POCKET_PORT=str(port),
                   DECKBOY_POCKET_WINDOW="480x1040", SDL_AUDIO_DRIVER="dummy", SDL_AUDIODRIVER="dummy",
                   DECKBOY_POCKET_LANGUAGE="en", DECKBOY_POCKET_RASTER="640x360")
        self.log = open(Path(home) / "pocket.log", "w")
        command = [str(exe)]
        if os.environ.get("POCKET_GDB"):
            command = ["gdb", "-batch", "-ex", "handle SIGILL nostop noprint pass", "-ex", "handle SIGPIPE nostop noprint pass", "-ex", "run", "-ex", "thread apply all bt 12", str(exe)]
        self.proc = subprocess.Popen(command, env=env, cwd=str(ROOT), stdout=self.log, stderr=self.log)
        for _ in range(120):
            try:
                ask(port, "PING", 1.0)
                return
            except OSError:
                time.sleep(0.25)
        raise RuntimeError("Pocket did not answer")

    def send(self, text):
        return ask(self.port, text).strip()

    # Every STATUS read checks the label against the real offset: the phone
    # says IN STEP only within two frames of the desk, and otherwise says how
    # many frames off it is.
    samples = 0
    wrong = []

    def audit(self, sync):
        if sync.get("role") != "backup" or sync.get("backup") != "dark":
            return
        headline = sync.get("headline", "")
        drift = abs(float(sync.get("drift_frames", "0")))
        Pocket.samples += 1
        if "IN STEP" in headline and (drift > 2.0 or sync.get("instep") != "1"):
            Pocket.wrong.append((headline, drift))
        if sync.get("instep") == "0" and sync.get("armed") == "1" and not sync.get("missing") \
                and "FRAMES OFF" not in headline and "LOST" not in headline and "CARRYING" not in headline \
                and "FETCHING" not in headline:
            Pocket.wrong.append((headline, drift))

    def status(self):
        out = {}
        for line in self.send("STATUS").splitlines():
            head = line.split(" ", 1)[0]
            if head == "DECK":
                out["deck"] = fields(line)
            elif head == "OUTPUT":
                out["output"] = fields(line)
            elif head == "SYNC":
                out["sync"] = fields(line)
                self.audit(out["sync"])
            elif head == "SHOW":
                out["show"] = fields(line)
        return out

    def wait(self, predicate, seconds):
        deadline = time.monotonic() + seconds
        while True:
            st = self.status()
            if predicate(st) or time.monotonic() > deadline:
                return st
            time.sleep(0.1)

    def close(self):
        if self.proc.poll() is not None:
            print("  (Pocket had exited with code %s)" % self.proc.returncode)
        if self.proc.poll() is None:
            self.proc.terminate()
            try:
                self.proc.wait(10)
            except subprocess.TimeoutExpired:
                self.proc.kill()
        self.log.close()


def rearm(pocket, seconds=10):
    """RE-ARM is taken only while the desk leads: on a loaded runner the phone
    can read it as quiet for a moment, so ask again until it is taken."""
    deadline = time.monotonic() + seconds
    while True:
        reply = pocket.send("SYNC REARM")
        if reply.startswith("OK") or time.monotonic() > deadline:
            return reply
        time.sleep(0.3)


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--exe", default=str(ROOT / "build/linux/Deckboy"))
    ap.add_argument("--pocket", default=str(ROOT / "build/linux/deckboy-pocket"))
    ap.add_argument("--pocket-port", type=int, default=5847)
    args = ap.parse_args()
    work = Path(tempfile.mkdtemp(prefix="deckboy-pocket-backup-"))
    show = work / "show.deckboy"
    # The web monitor's PIN stands for the desk's settings: it must not reach the phone.
    show.write_text("update_check\t0\nui_sounds\t0\nui_scale\t1.0\nweb_monitor_pin\t9731\n", encoding="utf8")
    media = clips(work)
    extra = tuple(x for p in media for x in ("--import", str(p)))
    print("check: Pocket as a backup\n")
    home = work / "pocket"
    home.mkdir()
    pocket = None
    offline = []
    db = Runtime(Path(args.exe).resolve(), work / "run", show, extra)
    db.__enter__()
    try:
        deadline = time.monotonic() + 20
        while True:
            try:
                db.send("SELECT 3")
                db.send("RENAME blue")
                break
            except RuntimeError:
                if time.monotonic() > deadline:
                    raise
                time.sleep(0.3)
        db.send("SYNC LEAD ON")
        pocket = Pocket(Path(args.pocket).resolve(), home, args.pocket_port)
        # A list of its own first: it must come back when the phone stops being a backup.
        pocket.send("SHOW TOUR")
        own = re.findall(r'CUE \d+ kind=\S+ end=\S+ name="([^"]*)"', pocket.send("STATUS"))
        # A slow runner can stall the desk for a second; a frozen desk is tested below.
        pocket.send("SYNC TAKEOVER 4000")
        reply = pocket.send(f"SYNC FOLLOW 127.0.0.1:{db.port} BACKUP")
        note("SYNC FOLLOW <desk> BACKUP", reply.startswith("OK"), reply)

        st = pocket.wait(lambda s: s["sync"].get("carry") == "3/3" and s["sync"].get("show", "-") != "-", 60)
        note("it carries the whole show: 3 of 3 files", st["sync"].get("carry") == "3/3", st["sync"])
        carried = sorted((home / "media" / "carried").rglob("*.mp4"))
        note("each clip is copied into the phone's own folder",
             sorted(p.name for p in carried) == ["lime.mp4", "red.mp4", "red.mp4"], carried)
        digest = lambda p: hashlib.sha256(p.read_bytes()).hexdigest()
        note("same-named clips remain distinct and match the desk bytes",
             sorted(digest(p) for p in carried) == sorted(digest(p) for p in media))
        note("the copy is the phone's show", "Backup of" in st["show"].get("file", ""), st["show"])
        text = Path(st["show"]["file"]).read_text(errors="replace")
        named_backup = Path(st["show"]["file"])
        owned = own_links(text, home / "media" / "carried", media, ["red", "lime", "blue"])
        # Preserve the original POSIX literal check as well; Windows has
        # serialized escaped backslashes and native case/separator semantics.
        note("the copy names the phone's files, not the desk's",
             owned and (os.name == "nt" or
                        (str(home / "media" / "carried") in text and all(str(p) not in text for p in media))))
        linked = dict(cue_links(text))
        note("the saved cue links point to their own exact media",
             all(name in linked and linked[name].is_file() and digest(linked[name]) == digest(original)
                 for name, original in zip(("red", "lime", "blue"), media)), linked)
        sent = [p.read_text(errors="replace") for p in (work / "run" / "state" / "carried").glob("*.deckboy")]
        note("the copy holds the playlists alone (no desk settings or passphrases)",
             sent and all("9731" not in t and "deck\t" in t for t in sent) and "9731" not in text, len(sent))
        red_ids = [parts[19] for line in (sent[0] if sent else "").splitlines()
                   if line.startswith("cue\t") and len(parts := line.split("\t")) > 19 and parts[3] == "red"]
        note("the desk published the first cue for media fetch", bool(red_ids))
        if red_ids:
            stalled_media_requests(db.port, red_ids[0])
        note("output dark and sound at 0 before anything plays",
             st["output"].get("dark") == "on" and st["output"].get("sound") == "0", st["output"])
        deadline = time.monotonic() + 5
        while True:   # the phone reports once a second
            phones = db.send("OUTPUT PHONES")
            if "BACKUP, dark" in phones or time.monotonic() > deadline:
                break
            time.sleep(0.25)
        note("the desk lists it as a backup that carries the show", "role=backup" in phones and "BACKUP, dark" in phones, phones)

        db.send("TAKE 2")
        st = pocket.wait(lambda s: s["sync"].get("armed") == "1" and s["deck"].get("cue") == "lime"
                         and abs(float(s["sync"].get("drift_frames", 99))) <= 2, 20)
        note("it plays the desk's cue in step, armed",
             st["deck"].get("cue") == "lime" and st["sync"].get("armed") == "1", (st["deck"].get("cue"), st["sync"].get("drift_frames")))
        note("still dark and silent while the desk leads",
             st["output"].get("dark") == "on" and st["output"].get("sound") == "0", (st["output"], st["sync"]))

        # An edit on the desk reaches the phone as a new copy.
        rev = st["sync"].get("show")
        time.sleep(1.5)
        held = pocket.status()["deck"].get("pos", "")
        db.send("RENAME Lime opener")        # the selected cue: the one on air
        st = pocket.wait(lambda s: s["sync"].get("show") not in ("-", rev), 15)
        note("an edit on the desk sends a new copy", st["sync"].get("show") not in ("-", rev), st["sync"].get("show"))
        note("and the cue on air plays on through it, not reloaded",
             st["deck"].get("status") == "Playing" and st["deck"].get("pos", "") >= held and held >= "00:00:01",
             (st["deck"].get("status"), held, st["deck"].get("pos")))
        names = re.findall(r'CUE \d+ kind=\S+ end=\S+ name="([^"]*)"', pocket.send("STATUS"))
        note("the new copy has the edit", names == ["red", "Lime opener", "blue"], names)
        # Preserve the exact on-disk revision *at the edit*, before STOP or
        # another save can repair it from the running in-memory local list.
        persisted_at_edit = named_backup.with_name("qualification-persisted-at-edit.deckboy")
        persisted_at_edit.write_bytes(named_backup.read_bytes())
        edited_text = persisted_at_edit.read_text(errors="replace")
        edited_links = cue_links(edited_text)
        note("edited named backup holds ONLY copied local files and the edit",
             own_links(edited_text, home / "media" / "carried", media, names)
             and all(digest(local) == digest(original) for (_, local), original in zip(edited_links, media)),
             edited_links)
        rollback = Path(str(named_backup) + ".bak")
        rollback_at_edit = named_backup.with_name("qualification-rollback-at-edit.deckboy")
        if rollback.is_file():
            rollback_at_edit.write_bytes(rollback.read_bytes())
        rollback_text = rollback_at_edit.read_text(errors="replace") if rollback_at_edit.is_file() else ""
        rollback_links = cue_links(rollback_text)
        note("named backup rollback exists and has ONLY copied local files",
             rollback.is_file() and
             (own_links(rollback_text, home / "media" / "carried", media)
              and all(digest(local) == digest(original) for (_, local), original in zip(rollback_links, media))),
             rollback_links)
        st = pocket.wait(lambda s: s["deck"].get("cue") == "Lime opener" and s["sync"].get("armed") == "1", 10)
        note("and the phone is back on the desk's cue, armed", st["deck"].get("cue") == "Lime opener" and st["sync"].get("armed") == "1",
             (st["deck"].get("cue"), st["sync"].get("armed")))

        # DRILL and RE-ARM.
        reply = pocket.send("SYNC DRILL")
        st = pocket.status()
        note("DRILL: live at once, picture and sound up",
             reply.startswith("OK") and st["sync"].get("backup") == "drill" and st["output"].get("dark") == "off"
             and st["output"].get("sound") != "0", (reply, st["sync"].get("backup"), st["output"]))
        reply = rearm(pocket)
        st = pocket.wait(lambda s: s["sync"].get("armed") == "1" and s["deck"].get("cue") == "Lime opener", 10)
        note("RE-ARM: dark again and back in step",
             reply.startswith("OK") and st["output"].get("dark") == "on" and st["sync"].get("armed") == "1", (reply, st["sync"]))

        # A deliberate stop on the desk is not taken over.
        db.send("SYNC LEAD OFF")
        time.sleep(3)
        st = pocket.status()
        note("SYNC LEAD OFF on the desk: no takeover", st["sync"].get("backup") == "dark" and st["output"].get("dark") == "on",
             st["sync"])
        db.send("SYNC LEAD ON")
        st = pocket.wait(lambda s: s["sync"].get("armed") == "1", 15)
        note("leading again: armed again", st["sync"].get("armed") == "1", st["sync"])

        # The desk freezes: the connection stays open and goes quiet.
        pocket.send("SYNC TAKEOVER 1000")
        with frozen_process(db.proc):
            frozen = time.monotonic()
            st = pocket.wait(lambda s: s["sync"].get("backup") == "live", 6)
            took = time.monotonic() - frozen
            # Measured from here, a takeover also waits for the phone's next
            # frame and the next STATUS: on a phone that is a few ms, on a CPU
            # renderer in a test runner much more, so allow four of its frames.
            frame = 1.0 / max(1.0, float(st["deck"].get("fps", "60")))
            # The silence the phone saw (the desk may already have been quiet a
            # moment before it froze): at least its 1 s, and the takeover no
            # later than that plus four of its frames.
            heard = re.search(r"silent for ([\d.]+) s", st["sync"].get("why", ""))
            quiet = float(heard.group(1)) if heard else 0.0
            note("the desk frozen: the phone takes over after its 1 s of silence",
                 st["sync"].get("backup") == "live" and 1.0 <= quiet <= 1.05 + 4 * frame and took <= 1.3 + 4 * frame,
                 "%.2f s after the freeze, frames of %.0f ms: %s" % (took, frame * 1000, st["sync"].get("why")))
        st = pocket.wait(lambda s: s["sync"].get("follow") == "following", 15)
        reply = rearm(pocket)
        st = pocket.wait(lambda s: s["sync"].get("armed") == "1", 15)
        note("the desk back: RE-ARM, and armed again", reply.startswith("OK") and st["sync"].get("armed") == "1", (reply, st["sync"]))
        pocket.send("SYNC TAKEOVER 4000")

        # The desk dies on a cue just taken: no goodbye, the connection drops.
        rev = pocket.status()["sync"].get("show")
        db.send("TAKE 1")
        st = pocket.wait(lambda s: s["deck"].get("cue") == "red" and s["sync"].get("armed") == "1"
                         and abs(float(s["sync"].get("drift_frames", 99))) <= 2, 15)
        note("it follows the desk's next take, in step", st["deck"].get("cue") == "red" and st["sync"].get("armed") == "1",
             (st["deck"], st["sync"]))
        time.sleep(2.0)
        note("a take on the desk sends no new copy of the show", pocket.status()["sync"].get("show") == rev, rev)
        time.sleep(1.0)
        before = pocket.status()["deck"]
        # The system takes a while to clear away a killed desk (0.3 s on one
        # machine) and closes its connections only then. The phone cannot know
        # before that, so a connection of this check's own says when it was.
        watch = socket.create_connection(("127.0.0.1", db.port), 5)
        gone = []

        def until_closed():
            try:
                while watch.recv(4096):
                    pass
            except OSError:
                pass
            gone.append(time.monotonic())

        watcher = threading.Thread(target=until_closed)
        watcher.start()
        # And the phone's own log says when it took over: a STATUS answer takes
        # up to 0.2 s here, and two of them used up the whole limit.
        phone_log = Path(pocket.log.name)
        said = phone_log.stat().st_size
        kill_process(db.proc)
        killed = time.monotonic()
        while time.monotonic() - killed < 5:
            with open(phone_log, "rb") as f:
                f.seek(said)
                if b"BACKUP TOOK OVER" in f.read():
                    break
            time.sleep(0.005)
        seen = time.monotonic()
        st = pocket.status()
        watcher.join(5)
        watch.close()
        took = seen - (gone[0] if gone else killed)
        frame = 1.0 / max(1.0, float(st["deck"].get("fps", "60")))
        note("the desk killed: the phone takes over at once", st["sync"].get("backup") == "live" and took <= 0.3 + 4 * frame,
             "%.2f s after the connection closed, %.2f s after the kill, frames of %.0f ms: %s"
             % (took, seen - killed, frame * 1000, st["sync"].get("why")))
        note("picture and sound up", st["output"].get("dark") == "off" and st["output"].get("sound") == "80", st["output"])
        note("on the same cue, still playing", st["deck"].get("cue") == before.get("cue") and st["deck"].get("status") == "Playing",
             (before.get("cue"), st["deck"].get("cue"), st["deck"].get("status")))
        time.sleep(1.2)
        later = pocket.status()["deck"]
        note("and it runs on by itself", later.get("pos", "") > st["deck"].get("pos", ""), (st["deck"].get("pos"), later.get("pos")))
        # Only the synthetic Desk media in this fixture become unavailable.
        # The Desk is dead; this cannot affect another process or user file.
        db.proc.wait(10)
        for source in media:
            assert source.resolve().is_relative_to(work.resolve())
            hidden = source.with_suffix(source.suffix + ".fixture-offline")
            assert not hidden.exists()
            source.rename(hidden)
            offline.append((source, hidden))
        note("all original Desk media are inaccessible", all(not p.exists() for p in media))
        reply = pocket.send("GO")
        st = pocket.wait(lambda s: s["deck"].get("cue") == "Lime opener", 5)
        note("GO runs the phone's copy: the next cue", reply.startswith("OK") and st["deck"].get("cue") == "Lime opener",
             (reply, st["deck"].get("cue")))
        reply = pocket.send("SYNC REARM")
        note("RE-ARM is refused while the desk is gone", reply.startswith("ERR") and pocket.status()["sync"].get("backup") == "live", reply)
        reply = pocket.send(f"SYNC FOLLOW 127.0.0.1:{db.port} OUTPUT")
        note("PLAY ALONG is refused while live", reply.startswith("ERR"), reply)

        note("the label says IN STEP only within two frames, else how far off",
             Pocket.samples > 20 and not Pocket.wrong, "%d reads, wrong: %s" % (Pocket.samples, Pocket.wrong[:3]))

        pocket.send("SYNC STOP")
        reply = pocket.send(f"SYNC FOLLOW 127.0.0.1:{db.port} OUTPUT")
        pocket.send("SYNC STOP")
        st = pocket.status()
        back = re.findall(r'CUE \d+ kind=\S+ end=\S+ name="([^"]*)"', pocket.send("STATUS"))
        note("stopped and set to PLAY ALONG: the list from before comes back", back == own and len(own) > 3, (own[:3], back[:3]))
        note("and its output is its own again", st["output"].get("dark") == "off", st["output"])

        # Reopen byte-exact persisted named-show contents captured at the
        # edit, not a later save of the working list after STOP. Same folder
        # retains the original path resolution base.
        reply = pocket.send(f"SHOW OPEN {persisted_at_edit}")
        st = pocket.status()
        reopened = re.findall(r'CUE \d+ kind=\S+ end=\S+ name="([^"]*)"', pocket.send("STATUS"))
        note("persisted backup reopens with edit while original media are gone",
             reply.startswith("OK") and Path(st["show"]["file"]) == persisted_at_edit and
             reopened == ["red", "Lime opener", "blue"], (reply, reopened))
        reply = pocket.send("TAKE 1")
        st = pocket.wait(lambda s: s["deck"].get("cue") == "red" and
                         s["deck"].get("status") == "Playing", 10)
        time.sleep(1.2)
        later = pocket.status()["deck"]
        note("reopened named backup plays actual copied video without Desk files",
             reply.startswith("OK") and later.get("cue") == "red" and
             later.get("status") == "Playing" and later.get("pos", "") > st["deck"].get("pos", ""),
             (reply, st["deck"], later))
        # Transport time alone can advance on a missing or stale picture.
        # The full-screen Pocket renderer must show the actual red video.
        note("full-screen output selected for real copied-video picture",
             pocket.send("VIEW FULL").startswith("OK"))
        time.sleep(3.7)  # normal ghost UI has faded; this is not a release timing gate
        snap = home / "state" / "qualification-reopened-red.bmp"
        reply = pocket.send("SNAP qualification-reopened-red.bmp")
        deadline = time.monotonic() + 5
        while not snap.is_file() and time.monotonic() < deadline:
            time.sleep(.1)
        red = False
        pixels = []
        if snap.is_file():
            data = snap.read_bytes()
            if data[:2] == b"BM" and len(data) >= 54:
                offset, = struct.unpack_from("<I", data, 10)
                width, height = struct.unpack_from("<ii", data, 18)
                bits, = struct.unpack_from("<H", data, 28)
                if width > 16 and abs(height) > 16 and bits in (24, 32):
                    stride = ((width * bits + 31) // 32) * 4
                    for y in range(abs(height)//2-5, abs(height)//2+6):
                        for x in range(width//2-5, width//2+6):
                            i = offset + y*stride + x*(bits//8)
                            if i+3 <= len(data):
                                pixels.append(tuple(data[i:i+3][::-1]))
                    red = len(pixels) == 121 and all(r >= 200 and g <= 40 and b <= 40
                                                     for r, g, b in pixels)
        note("actual reopened persisted clone renders red copied-video pixels",
             reply.startswith("OK") and red, (reply, pixels[:5]))
        pocket.send("VIEW HOME")
    finally:
        for source, hidden in reversed(offline):
            if hidden.exists():
                hidden.rename(source)
        if pocket:
            pocket.close()
        try:
            db.__exit__(None, None, None)
        except Exception:
            pass
    print("\n" + ("all passed" if not fails else "%d failed: %s" % (len(fails), ", ".join(fails))))
    if fails:
        print("work folder kept:", work)
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
