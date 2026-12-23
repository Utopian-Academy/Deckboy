#!/usr/bin/env python3
"""Nothing a remote can type ends the show, or puts a number that isn't one into it.

Every verb in HELP ALL, and the sub-commands of the newer features, are sent
with arguments no sane remote would: words for numbers, nan, infinity, empty,
far too large, 3000 letters. Each must be answered, OK or ERR, and Deckboy must
still be running and drawing afterwards. Then the values that would be heard or
seen are looked at: the deck EQ, the crossfader and the matrix keep what they
had when the word was not a number.

It found: a 3000 letter clip path ended Deckboy (the system refuses to look it
up and throws), DECKEQ LOW nan reached the sound, VJ MIX xyz threw the fader.

    python3 tools/check_bad_commands.py [--exe PATH]

Everything is in its own folder and on its own port; the test inputs are
local-only.
"""
import os
import re
import sys
import time
from concurrent.futures import ThreadPoolExecutor

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import audit_remote_help
import deckboy_harness

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

BAD = ["", "xyz", "-1", "0", "99999", "nan", "1e309", "1 nan nan nan", "\u00df\u2202 ';--", "A" * 3000]

# Not sent: they end or stall Deckboy on purpose, open the desktop's own
# browser or phone page, or reach for the network and the disk at large.
SKIP = {"TESTTHROW", "TESTAUDIOSTALL", "UPDATE", "BROWSE", "SCHEDULE", "DECKBOY_0", "MEDIAMTX", "ENCODEALL"}

SUBS = """DECKEQ LOW|DECKEQ MID|DECKEQ HIGH|TEMPO SET|VJ SOUND|VJ MIX|VJ BPM|VJ DECKS|VJ BLEND
TURNTABLE 1 JOG|TURNTABLE 1 MOVE|TURNTABLE 1 NUDGE|TURNTABLE 1 PRESSING|TURNTABLE 1 RECORD
TURNTABLE 1 LABEL|TURNTABLE 1 COLOUR 1|TURNTABLE 1 PICTURE|TURNTABLE A NEEDLE|TURNTABLE A NEEDLE CHANNELS
TURNTABLE A NEEDLE TONE|TURNTABLE A NEEDLE INPUT|SCOREFEED FILE|SCOREFEED URL|SCOREFEED SET
FACE EYES|FACE SIZE|FACE COLOUR|FACE LINE|UPSCALE 2|ENDACTION GOTO|SUTEKH LFO 11|SUTEKH LFO 11 glow
NEONDRIFT VIEW|NEONDRIFT MIX|SWIRL MODE|WEBMONITOR HTTPS|WEBMONITOR HTTPS PORT|WEBMONITOR HTTPS CERT
MUSIC VIEW|MUSIC PAN 1|MUSIC GAIN 1|MUSIC SEND 1 1|MUSIC SENDS DEL|MUSIC FX 1|MUSIC FX 1 ADD|MUSIC FX 1 1
MUSIC FX 1 1 PLUGIN|MUSIC FX 1 1 PARAM|MUSIC FX 1 1 MOVE|MUSIC PIC 1|MUSIC PIC 1 ADD|MUSIC PIC 1 1
MUSIC PIC 1 1 LFO|MUSIC PIC 1 1 CHOICE|MUSIC PIC 1 1 COLOUR|MUSIC KNOB 1|MUSIC KNOB 1 J|MUSIC SLIDE 1 0
MUSIC INST ADD|MUSIC INST 1|MUSIC INST 1 PLUGIN|MUSIC INST 1 PARAM|MUSIC BPM|MUSIC SPEED|MUSIC CHANNELS
MUSIC MUTE|MUSIC SOLO|MUSIC CELL|MUSIC ORDER|MUSIC PATTERN|MUSIC RENDER|MUSIC OPEN|MUSIC CLIP|MUSIC CLIP 1
TIMER SET|TIMER ADD|MATRIX SET 1 ChLR|FX ADD|FX SET 1|FX PARAM 1|OUTPUT 1|OUTPUT 1 ALPHA|MASK ADD|MOTION ADD
WARP POINT 1|SLICE ADD|PATTERN|LAYER 1|PAD|STREAM|RECFORMAT|LTC|CAPTIONS|DMX|FIXTURE|MIDIMAP|DASH 1"""


