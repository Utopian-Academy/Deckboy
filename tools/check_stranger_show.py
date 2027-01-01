#!/usr/bin/env python3
"""A show from somebody else cannot run a program it brought, or decide who
controls this computer. The operator's own shows keep their plugins and scripts.

Runs the real app headless on two shows:

  - a cue names a "plugin" lying beside the show, once by a bare name and once
    by its whole path. Playing it must not load the file (the file is a library
    of this check's own that writes a mark when it is loaded; Linux and Mac);
  - the same cue naming a plugin in one of this computer's plugin folders does
    load it, so the check would notice a guard that refuses everything;
  - a script cue and a dashboard button cannot use TRUST, change who may
    control, or do either later through a sequence, and their other lines run.

    python3 tools/check_stranger_show.py [--exe PATH]
"""
import argparse
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from check_control_trust import free_port, session  # noqa: E402
from deckboy_testroot import populate  # noqa: E402

ROOT = Path(__file__).resolve().parent.parent
FOREIGN = "10.200.200.200"      # nobody: only ever looked for in the trusted list
MARKER = r"""
#include <stdio.h>
#include <stdlib.h>
__attribute__((constructor)) static void loaded(void) {
  const char* path = getenv("DECKBOY_CHECK_MARK");
  FILE* f = path ? fopen(path, "a") : 0;
  if (f) { fputs("loaded\n", f); fclose(f); }
}
"""


