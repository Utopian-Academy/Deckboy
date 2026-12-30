#!/usr/bin/env python3
"""The Windows installer as a user meets it: install, upgrade, repair, uninstall.

WHY THIS EXISTS. The portable zip is unpacked and run on every build, and a
fresh machine spends fifteen minutes with it, but the setup.exe beside it was
only ever built. Nobody had checked what happens to a show, or to the language
somebody picked, when it goes over the last release -- which is what most
people do with it (the release gate asked for on 2026-12-30).

It runs the files a user downloads, for real, so it wants a machine to itself:
it refuses to start where Deckboy is installed or has been run.

  1. for all users, from nothing: it installs, starts, reports its version;
     the Start menu, the .deckboy files and the uninstaller are there
  2. uninstalled: none of that is left
  3. the last release goes in, a clip and a language are put in it, a show is
     kept in Documents, and it is closed
  4. the new one goes over it: the version is the new one, there is one entry
     to uninstall, and the desk opens with the clip, the show and the language
  5. a repair: a library cut short, a lost font and a lost tool, and the same
     installer run again puts back every file, byte for byte, shows untouched
  6. uninstalled: the program is gone, the shows and settings are not
  7. for one user only, no administrator: installs, runs, uninstalls

The program folder is made read-only to the user while Deckboy runs from it, as
Program Files is on a real computer (a CI runner is always an administrator).

    python tools/check_windows_installer.py --new Deckboy-1-setup.exe --old Deckboy-0-setup.exe
"""
import argparse
import hashlib
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time
import winreg
from pathlib import Path

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import check_fresh_machine as fresh  # noqa: E402

note, send = fresh.note, fresh.send
APP_KEY = r"Software\Microsoft\Windows\CurrentVersion\Uninstall\{7E2C9F41-6B3D-4E1A-B755-DECB0A0AD001}_is1"
PROGRAM = Path(os.environ["ProgramFiles"]) / "Deckboy"
OWN = Path(os.environ["LOCALAPPDATA"]) / "Programs" / "Deckboy"
STATE = Path(os.environ["APPDATA"]) / "Deckboy"
MENU = Path(os.environ["ProgramData"]) / r"Microsoft\Windows\Start Menu\Programs\Deckboy"


def version_of(setup):
    return re.search(r"Deckboy-([0-9.]+)-windows", Path(setup).name).group(1)


def value(root, key, name=""):
    try:
        with winreg.OpenKey(root, key, 0, winreg.KEY_READ | winreg.KEY_WOW64_64KEY) as handle:
            return winreg.QueryValueEx(handle, name)[0]
    except OSError:
        return None


def entries():
    """Every Deckboy that Windows' own list of programs would show."""
    found = []
    for root in (winreg.HKEY_LOCAL_MACHINE, winreg.HKEY_CURRENT_USER):
        for view in (winreg.KEY_WOW64_64KEY, winreg.KEY_WOW64_32KEY):
            base = r"Software\Microsoft\Windows\CurrentVersion\Uninstall"
            try:
                with winreg.OpenKey(root, base, 0, winreg.KEY_READ | view) as handle:
                    for i in range(winreg.QueryInfoKey(handle)[0]):
                        sub = winreg.EnumKey(handle, i)
                        try:
                            with winreg.OpenKey(handle, sub) as one:
                                name = str(winreg.QueryValueEx(one, "DisplayName")[0])
                                if name.startswith("Deckboy"):
                                    found.append((root, sub, str(winreg.QueryValueEx(one, "DisplayVersion")[0])))
                        except OSError:
                            pass
            except OSError:
                pass
    return sorted(set(found))


def run(exe, *args, timeout=600):
    return subprocess.run([str(exe), *args], timeout=timeout).returncode


def install(setup, log, *more):
    # As the setup's own pages would leave it, but for the speech models.
    return run(setup, "/VERYSILENT", "/SUPPRESSMSGBOXES", "/NORESTART", "/TASKS=associate,desktopicon",
               "/LOG=" + str(log), *more)


def uninstall(folder):
    exe = folder / "unins000.exe"
    if not exe.is_file():
        return "no uninstaller"
    code = run(exe, "/VERYSILENT", "/SUPPRESSMSGBOXES", "/NORESTART")
    # The uninstaller copies itself out and carries on from there.
    for _ in range(120):
        if not (folder / "Deckboy.exe").exists() and not (folder / "unins000.exe").exists():
            break
        time.sleep(0.5)
    return code


def files_in(folder):
    out = {}
    for path in folder.rglob("*"):
        if path.is_file() and not path.name.startswith("unins000"):
            out[str(path.relative_to(folder))] = hashlib.sha256(path.read_bytes()).hexdigest()
    return out


