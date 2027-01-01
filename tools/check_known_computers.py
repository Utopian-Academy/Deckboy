#!/usr/bin/env python3
"""Deckboy asks before it looks for a show's files on an unfamiliar computer.

Runs the real app headless on shows with one sound of their own and one clip on
\\\\far-server\\share. A small library loaded into it writes down every time
Deckboy asks the system for a file of that name, so "before anything touches
the share" is measured, not taken on trust. Only Windows signs in like that;
DECKBOY_TEST_ASK_COMPUTERS turns the same code on here.

  1. somebody opens the show: the question is up, the computer hasn't been
     looked for, and the show's other cue plays. Going on air takes the
     question away, and the cue goes on waiting;
  2. NO: the cue is missing, the rest plays, and it isn't asked again;
  3. YES: the computer is looked for, the show file is as it was, with the
     answer in this desk's own list, and no show asks about it again;
  4. a show that starts by itself, at a start and after a crash: no question,
     everything else plays, and the desk says that one waits. Somebody pressing
     a key on the start screen is asked;
  5. a computer behind a network drive: no question;
  6. a show machine updated from a Deckboy without the list (0.99.437 and
     before): its last show, its recent ones, the one it is told to start with
     and what NEW starts from are known at the first start, computers and all.
     Nothing waits and nothing asks. A new machine asks.

    python3 tools/check_known_computers.py --exe build/Deckboy     (Linux)
"""
import argparse
import os
import re
import shutil
import socket
import subprocess
import sys
import tempfile
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from check_control_trust import free_port  # noqa: E402
from deckboy_testroot import populate  # noqa: E402

ROOT = Path(__file__).resolve().parent.parent
FAR = "far-server"
QUESTION = 'prompt="Look for files on another computer?"'
SPY = r"""
#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
static void note(const char* path) {
  const char* log = getenv("DECKBOY_CHECK_SPY");
  /* the path as Windows would follow it: two slashes, then the computer */
  if (!log || !path || (strncmp(path, "//far-server/", 13) != 0 && strncmp(path, "\\\\far-server\\", 13) != 0)) return;
  FILE* (*real)(const char*, const char*) = dlsym(RTLD_NEXT, "fopen");
  FILE* f = real(log, "a");
  if (f) { fprintf(f, "%s\n", path); fclose(f); }
}
int stat(const char* p, struct stat* s) { note(p); int (*r)(const char*, struct stat*) = dlsym(RTLD_NEXT, "stat"); return r(p, s); }
int lstat(const char* p, struct stat* s) { note(p); int (*r)(const char*, struct stat*) = dlsym(RTLD_NEXT, "lstat"); return r(p, s); }
int open(const char* p, int f, ...) { va_list a; va_start(a, f); int m = va_arg(a, int); va_end(a);
  note(p); int (*r)(const char*, int, ...) = dlsym(RTLD_NEXT, "open"); return r(p, f, m); }
int open64(const char* p, int f, ...) { va_list a; va_start(a, f); int m = va_arg(a, int); va_end(a);
  note(p); int (*r)(const char*, int, ...) = dlsym(RTLD_NEXT, "open64"); return r(p, f, m); }
FILE* fopen(const char* p, const char* m) { note(p); FILE* (*r)(const char*, const char*) = dlsym(RTLD_NEXT, "fopen"); return r(p, m); }
FILE* fopen64(const char* p, const char* m) { note(p); FILE* (*r)(const char*, const char*) = dlsym(RTLD_NEXT, "fopen64"); return r(p, m); }
"""


