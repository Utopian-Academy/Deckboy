#!/usr/bin/env python3
"""Fail if anything published announces that something is hidden.

Deckboy hides a few things on purpose. They stop being worth hiding the moment
the changelog says where they are -- and a changelog is not a private note, it
becomes the GitHub release body verbatim.

These rules name nothing in particular: a list of what to hide would be a map
of what is hidden. The specific checks are kept with the maintainers' notes and
run by the commit hook where those notes are present.

Run:  python tools/audit_spoilers.py
"""

import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

# Two tiers, because "published" is not one thing.
#
# EVERYTHING: any file whose text leaves the building. A leak here is a leak
# whenever it was written, so the changelog is in even though it is history.
PUBLISHED = [ROOT / "CHANGES.md", ROOT / "README.md", ROOT / "MANUAL.md"]
PUBLISHED += sorted(ROOT.glob("docs/*.md"))
# The Pages site itself -- the pages a search engine reads, and the ones that
# were not being checked at all.
PUBLISHED += sorted(ROOT.glob("docs/*.html"))

# THE FRONT DOOR: what a person reads to find out what Deckboy is. The rule is
# stricter here, because merely naming a hidden thing in current documentation
# is enough to give it away -- someone reading the manual is not doing
# archaeology, they are being told what the app has. The changelog and the
# internal engineering notes under docs/ are deliberately NOT in this list: a
# changelog records what happened, and the plan documents are excluded from the
# site by docs/_config.yml.
FRONT_DOOR = {ROOT / "README.md", ROOT / "MANUAL.md"}
FRONT_DOOR |= set(ROOT.glob("docs/*.html"))

# What must never appear anywhere: phrases that announce a hidden thing or
# point at the way in.
FORBIDDEN = [
    (r"[\u2191\u2193\u2190\u2192]{4}", "prints an arrow key sequence"),
    (r"easter\s*egg", "announces that something is hidden"),
    (r"secret (code|key|sequence|combination)", "points at a hidden input"),
]

# What must never appear in the front door, on top of the above.
FRONT_DOOR_FORBIDDEN = [
    (r"hidden (feature|mode|pattern|simulation|source)", "announces a hidden thing"),
    (r"unlocked? per[- ]save", "explains how the hidden thing is kept"),
]


def check_text(text):
    """Check one string against the FRONT DOOR rules.

    Used for anything generated rather than written -- the release title is
    built from the changelog heading, and a heading may be fine in a changelog
    and NOT fine as the title of a page a search engine indexes.
    """
    problems = []
    for pattern, why in FORBIDDEN + FRONT_DOOR_FORBIDDEN:
        if re.search(pattern, text, re.IGNORECASE):
            problems.append(why)
    return problems


def main() -> int:
    problems = 0
    scanned = 0
    for path in PUBLISHED:
        if not path.exists():
            continue
        scanned += 1
        text = path.read_text(encoding="utf-8", errors="replace")
        rules = FORBIDDEN + (FRONT_DOOR_FORBIDDEN if path in FRONT_DOOR else [])
        for lineno, line in enumerate(text.splitlines(), 1):
            for pattern, why in rules:
                if re.search(pattern, line, re.IGNORECASE):
                    print(f"{path.name}:{lineno}: {why}")
                    print(f"    {line.strip()[:100]}")
                    problems += 1
    print()
    print(f"published files scanned: {scanned}   spoilers: {problems}")
    if problems:
        print()
        print("A secret that is written down in the release notes is not a secret.")
        print("Say what changed without saying where it is hidden.")
        return 1
    print("clean")
    return 0


if __name__ == "__main__":
    # `--text "..."` checks a single generated string and says nothing on
    # success, so a shell can use it as a gate.
    if len(sys.argv) > 2 and sys.argv[1] == "--text":
        found = check_text(sys.argv[2])
        for reason in found:
            print("that text %s: %s" % (reason, sys.argv[2]))
        sys.exit(1 if found else 0)
    sys.exit(main())