class ReadOnly:
    """The program folder as a user without administrator rights has it."""

    def __init__(self, folder):
        self.folder, self.who = str(folder), os.environ["USERNAME"]

    def __enter__(self):
        subprocess.run(["icacls", self.folder, "/deny", self.who + ":(OI)(CI)(WD,AD,WEA,WA,DC)"],
                       check=True, stdout=subprocess.DEVNULL)

    def __exit__(self, *_):
        subprocess.run(["icacls", self.folder, "/remove:d", self.who, "/T", "/C", "/Q"], stdout=subprocess.DEVNULL)


class Desk:
    """Deckboy, started from where it was installed, closed by its window."""

    def __init__(self, folder, what, *args):
        self.folder, self.what, self.args, self.proc = folder, what, args, None

    def __enter__(self):
        env = dict(os.environ, SDL_AUDIODRIVER="dummy", SDL_AUDIO_DRIVER="dummy")
        env["DECKBOY_COMPANION_PORT"] = str(fresh.PORT)
        for leak in ("DECKBOY_ROOT", "DECKBOY_STATE_DIR", "DECKBOY_PROJECT", "DECKBOY_FFMPEG", "DECKBOY_FFPROBE"):
            env.pop(leak, None)
        self.proc = subprocess.Popen([str(self.folder / "Deckboy.exe"), *self.args], cwd=str(self.folder), env=env)
        self.up = fresh.wait_answering(self.proc)
        note(self.what + ": it starts and answers", self.up)
        time.sleep(3.0)
        return self

    def cues(self):
        found = re.search(r"cues=(\d+)", send("DROPTEST"))
        return int(found.group(1)) if found else -1

    def __exit__(self, *_):
        code = "never closed"
        if self.proc.poll() is None:
            fresh.close_windows_of(self.proc.pid)
        try:
            code = self.proc.wait(timeout=40)
        except subprocess.TimeoutExpired:
            self.proc.kill()
        note(self.what + ": it closes cleanly", code == 0, code)


def says_version(folder, version, what):
    said = subprocess.run([str(folder / "Deckboy.exe"), "--version"], capture_output=True, text=True).stdout.strip()
    note(what + ": it is " + version, said.endswith(version), said)