class Desk:
    """One run. `show`: opened by somebody (named at the start). None: it opens
    the last one by itself, as at a start of the machine."""

    def __init__(self, exe, work, show=None, extra=(), drives="none"):
        self.work, self.port = work, free_port()
        self.spy = work / "looked-for.txt"
        self.spy.unlink(missing_ok=True)
        env = dict(os.environ, DECKBOY_ROOT=str(work), DECKBOY_STATE_DIR=str(work / "state"),
                   DECKBOY_COMPANION_PORT=str(self.port), DECKBOY_HYPERDECK_PORT=str(free_port()),
                   SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy", DECKBOY_RENDERER="software",
                   DECKBOY_TEST_ASK_COMPUTERS=drives, DECKBOY_CHECK_SPY=str(self.spy), LD_PRELOAD=str(work / "spy.so"))
        env.pop("DECKBOY_PROJECT", None)
        self.log = (work / "app.log").open("a", encoding="utf-8")
        self.process = subprocess.Popen([exe, "--allow-multi-instance", *extra, *([str(show)] if show else [])],
                                        env=env, cwd=work, stdout=self.log, stderr=self.log)
        deadline = time.time() + 60
        while not self.say("PING").startswith("OK"):
            if time.time() > deadline or self.process.poll() is not None:
                raise SystemExit("FAIL: Deckboy did not answer")
            time.sleep(0.3)
        time.sleep(1.5)     # the question is asked on a tick, the files looked for on another thread

    def __enter__(self):
        return self

    def __exit__(self, *_):
        time.sleep(1.0)     # its autosave
        # Killed while the show still counts as "opening", the next start
        # leaves it shut: that guard isn't what is tested here.
        deadline = time.time() + 30
        while (self.work / "state/opening_show.txt").exists() and time.time() < deadline and self.process.poll() is None:
            time.sleep(0.3)
        self.process.kill()
        self.process.wait()
        self.log.close()

    def say(self, line):
        """The whole answer: STATUS is several lines, ended by a quiet moment."""
        data = b""
        try:
            with socket.create_connection(("127.0.0.1", self.port), timeout=5) as sock:
                sock.settimeout(5)
                sock.sendall((line + "\n").encode())
                while chunk := sock.recv(65536):
                    data += chunk
                    sock.settimeout(0.3)
        except OSError:
            pass
        return data.decode(errors="replace").strip()

    def asks(self):
        return QUESTION in self.say("STATUS")

    def waiting(self):
        return re.search(r"waiting=(\S+)", self.say("COMPUTERS") + " waiting=?").group(1)

    def looked(self):
        return self.spy.exists()

    def plays(self, cue):
        self.say(f"SELECT {cue}")
        self.say(f"TAKE {cue}")
        time.sleep(1.0)
        return 'status=Playing' in self.say("STATUS") and f'active_num="{cue}"' in self.say("STATUS")


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--exe", default=str(ROOT / "build/Deckboy"))
    exe = str(Path(parser.parse_args().exe).resolve())
    compiler = shutil.which("cc") or shutil.which("gcc") or shutil.which("clang")
    if not sys.platform.startswith("linux") or not compiler:
        print("SKIP: Linux with a C compiler only (tools/known_computers_check.cpp covers the rule everywhere)")
        return 0
    (ROOT / "build").mkdir(exist_ok=True)
    base = Path(tempfile.mkdtemp(prefix="known-computers-", dir=ROOT / "build"))
    checks = failures = 0

    def expect(condition, label, detail=""):
        nonlocal checks, failures
        checks += 1
        failures += not condition
        print(("ok   " if condition else "FAIL ") + label + (f"  [{detail}]" if detail and not condition else ""), flush=True)

    def desk_folder(name):
        work = base / name
        work.mkdir()
        populate(str(work))
        (work / "state").mkdir(exist_ok=True)
        shutil.copy(base / "spy.so", work / "spy.so")
        return work

    (base / "spy.c").write_text(SPY, encoding="utf-8")
    subprocess.run([compiler, "-shared", "-fPIC", "-w", "-o", str(base / "spy.so"), str(base / "spy.c"), "-ldl"], check=True)

    # A show of Deckboy's own making, then a second cue whose file is far away.
    work = desk_folder("maker")
    made = work / "made.deckboy"
    made.write_text("update_check\t0\nui_sounds\t0\n", encoding="utf-8")
    with Desk(exe, work, made) as desk:
        added = desk.say("TONECUE NEW")
        desk.say("SELECT 1")
        added += " " + desk.say("AUDIOFX ADD hpf 50")
        deadline = time.time() + 30
        while time.time() < deadline and "\ncue\t" not in made.read_text(encoding="utf-8"):
            time.sleep(0.3)     # its autosave
    lines = made.read_text(encoding="utf-8").splitlines()
    tone = next((line for line in lines if line.startswith("cue\t")), None)
    if not tone:
        raise SystemExit("FAIL: the sample show was not saved: " + added)
    fields = tone.split("\t")
    fields[2], fields[3], fields[4] = f"//{FAR}/share/clip.mp4", "Far away", "video"
    fields = [re.sub(r"^cue-[0-9a-f]+$", "cue-00000000000000fa", field) for field in fields]
    lines.insert(lines.index(tone) + 1, "\t".join(fields))
    text = "\n".join(lines) + "\n"

    def with_show(name):
        folder = desk_folder(name)
        (folder / "state/known_computers.txt").write_text("# none yet\n", encoding="utf-8")
        show = folder / "stranger.deckboy"
        show.write_text(text, encoding="utf-8")
        return folder, show

    # ── 1 and 2: somebody opens it ──
    work, show = with_show("asked")
    with Desk(exe, work, show) as desk:
        expect(desk.asks(), "opening it asks", desk.waiting())
        expect(not desk.looked(), "nothing has looked for the other computer")
        expect(desk.plays(1), "the show's own cue plays with the question up")
        time.sleep(0.5)
        expect(not desk.asks(), "on air, the question goes away")
        expect(desk.waiting() == FAR, "and the cue goes on waiting for an answer", desk.waiting())
        desk.say(f"DASH SET 1 Allow | COMPUTERS ALLOW {FAR}")
        desk.say("DASH 1")
        time.sleep(0.5)
        expect(desk.waiting() == FAR, "a dashboard button can't answer for the person", desk.waiting())
        desk.say("TAKE 2")
        time.sleep(1.0)
        expect(not desk.looked(), "taking that cue doesn't look for it either")
    with Desk(exe, work, show) as desk:
        expect(desk.asks(), "no answer yet: the next opening asks again")
        desk.say("KEY Escape")
        time.sleep(0.5)
        expect(not desk.asks() and "refused=" + FAR in desk.say("COMPUTERS"), "Escape says no", desk.say("COMPUTERS"))
        expect(desk.plays(1), "after a no the rest of the show plays")
        desk.say("AUDIOFX ADD lpf 9000")    # an edit, so the show is saved
    with Desk(exe, work, show) as desk:
        expect(not desk.asks() and not desk.looked(), "a no is remembered: not asked, not looked for")
    saved = show.read_text(encoding="utf-8")
    expect("9000" in saved, "the show was saved after the no")
    expect(f"\t//{FAR}/share/clip.mp4\t" in saved and "\u2060" not in saved, "the show file still has the path as it was")

    # ── 3: yes ──
    work, show = with_show("allowed")
    with Desk(exe, work, show) as desk:
        expect(desk.asks(), "a second desk asks for itself")
        desk.say(f"COMPUTERS ALLOW {FAR}")
        time.sleep(2.0)
        expect(desk.looked(), "after a yes it looks for the file")
        expect(desk.waiting() == "none", "and nothing waits", desk.waiting())
    saved = show.read_text(encoding="utf-8")
    expect(f"\t//{FAR}/share/clip.mp4\t" in saved and "\u2060" not in saved, "the show file is as it was")
    expect(f"allowed\t{FAR}" in (work / "state/known_computers.txt").read_text(encoding="utf-8"), "the answer is this desk's own")
    other = work / "another.deckboy"
    other.write_text(text, encoding="utf-8")
    with Desk(exe, work, other) as desk:
        expect(not desk.asks() and desk.looked(), "another show on the same computer isn't asked about")

    # ── 4: it starts by itself ──
    work, show = with_show("alone")
    (work / "state/last_project.txt").write_text(str(show) + "\n", encoding="utf-8")
    with Desk(exe, work) as desk:
        expect(not desk.asks() and desk.waiting() == FAR, "at a start it opens without a question, and says what waits", desk.waiting())
        expect(desk.plays(1), "and the rest plays")
        expect(not desk.looked(), "without looking for the other computer")
    with Desk(exe, work) as desk:
        # The splash takes every key for its five seconds.
        deadline = time.time() + 12
        while not desk.asks() and time.time() < deadline:
            desk.say("KEY P")
            time.sleep(1.0)
        expect(desk.asks(), "somebody on the start screen is asked")
    (work / "state/resume.txt").write_text(f"deckboy-resume 1\npid 424242\nwhy a check\nshow {show}\n", encoding="utf-8")
    with Desk(exe, work, extra=("--resume-after-hang", "424242")) as desk:
        expect(not desk.asks() and desk.waiting() == FAR and not desk.looked(), "after a crash it doesn't ask either", desk.waiting())
        expect(desk.plays(1), "and plays")
    log = (work / "app.log").read_text(encoding="utf-8", errors="replace")
    logs = log + "".join(p.read_text(encoding="utf-8", errors="replace") for p in (work / "state").rglob("*.log"))
    logs += "".join(p.read_text(encoding="utf-8", errors="replace") for p in (work / "state").rglob("*show*log*") if p.is_file())
    expect("COMPUTERS-WAIT" in logs, "the show log says which computer waits")

    # ── 5: known without asking ──
    work, show = with_show("drive")
    with Desk(exe, work, show, drives=FAR) as desk:
        expect(not desk.asks() and desk.looked(), "a computer behind a network drive isn't asked about")
    work, show = with_show("before")
    (work / "state/known_computers.txt").unlink()
    (work / "state/recent_projects.txt").write_text(str(show) + "\n", encoding="utf-8")
    with Desk(exe, work, show) as desk:
        expect(not desk.asks() and desk.looked(), "nor is a show this desk had open before")

    # ── 6: the first start after an update ──
    def updated(name, last=None, recent=()):
        """The state 0.99.437 leaves behind: a pointer and the recent shows."""
        folder, one = with_show(name)
        (folder / "state/known_computers.txt").unlink()
        shows = {"stranger": one}
        for extra in ("second", "third", "autostart"):
            shows[extra] = folder / f"{extra}.deckboy"
            shows[extra].write_text(text, encoding="utf-8")
        if last:
            (folder / "state/last_project.txt").write_text(str(shows[last]), encoding="utf-8")
        if recent:
            (folder / "state/recent_projects.txt").write_text("".join(f"{shows[r]}\n" for r in recent), encoding="utf-8")
        return folder, shows

    work, shows = updated("updated", "stranger", ("stranger", "second"))
    shows["second"].write_text(text.replace(FAR, "other-server"), encoding="utf-8")
    with Desk(exe, work) as desk:
        answer = desk.say("COMPUTERS")
        expect("waiting=none" in answer and not desk.asks(), "updated: the last show starts by itself with nothing waiting", answer)
        expect(desk.looked(), "and its files are looked for, as before the update")
        expect(FAR in answer and "other-server" in answer, "the computers of its recent shows are known too", answer)
    with Desk(exe, work, shows["third"]) as desk:
        expect(desk.waiting() == "none" and not desk.asks(), "so another show on the same server isn't asked about", desk.waiting())
    work, shows = updated("told", "second", ("second",))
    shows["second"].write_text(text.replace(FAR, "other-server"), encoding="utf-8")
    with Desk(exe, work, shows["autostart"]) as desk:
        expect(desk.waiting() == "none" and not desk.asks() and desk.looked(), "updated: the show it is told to start with is known", desk.waiting())
    work, shows = updated("recovery", "stranger", ("stranger",))
    shows["stranger"].write_text(text.replace(FAR, "other-server"), encoding="utf-8")
    saving = work / "stranger.deckboy.saving"
    saving.write_text(text if text.startswith("title\t") else "title\tA show\n" + text, encoding="utf-8")
    os.utime(saving, (time.time() + 5, time.time() + 5))
    with Desk(exe, work) as desk:
        answer = desk.say("COMPUTERS")
        expect(FAR in answer and "other-server" in answer and "waiting=none" in answer, "updated: so is an autosave newer than its show", answer)
    work, shows = updated("defaults")
    (work / "state/defaults.deckboy").write_text(text, encoding="utf-8")
    with Desk(exe, work) as desk:
        expect(FAR in desk.say("COMPUTERS"), "updated: and what a new show starts from", desk.say("COMPUTERS"))
    work, shows = updated("new-machine")
    with Desk(exe, work, shows["autostart"]) as desk:
        expect(desk.asks() and not desk.looked(), "a machine Deckboy never ran shows on asks", desk.waiting())

    print(f"{checks} checks, {failures} failures  (evidence: {base})")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
