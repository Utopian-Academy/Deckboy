#!/usr/bin/env python3
"""Which labels are cut short, in every language?

Drives a hidden desk through its pages (the desk, the inspector, the tracker
and its mixer, two turntables, every Settings page) at a laptop's size, in each
language, with DECKBOY_CUT_LABELS set, so that Deckboy writes down every text
it had to shorten. English must have none but those in KNOWN; another language
may shorten a long word, but not to a stump (STUMP of the width it wanted).

    python3 tools/check_cut_labels.py [--exe PATH]
    DECKBOY_LANGS="de fr" python3 tools/check_cut_labels.py   (some only)
"""
import collections
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import deckboy_harness

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

# English texts that may be shortened: what the operator typed, not a label.
KNOWN = ("Test Tone 1kHz",)

# A label cut below this share of the width it wanted has lost its meaning.
STUMP = 0.45
# Longer than this is a sentence (the face's greetings), not a label: its start
# still says what it is.
SENTENCE = 380

SIZE = ("1440", "900")


def languages():
    want = os.environ.get("DECKBOY_LANGS", "").split()
    if want:
        return want
    out = ["en"]
    for name in sorted(os.listdir(os.path.join(ROOT, "data", "lang"))):
        if name.endswith(".tsv"):
            out.append(name[:-4])
    return out


SHOW = ("DECKADD", "DECK 1", "TONECUE 440", "SELECT LAST", "TURNTABLE ON", "DECK 2", "TONECUE 880",
        "SELECT LAST", "TURNTABLE ON", "DECK 1", "MUSIC DEMO", "MUSIC SENDS ADD Echo", "MUSIC FX 1 ADD delay",
        "MUSIC PIC 1 ADD glow", "MUSIC KNOB 1 J")

# What to look at: (name, extra arguments, [(place, commands)])
RUNS = [
    ("desk", (), [("tracker", ("DASH TRACKER", "TRACKER MODE MUSIC", "MUSIC VIEW PATTERN")),
                  ("tracker effects", ("MUSIC VIEW FX 1 SOUND",)),
                  ("tracker picture effects", ("MUSIC VIEW FX 1 PICTURE",)),
                  ("tracker mixer", ("MUSIC VIEW MIX",)),
                  ("console", ("LAYOUT console",)),
                  ("turntables", ("LAYOUT clipgrid",)),
                  ("desk, edit", ("LAYOUT classic", "LAYOUT edit"))]),
] + [("settings %s" % tab, ("--settings", tab), [("settings %s" % tab, ())])
     for tab in ("0", "1", "2", "3.0", "3.1", "3.2", "3.3", "3.4", "4", "5", "6")]


def cut_labels(args, only=None):
    """{language: {(place, text): (wanted, had)}}"""
    found = collections.defaultdict(dict)
    for name, extra, places in RUNS:
        if only and only not in name:
            continue
        db = deckboy_harness.Deckboy(args, "deckboy-cut-labels-", extra_args=["--ui-size", *SIZE, *extra])
        log = os.path.join(db.root, "cut.tsv")
        os.environ["DECKBOY_CUT_LABELS"] = log
        with db:
            for command in SHOW:
                db.send(command)
            at = 0
            for place, commands in places:
                for command in commands:
                    reply = db.send(command)
                    if not reply.startswith("OK"):
                        raise SystemExit("%s: %s" % (command, reply))
                for lang in languages():
                    db.send("LANGUAGE " + lang)
                    time.sleep(0.25)
                    if not os.path.exists(log):
                        continue
                    with open(log, encoding="utf-8", errors="replace") as f:
                        f.seek(at)
                        lines = f.read()
                        at = f.tell()
                    for line in lines.splitlines():
                        wanted, had, text = line.split("\t", 2)
                        found[lang][(place, text)] = (int(wanted), int(had))
                db.send("LANGUAGE en")
    return found


def main():
    args = deckboy_harness.parse_args(__doc__.splitlines()[0], 5663)
    found = cut_labels(args, os.environ.get("DECKBOY_CUT_ONLY"))
    failed = 0
    for lang in sorted(found, key=lambda l: (l != "en", l)):
        for (place, text), (wanted, had) in sorted(found[lang].items()):
            if text in KNOWN:
                continue
            stump = had < STUMP * wanted and wanted < SENTENCE
            if lang == "en" or stump:
                failed += 1
                print("FAIL %-8s %-24s %4d of %4d  %s" % (lang, place, had, wanted, text[:90]))
    print("%d labels cut short" % failed if failed else "ok: no label is cut to a stump, and none in English")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