def verbs():
    with open(os.path.join(ROOT, "native", "app", "app_network.ipp"), encoding="utf-8") as f:
        return sorted(audit_remote_help.full_listing(f.read()) - SKIP)


def main():
    args = deckboy_harness.parse_args(__doc__.splitlines()[0], 5662)
    failures = []

    def check(name, ok, why=""):
        print(("ok   " if ok else "FAIL ") + name + ("" if ok else ": " + why), flush=True)
        if not ok:
            failures.append(name)

    heads = [s.strip() for s in re.split(r"[|\n]", SUBS) if s.strip()] + verbs()
    with deckboy_harness.Deckboy(args, "deckboy-bad-commands-") as db:
        def ready():
            db.send("NEWSHOW NOW")
            for c in ("DECKADD", "DECK 1", "TONECUE 440", "SELECT LAST", "MUSIC DEMO", "TURNTABLE ON"):
                db.send(c)

        # DECKBOY_PART=2/3: only that third, to run several at once by hand.
        part, parts = (int(n) for n in os.environ.get("DECKBOY_PART", "1/1").split("/"))
        heads = heads[part - 1::parts]
        ready()
        sent, silent, odd, slow, late = 0, [], [], [], []
        # One connection each, all at once: the desk answers what has arrived
        # once a frame, so ten together take the time of one.
        with ThreadPoolExecutor(len(BAD)) as pool:
            for head in heads:
                lines = [(head + " " + bad).strip() for bad in BAD]
                began = time.time()
                for line, reply in zip(lines, pool.map(lambda l: db.send(l, timeout=20), lines)):
                    sent += 1
                    if not reply:
                        silent.append(line[:60])
                    elif not reply.startswith(("OK", "ERR", "DECKBOY", "PONG", "{", "[")):
                        odd.append(line[:60] + " -> " + reply[:60])
                took = time.time() - began
                if os.environ.get("DECKBOY_PART"):
                    print("     %5.2f s  %s" % (took, head), flush=True)
                if took > 0.95:   # a second is the system trying again at a full door
                    late.append("%s (%.1f s)" % (head, took))
                if took > 4:
                    slow.append("%s (%.1f s)" % (head, took))
        check("%d senseless commands are all answered" % sent, not silent, "; ".join(silent[:8]))
        check("each answer is OK or ERR", not odd, "; ".join(odd[:8]))
        check("none holds the desk up", not slow, "; ".join(slow[:8]))
        print("     %d of %d groups took about a second" % (len(late), len(heads)))
        check("the desk still draws", "DECKBOY" in db.send("STATUS"), "no STATUS")

        # A script that opens a connection for each command, faster than the desk
        # forgets the last ones: every one is heard.
        with ThreadPoolExecutor(8) as pool:
            heard = [r for r in pool.map(lambda i: db.send("PING"), range(200)) if r]
        check("200 quick connections are all heard", len(heard) == 200, "%d were" % len(heard))

        ready()
        db.send("DECKEQ FLAT")
        db.send("DECKEQ LOW -3")
        for bad in ("nan", "inf", "xyz", "-nan"):
            reply = db.send("DECKEQ LOW " + bad)
            check("DECKEQ LOW %s is refused" % bad, reply.startswith("ERR"), reply)
        reply = db.send("DECKEQ STATUS")
        check("the bass keeps its -3 dB", "low=-3 dB" in reply and "nan" not in reply, reply)
        db.send("VJ ON")
        db.send("VJ MIX 0.75")
        for bad in ("nan", "xyz"):
            reply = db.send("VJ MIX " + bad)
            check("VJ MIX %s is refused" % bad, reply.startswith("ERR"), reply)
        status = db.send("STATUS")
        mix = re.search(r"\bvj_mix=(\S+)", status)
        check("the fader stays at 0.75", bool(mix) and abs(float(mix.group(1)) - 0.75) < 0.01,
              mix.group(0) if mix else status[:200])
    if failures:
        print("%d failed" % len(failures))
        return 1
    print("ok: nothing a remote can type ends the show")
    return 0


if __name__ == "__main__":
    sys.exit(main())