def gone(folder, what):
    note(what + ": nothing of the program is left", not (folder / "Deckboy.exe").exists() and
         not list(folder.glob("*.dll")), [p.name for p in folder.glob("*")][:8] if folder.exists() else "")
    note(what + ": Windows' list of programs has no Deckboy", not entries(), entries())
    note(what + ": the .deckboy files and the shortcuts are gone",
         value(winreg.HKEY_LOCAL_MACHINE, r"Software\Classes\Deckboy.Show") is None and
         value(winreg.HKEY_CURRENT_USER, r"Software\Classes\Deckboy.Show") is None and not MENU.exists())


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--new", required=True, help="the setup.exe under test")
    ap.add_argument("--old", required=True, help="the last release's setup.exe")
    ap.add_argument("--logs", default="installer-logs")
    args = ap.parse_args()
    new, old = version_of(args.new), version_of(args.old)
    logs = Path(args.logs).resolve()
    logs.mkdir(parents=True, exist_ok=True)
    print("check: the installer, %s over %s\n" % (new, old))
    note("this machine has never had Deckboy", not PROGRAM.exists() and not OWN.exists() and not STATE.exists() and
         not entries(), (PROGRAM.exists(), OWN.exists(), STATE.exists(), entries()))
    if fresh.fails:
        return 1

    # 1. From nothing.
    code = install(args.new, logs / "1-install.txt", "/ALLUSERS")
    note("install: setup finishes", code == 0, code)
    says_version(PROGRAM, new, "install")
    whole = files_in(PROGRAM)
    note("install: the start menu has it", (MENU / "Deckboy.lnk").is_file())
    note("install: a .deckboy file opens with it",
         str(PROGRAM / "Deckboy.exe") in str(value(winreg.HKEY_LOCAL_MACHINE,
                                                   r"Software\Classes\Deckboy.Show\shell\open\command")))
    note("install: one entry in the list of programs, at this version",
         [v for _, _, v in entries()] == [new], entries())
    note("install: its self-check passes", run(PROGRAM / "Deckboy.exe", "--self-check") == 0)
    with ReadOnly(PROGRAM), Desk(PROGRAM, "install") as desk:
        note("install: it opens on an empty show", desk.cues() <= 0, desk.cues())
    note("install: what it keeps is in the user's own folder", STATE.is_dir(), STATE)
    note("install: running it changed nothing in the program folder", files_in(PROGRAM) == whole)

    # 2. And away again.
    note("uninstall: it finishes", uninstall(PROGRAM) == 0)
    gone(PROGRAM, "uninstall")
    shutil.rmtree(STATE, ignore_errors=True)   # as if it had never been here

    # 3. The last release, with somebody's work in it.
    code = install(args.old, logs / "3-old.txt", "/ALLUSERS")
    note("last release: setup finishes", code == 0, code)
    says_version(PROGRAM, old, "last release")
    work = Path(tempfile.mkdtemp(prefix="deckboy-installer-"))
    clip = work / "my first clip.mp4"
    subprocess.run([str(next(PROGRAM.rglob("ffmpeg.exe"))), "-v", "error", "-y", "-f", "lavfi", "-i",
                    "color=c=blue:s=640x360:r=30:d=5", "-pix_fmt", "yuv420p", str(clip)], check=True)
    drop = work / "drop.txt"
    drop.write_text(str(clip) + "\n", encoding="utf-8")
    saved, mine = STATE / "default.deckboy", Path.home() / "Documents" / "my show.deckboy"
    with ReadOnly(PROGRAM), Desk(PROGRAM, "last release") as desk:
        send("KEY Escape")
        send("LANGUAGE pt-BR")
        send("DROPTEST %s 400 300" % drop)
        for _ in range(60):
            if desk.cues() > 0:
                break
            time.sleep(0.5)
        note("last release: the clip is in the show", desk.cues() == 1, desk.cues())
        for _ in range(60):
            if saved.is_file() and clip.name in saved.read_text(encoding="utf-8", errors="replace"):
                break
            time.sleep(0.5)
        spoken = send("LANGUAGE")
    note("last release: the language is set", "pt-BR" in spoken, spoken)
    note("last release: the show is saved", saved.is_file() and
         clip.name in saved.read_text(encoding="utf-8", errors="replace"), saved)
    mine.parent.mkdir(exist_ok=True)
    shutil.copy2(saved, mine)
    beside = PROGRAM / "data" / "kept beside the program.deckboy"
    shutil.copy2(saved, beside)
    was = hashlib.sha256(mine.read_bytes()).hexdigest()

    # 4. The new one over it.
    code = install(args.new, logs / "4-upgrade.txt", "/ALLUSERS")
    note("upgrade: setup finishes", code == 0, code)
    says_version(PROGRAM, new, "upgrade")
    note("upgrade: one entry in the list of programs, at this version",
         [v for _, _, v in entries()] == [new], entries())
    now = files_in(PROGRAM)
    note("upgrade: every file is the new release's", all(now.get(k) == v for k, v in whole.items()),
         [k for k, v in whole.items() if now.get(k) != v][:6])
    print("  (left behind by the last release: %s)" % (sorted(k for k in now if k not in whole)[:12],))
    with ReadOnly(PROGRAM), Desk(PROGRAM, "upgrade") as desk:
        note("upgrade: the show comes back with its clip", desk.cues() == 1, desk.cues())
        note("upgrade: in the language that was picked", "pt-BR" in send("LANGUAGE"), send("LANGUAGE"))
    with ReadOnly(PROGRAM), Desk(PROGRAM, "upgrade, the show in Documents", str(mine)) as desk:
        note("upgrade: the show kept in Documents opens", desk.cues() == 1, desk.cues())

    # 5. Damage, and the same installer again.
    library = next(p for p in PROGRAM.glob("SDL3*.dll"))
    library.write_bytes(library.read_bytes()[:1000])
    next(PROGRAM.rglob("LiberationSans-Regular.ttf")).unlink()
    next(PROGRAM.rglob("ffprobe.exe")).unlink()
    code = install(args.new, logs / "5-repair.txt", "/ALLUSERS")
    note("repair: setup finishes", code == 0, code)
    now = files_in(PROGRAM)
    note("repair: every file is whole again", all(now.get(k) == v for k, v in whole.items()),
         [k for k, v in whole.items() if now.get(k) != v][:6])
    with ReadOnly(PROGRAM), Desk(PROGRAM, "repair") as desk:
        note("repair: the show is still there", desk.cues() == 1, desk.cues())

    # 6. Away, and what stays is the user's.
    note("uninstall after an upgrade: it finishes", uninstall(PROGRAM) == 0)
    gone(PROGRAM, "uninstall after an upgrade")
    note("uninstall after an upgrade: the shows and settings are kept",
         saved.is_file() and beside.is_file() and mine.is_file() and
         clip.name in mine.read_text(encoding="utf-8", errors="replace"),
         (saved.is_file(), beside.is_file(), mine.is_file()))
    print("  (the show in Documents is %s)" % ("byte for byte as it was" if
          hashlib.sha256(mine.read_bytes()).hexdigest() == was else "saved again by the newer version"))
    shutil.rmtree(PROGRAM, ignore_errors=True)
    shutil.rmtree(STATE, ignore_errors=True)

    # 7. One user, no administrator.
    code = install(args.new, logs / "7-one-user.txt", "/CURRENTUSER")
    note("one user: setup finishes", code == 0, code)
    says_version(OWN, new, "one user")
    with Desk(OWN, "one user") as desk:
        note("one user: it opens on an empty show", desk.cues() <= 0, desk.cues())
    note("one user: uninstall finishes", uninstall(OWN) == 0)
    gone(OWN, "one user")

    print()
    if fresh.fails:
        print("FAIL: %d: %s" % (len(fresh.fails), ", ".join(fresh.fails)))
        return 1
    print("all ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
