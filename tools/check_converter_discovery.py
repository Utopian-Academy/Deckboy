"""LibreOffice is found where it is, not only in a few fixed folders.

WHY THIS EXISTS. Audit finding F9 (2026-12-12): presentations convert through
PowerPoint, Keynote or LibreOffice, and LibreOffice was looked for in fixed
folders only (on Windows, the C: drive's Program Files). One on another drive,
a portable copy, /opt/libreofficeX.Y, a Flatpak or anything only on PATH was
"not installed". Now DECKBOY_SOFFICE names it outright, and PATH is searched.

This asks `Deckboy --devices` (its "presentation converters" lines) with:
  - DECKBOY_SOFFICE naming a file      -> that exact file;
  - DECKBOY_SOFFICE naming no file     -> not that file;
  - an soffice only on PATH            -> found (this one, unless the machine
                                          has a LibreOffice installed, which
                                          is found first).

    python tools/check_converter_discovery.py --exe build/Release/Deckboy.exe
"""

import argparse
import os
import shutil
import subprocess
import sys
import tempfile


def converters(exe, env):
    out = subprocess.run([exe, "--devices"], env=env, capture_output=True, text=True,
                         timeout=120).stdout
    lines = out.splitlines()
    if "presentation converters:" not in lines:
        return None
    at = lines.index("presentation converters:")
    found = {}
    for line in lines[at + 1:]:
        if not line.startswith("  "):
            break
        name, _, value = line.strip().partition(": ")
        found[name] = value
    return found


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--exe", required=True)
    args = parser.parse_args()
    args.exe = os.path.abspath(args.exe)
    fails = []

    def note(name, ok, info=""):
        print("  %-52s %s" % (name, "ok" if ok else "FAIL  " + info))
        if not ok:
            fails.append(name)

    folder = tempfile.mkdtemp(prefix="deckboy-soffice-")
    try:
        fake = os.path.join(folder, "soffice.exe" if os.name == "nt" else "soffice")
        with open(fake, "w") as f:
            f.write("#!/bin/sh\nexit 0\n")
        os.chmod(fake, 0o755)
        base = dict(os.environ)
        base.pop("DECKBOY_SOFFICE", None)

        named = converters(args.exe, dict(base, DECKBOY_SOFFICE=fake))
        note("--devices lists the presentation converters", named is not None)
        if named is None:
            return 1
        note("DECKBOY_SOFFICE is used as given",
             os.path.normcase(named.get("LibreOffice", "")) == os.path.normcase(fake),
             repr(named.get("LibreOffice")))

        missing = converters(args.exe, dict(base, DECKBOY_SOFFICE=os.path.join(folder, "nothing", "soffice")))
        note("DECKBOY_SOFFICE naming no file is refused",
             missing is not None and "not found" in missing.get("LibreOffice", ""),
             repr(missing and missing.get("LibreOffice")))

        on_path = converters(args.exe, dict(base, PATH=folder + os.pathsep + base.get("PATH", "")))
        value = (on_path or {}).get("LibreOffice", "")
        note("an soffice on PATH is found", bool(value) and "not found" not in value, repr(value))
    finally:
        shutil.rmtree(folder, ignore_errors=True)

    print()
    if fails:
        print("FAIL: %d check(s): %s" % (len(fails), ", ".join(fails)))
        return 1
    print("all ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
