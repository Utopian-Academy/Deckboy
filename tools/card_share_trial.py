#!/usr/bin/env python3
"""Does another program on the graphics card cost an output pictures, and what
keeps the output's place? (Windows)

WHY THIS EXISTS. On 2027-01-01 a laptop lost four or five refreshes a second on
a bare full-screen window and about two on Deckboy's output, with its other
programs closed. One thing was left on the card: Windows Terminal, minimized,
at a quarter of it, in which the session that ran the test was drawing its own
progress. So this test takes the tester out of the picture:

  * it starts itself again with no window and no ties to the terminal, writes
    to files only, and comes back at once. Whoever started it can stop
    printing, and the terminal has nothing to draw;
  * every take says what each program used of the card WHILE it ran, and the
    card's clocks, so a take is judged by what was on the card and not by what
    was meant to be;
  * the ways are mixed, in three rounds of a different order;
  * everything it shows is topmost, so no window lies over the output. It
    closes nothing, moves nothing, presses nothing and changes no setting.

The takes (tools/output_flip_lab.cpp has what each way is):

  topmost    a bare window, nothing else added: what the machine itself does
  load       the same beside a program of our own that keeps the card a quarter
             busy, as Terminal did
  mmcss, first, three, all
             the three things Deckboy could do for its output, and all of them
  load-all   all of them beside the load: does the cure hold?

and Deckboy itself, playing and recorded, as it is and with its own two
(DECKBOY_OUTPUT_FIRST=card,compositor).

    python tools/card_share_trial.py --lab deckboy-output-flip-lab.exe --exe Deckboy.exe --monitor 6

prints the folder and returns. After about twelve minutes that folder holds
report.txt, whose first line is DONE.
"""
import argparse
import json
import os
import re
import subprocess
import sys
import tempfile
import threading
import time

ROUNDS = (
    ("topmost", "load", "all", "first", "load-all", "three", "mmcss"),
    ("load-all", "mmcss", "topmost", "three", "load", "first", "all"),
    ("first", "three", "load", "mmcss", "all", "topmost", "load-all"),
)
HERE = os.path.dirname(os.path.abspath(__file__))
NO_WINDOW = 0x08000000


def start_detached(folder):
    """This script again, with no console. Some launchers hold their children
    in a job; leaving it is asked for, and done without where it is refused."""
    command = [sys.executable, os.path.abspath(__file__), *sys.argv[1:], "--run-in", folder]
    log = open(os.path.join(folder, "script.txt"), "w")
    flags = (0x01000000, 0) if sys.platform == "win32" else (0,)   # CREATE_BREAKAWAY_FROM_JOB
    for leave in flags:
        try:
            subprocess.Popen(command, stdin=subprocess.DEVNULL, stdout=log, stderr=subprocess.STDOUT, close_fds=True,
                             **({"creationflags": leave | NO_WINDOW | 0x00000200} if sys.platform == "win32"
                                else {"start_new_session": True}))
            return
        except OSError:
            if leave == 0:
                raise