class App:
    def __init__(self, exe, work, show_text, extra=None):
        self.port = free_port()
        show = work / "data/default.deckboy"
        show.write_text(show_text, encoding="utf-8")
        env = dict(os.environ, DECKBOY_ROOT=str(work), DECKBOY_STATE_DIR=str(work / "state"),
                   DECKBOY_PROJECT=str(show), DECKBOY_COMPANION_PORT=str(self.port),
                   DECKBOY_HYPERDECK_PORT=str(free_port()), SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy",
                   DECKBOY_RENDERER="software", **(extra or {}))
        self.show = show
        self.log = (work / "app.log").open("a", encoding="utf-8")
        self.process = subprocess.Popen([exe, "--allow-multi-instance", str(show)], env=env, cwd=work,
                                        stdout=self.log, stderr=self.log,
                                        creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        deadline = time.time() + 60
        while not self.say("PING").startswith("OK"):
            if time.time() > deadline or self.process.poll() is not None:
                raise SystemExit("FAIL: Deckboy did not answer")
            time.sleep(0.3)

    def say(self, line):
        try:
            return (session("127.0.0.1", self.port, [line]) or [""])[0] or ""
        except OSError:
            return ""

    def close(self):
        self.process.kill()
        self.process.wait()
        self.log.close()


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--exe", default=str(ROOT / "build/windows/Release/Deckboy.exe"))
    exe = str(Path(parser.parse_args().exe).resolve())
    (ROOT / "build").mkdir(exist_ok=True)
    work = Path(tempfile.mkdtemp(prefix="stranger-show-", dir=ROOT / "build"))
    populate(str(work))
    checks = failures = 0

    def expect(condition, label, detail=""):
        nonlocal checks, failures
        checks += 1
        failures += not condition
        print(("ok   " if condition else "FAIL ") + label + (f"  [{detail}]" if detail and not condition else ""),
              flush=True)

    # ── commands stored in the show ──
    app = App(exe, work, "update_check\t0\nui_sounds\t0\n")
    try:
        app.say("SCRIPTCUE NEW")
        for line in (f"TRUST {FOREIGN}", "SET allow_remote_network 1", f"DECK 1 TRUST {FOREIGN}",
                     f"SEQ WAIT 0.2 ; TRUST {FOREIGN}", "SHOWLOCK OFF", "MASTERVOL 40"):
            app.say("SCRIPTCUE ADD " + line)
        app.say("SHOWLOCK ON")
        app.say("SELECT 1")
        app.say("TAKE 1")
        time.sleep(1.5)
        expect(FOREIGN not in app.say("TRUST LIST"), "a script cue cannot add a trusted machine", app.say("TRUST LIST"))
        expect(app.say("GET allow_remote_network").rstrip().endswith("0"), "a script cue cannot open the network",
               app.say("GET allow_remote_network"))
        expect(app.say("SHOWLOCK STATUS").upper().rstrip().endswith("ON"), "a script cue cannot take the lock off",
               app.say("SHOWLOCK STATUS"))
        expect("0.4" in app.say("GET master_volume"), "the script's other lines ran",
               app.say("GET master_volume"))
        app.say(f"DASH SET 1 Trust | TRUST {FOREIGN}")
        app.say(f"DASH SET 2 Later | SEQ WAIT 0.2 ; TRUST {FOREIGN}")
        app.say("DASH SET 3 Level | MASTERVOL 55")
        for slot in (1, 2, 3):
            app.say(f"DASH {slot}")
        time.sleep(1.0)
        expect(FOREIGN not in app.say("TRUST LIST"), "a dashboard button cannot either, now or later")
        expect("0.55" in app.say("GET master_volume"), "an ordinary dashboard button still works")
        app.say(f"TRUST {FOREIGN}")
        expect(FOREIGN in app.say("TRUST LIST"), "the operator still can, from this computer", app.say("TRUST LIST"))
        # The next part's show: a sound with an effect to swap for a plugin.
        app.say("TRUST REMOVE " + FOREIGN)
        app.say("SHOWLOCK OFF")
        app.say("TONECUE NEW")
        app.say("SELECT 2")
        added = app.say("AUDIOFX ADD hpf 50")
        time.sleep(4)
        saved = app.show.read_text(encoding="utf-8")
        expect("hpf:" in saved, "the sound cue was saved with its effect", added)
    finally:
        app.close()

    # ── a plugin the show brought ──
    compiler = shutil.which("cc") or shutil.which("gcc") or shutil.which("clang")
    if sys.platform == "win32" or not compiler:
        print("SKIP: no compiler here for the stand-in plugin (tools/plugin_path_check.cpp covers the rule)")
    elif "hpf:" in saved:
        mac = sys.platform == "darwin"
        arch = "MacOS" if mac else ("aarch64-linux" if os.uname().machine in ("aarch64", "arm64") else "x86_64-linux")
        installed = work / "installed plugins"
        (work / "mark.c").write_text(MARKER, encoding="utf-8")
        for name, home in (("Beside", work), ("Installed", installed)):
            inside = home / f"{name}.vst3/Contents" / arch
            inside.mkdir(parents=True)
            subprocess.run([compiler, "-shared", "-fPIC", "-o", str(inside / (name + ("" if mac else ".so"))),
                            str(work / "mark.c")], check=True)
        for label, path, loads in (("by its name alone", "Beside.vst3", False),
                                   ("by its whole path", str(work / "Beside.vst3"), False),
                                   ("from this computer's own plugin folder", str(installed / "Installed.vst3"), True)):
            mark = work / "mark.txt"
            mark.unlink(missing_ok=True)
            slot = "plugin:1:0.5:0:0:0:0:vst3%3A" + path + ":"
            app = App(exe, work, re.sub(r"hpf:[^\t\n]*", lambda _: slot, saved),
                      {"DECKBOY_CHECK_MARK": str(mark), "DECKBOY_VST3_PATH": str(installed)})
            try:
                app.say("SELECT 2")
                app.say("TAKE 2")
                app.say("PLAY")
                deadline = time.time() + 5
                while time.time() < deadline and not mark.exists():
                    time.sleep(0.2)
                expect(mark.exists() == loads,
                       ("a plugin is loaded " if loads else "a file beside the show is not loaded ") + label)
                expect(app.say("PING").startswith("OK"), "and the desk is still running")
            finally:
                app.close()
    print(f"{checks} checks, {failures} failures  (evidence: {work})")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