class Clocks(threading.Thread):
    """The card's clocks, twice a second, with the time beside them."""

    def __init__(self):
        super().__init__(daemon=True)
        self.seen = []
        self.tool = None

    def run(self):
        try:
            self.tool = subprocess.Popen(
                ["nvidia-smi", "--query-gpu=pstate,clocks.gr,clocks.mem,utilization.gpu,power.draw",
                 "--format=csv,noheader,nounits", "-lms", "500"], stdout=subprocess.PIPE, text=True,
                stderr=subprocess.DEVNULL, **({"creationflags": NO_WINDOW} if sys.platform == "win32" else {}))
        except OSError:
            return
        for line in self.tool.stdout:
            self.seen.append((time.time(), [part.strip() for part in line.split(",")]))

    def between(self, start, end):
        rows = [row for at, row in self.seen if start <= at <= end and len(row) >= 2 and row[1].isdigit()]
        if not rows:
            return "clocks not read"
        mhz = sorted(int(row[1]) for row in rows)
        return "%s, %d to %d MHz, half the time under %d" % (
            "/".join(sorted({row[0] for row in rows})), mhz[0], mhz[-1], mhz[len(mhz) // 2])

    def stop(self):
        if self.tool:
            self.tool.terminate()


def quiet(command, log, timeout):
    with open(log, "a", encoding="utf-8", errors="replace") as out:
        try:
            return subprocess.run(command, stdin=subprocess.DEVNULL, stdout=out, stderr=subprocess.STDOUT,
                                  timeout=timeout, cwd=HERE,
                                  **({"creationflags": NO_WINDOW} if sys.platform == "win32" else {})).returncode
        except subprocess.TimeoutExpired:
            out.write("\nSTOPPED: it took longer than %d s\n" % timeout)
            return -1


def on_the_card(take, mine=("deckboy-output-flip-lab", "dwm")):
    return sum(share for who, share in take.get("card", {}).items() if who.split(" ")[0] not in mine)


def deckboy_takes(args, folder):
    """Deckboy's own output, in both ways, there and back again."""
    first = "DECKBOY_OUTPUT_ON_TOP=1,DECKBOY_OUTPUT_FIRST=card,compositor"
    ways = []
    for n in ("1", "2"):
        ways += ["playing-%s:DECKBOY_OUTPUT_ON_TOP=1:" % n, "playing-first-%s:%s:" % (n, first),
                 "+recording-first-%s:%s:" % (n, first), "+recording-%s:DECKBOY_OUTPUT_ON_TOP=1:" % n]
    command = [sys.executable, os.path.join(HERE, "output_clock_trial.py"), "--exe", args.exe, "--seconds", "25",
               "--card", args.lab]
    for way in ways:
        command += ["--way", way]
    quiet(command, os.path.join(folder, "deckboy.txt"), 900)


def report(folder, takes, clocks):
    lines = []
    by = {}
    for take in takes:
        by.setdefault(take["take"], []).append(take)
    seconds = lambda take: max(0.1, take["end"] - take["start"])
    lines.append("A bare window, topmost: refreshes a minute that showed the picture before again")
    for name in ROUNDS[0]:
        each = by.get(name, [])
        lines.append("  %-9s %s" % (name, "  ".join(
            "%5.0f (others on the card %2.0f%%)" % ((t["repeated"] if t["repeated"] >= 0 else t["hitches"]) * 60 / seconds(t),
                                                  on_the_card(t)) for t in each) or "no take"))
    lines.append("")
    lines.append("Every take, in the order they ran:")
    began = takes[0]["start"] if takes else 0.0
    for take in takes:
        lines.append("  %4.0f s  %-9s repeated %3d, hitches %3d (%d of its own doing), %d windows over it, %s"
                     % (take["start"] - began, take["take"], take["repeated"], take["hitches"], take["ours_late"],
                        take["above"], take["path"]))
        lines.append("           card: " + (", ".join("%s %.0f%%" % pair for pair in take["card"].items()) or "nothing counted")
                     + " | " + clocks.between(take["start"], take["end"]))
        if take["note"]:
            lines.append("           " + take["note"])
    plain = [t for t in takes if t["take"] in ("topmost", "mmcss", "first", "three", "all")]
    busy = [t for t in plain if on_the_card(t) >= 5.0]
    idle = [t for t in plain if on_the_card(t) < 5.0]
    rate = lambda some: sum(max(0, t["repeated"]) for t in some) * 60 / sum(seconds(t) for t in some) if some else None
    lines.append("")
    lines.append("Without our own load: %d takes with another program on the card (%s a minute), %d with none (%s a minute)"
                 % (len(busy), "%.0f" % rate(busy) if busy else "-", len(idle), "%.0f" % rate(idle) if idle else "-"))
    return lines


def run(args, folder):
    clocks = Clocks()
    clocks.start()
    takes_file = os.path.join(folder, "takes.jsonl")
    time.sleep(args.wait)
    for order in ROUNDS[:args.rounds]:
        quiet([args.lab, "--monitor", str(args.monitor), "--seconds", str(args.seconds), "--only", ",".join(order),
               "--takes", takes_file], os.path.join(folder, "lab.txt"), 60 + len(order) * (args.seconds + 15))
    takes = []
    if os.path.exists(takes_file):
        for line in open(takes_file, encoding="utf-8"):
            try:
                takes.append(json.loads(line))
            except ValueError:
                pass
    if args.exe:
        deckboy_takes(args, folder)
    clocks.stop()
    lines = report(folder, takes, clocks)
    own = os.path.join(folder, "deckboy.txt")
    if os.path.exists(own):
        lines += ["", "Deckboy's own output:"] + [re.sub(r"\s+$", "", line) for line in open(own, errors="replace")]
    with open(os.path.join(folder, "report.part"), "w", encoding="utf-8") as out:
        out.write("DONE\n" + "\n".join(lines) + "\n")
    os.replace(os.path.join(folder, "report.part"), os.path.join(folder, "report.txt"))


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--lab", required=True)
    parser.add_argument("--exe", default="", help="Deckboy; leave it out for the bare window alone")
    parser.add_argument("--monitor", type=int, default=0, help="the n of the output screen's DISPLAYn")
    parser.add_argument("--seconds", type=float, default=10.0)
    parser.add_argument("--rounds", type=int, default=len(ROUNDS))
    parser.add_argument("--wait", type=float, default=5.0, help="seconds before the first take")
    parser.add_argument("--run-in", default="", help=argparse.SUPPRESS)
    args = parser.parse_args()
    args.lab = os.path.abspath(args.lab)
    args.exe = os.path.abspath(args.exe) if args.exe else ""
    if args.run_in:
        run(args, args.run_in)
        return 0
    for needed in filter(None, (args.lab, args.exe)):
        if not os.path.exists(needed):
            print("not there: " + needed)
            return 2
    folder = tempfile.mkdtemp(prefix="deckboy-card-share-")
    start_detached(folder)
    print("running. report.txt will be in " + folder)
    return 0


if __name__ == "__main__":
    sys.exit(main())
