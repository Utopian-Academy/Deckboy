#!/usr/bin/env python3
"""Live scores in a lower third, from a simulated scoreboard.

WHY THIS EXISTS. The roadmap's "live data for lower thirds": scores, clocks and
fouls reach a graphics machine as a small document that a scoreboard OCR tool
(OSO, ScoreSight), a scoring console's software or a script keeps up to date,
as a file or on a web address. Deckboy reads it into named fields and fills
{{Home Score}} and the like in a lower third's words.

There is no real scoreboard here. A SIMULATED one stands in for it, written the
way the real tools write: Sportzcast-style JSON keys, ScoreSight's CSV and its
/json web answer ([{"name": ..., "text": ...}]), and XML elements. This checks:

  * a lower third's words fill from a file, and follow it when it changes
  * a file caught empty mid-write keeps the last scores on air
  * XML and ScoreSight's CSV read the same way
  * a web address is read, and when it stops answering the last scores stay
  * SCOREFEED SET puts a value over the feed's
  * the saved show keeps where the feed comes from
  * on the output itself, the lower third's pixels change when the score
    does (needs an output window, so a desktop or xvfb-run)

    python3 tools/check_score_feed.py
"""

import http.server
import json
import os
import socketserver
import struct
import subprocess
import sys
import threading
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from deckboy_harness import Deckboy, finish, parse_args  # noqa: E402

TITLE = "LIONS {{Home Score}} - {{Away Score}} BEARS"
SUB = "Q{{Period}} {{Clock}}"


def write(path, text):
    # Write the way a scoreboard tool does: in place, not by renaming over it,
    # so the reader can catch a half-written file.
    with open(path, "w", encoding="utf-8") as handle:
        handle.write(text)


def sportzcast(home, away, clock, period):
    return json.dumps({"OriginType": "Cloud", "Clock": clock, "ClockStatus": "R",
                       "HomeTeamName": "LIONS", "GuestTeamName": "BEARS",
                       "HomeScore": str(home), "GuestScore": str(away), "Period": str(period)})


class Board:
    """A ScoreSight-style web answer: GET /json -> [{"name", "text"}, ...]."""

    def __init__(self):
        self.fields = {"Home Score": "0", "Away Score": "0", "Time": "15:00", "Period": "1"}
        self.delay = 0.0
        self.requested = threading.Event()
        board = self

        class Handler(http.server.BaseHTTPRequestHandler):
            def do_GET(self):  # noqa: N802
                if self.path != "/json":
                    self.send_response(404)
                    self.end_headers()
                    return
                body = json.dumps([{"name": k, "text": v} for k, v in board.fields.items()]).encode()
                board.requested.set()
                if board.delay:
                    time.sleep(board.delay)
                self.send_response(200)
                self.send_header("Content-Type", "application/json")
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                self.wfile.write(body)

            def log_message(self, *args):
                pass

        self.server = socketserver.TCPServer(("127.0.0.1", 0), Handler)
        self.port = self.server.server_address[1]
        self.thread = threading.Thread(target=self.server.serve_forever, daemon=True)
        self.thread.start()

    def stop(self):
        self.server.shutdown()
        self.server.server_close()


def read_bmp(path):
    """Width, height and rows of 24- or 32-bit BMP pixels, top row first."""
    data = open(path, "rb").read()
    off = struct.unpack_from("<I", data, 10)[0]
    w, h = struct.unpack_from("<ii", data, 18)
    bpp = struct.unpack_from("<H", data, 28)[0] // 8
    stride = (w * bpp + 3) & ~3
    rows = [data[off + r * stride: off + r * stride + w * bpp] for r in range(abs(h))]
    if h > 0:
        rows.reverse()
    return w, abs(h), bpp, rows


def band(path):
    """The lower part of the frame, where a lower third sits."""
    w, h, bpp, rows = read_bmp(path)
    return b"".join(rows[int(h * 0.6):])


def output_frame(db, tag):
    """The focused output's next frame, as the output draws it."""
    path = os.path.join(db.root, "score-%s.bmp" % tag)
    db.send("OUTSNAP " + path)
    for _ in range(50):
        if os.path.exists(path) and os.path.getsize(path) > 1000:
            time.sleep(0.2)
            return path
        time.sleep(0.1)
    return None


def main():
    args = parse_args(__doc__, 5877)
    fails = []

    def note(name, ok, detail=""):
        print("  %-58s %s" % (name, "ok" if ok else "FAIL  " + detail))
        if not ok:
            fails.append("%s -- %s" % (name, detail))

    def text_becomes(db, want, seconds=3.0):
        got = ""
        deadline = time.time() + seconds
        while time.time() < deadline:
            got = db.send("SCOREFEED TEXT")
            if got.endswith(want):
                return True, got
            time.sleep(0.1)
        return False, got

    with Deckboy(args, prefix="deckboy-score-") as db:
        db.send("MASTERVOL 0")
        print("check: live scores in a lower third, from a simulated scoreboard")
        print()
        db.send("DECK 1")
        db.send("PATTERN ADD smpte-bars")
        db.send("TAKE")
        db.send("DECKADD")
        db.send("DECK 2")
        db.send("LOWERTHIRD")
        db.send("SELECT LAST")
        db.send("LOWERTEXT " + TITLE)
        db.send("LOWERSUB " + SUB)
        look = db.send("TEXTCUE LOOK scoreboard")
        note("the Scoreboard look takes the fields too", look.startswith("OK"), look)

        ok, got = text_becomes(db, "LIONS  -  BEARS|Q", 1.0)
        note("with no feed, the fields are empty", ok, got)

        # 1. A file, Sportzcast-style JSON keys.
        feed = os.path.join(db.root, "scoreboard.json")
        write(feed, sportzcast(21, 14, "12:34", 2))
        reply = db.send("SCOREFEED FILE " + feed)
        note("SCOREFEED FILE answers OK", reply.startswith("OK"), reply)
        ok, got = text_becomes(db, "LIONS 21 - 14 BEARS|Q2 12:34")
        note("the lower third fills from the file", ok, got)
        write(feed, sportzcast(28, 14, "09:58", 2))
        ok, got = text_becomes(db, "LIONS 28 - 14 BEARS|Q2 09:58")
        note("a new score in the file reaches the lower third", ok, got)
        write(feed, "")
        time.sleep(0.8)
        got = db.send("SCOREFEED TEXT")
        note("an empty file mid-write keeps the last scores", got.endswith("LIONS 28 - 14 BEARS|Q2 09:58"), got)
        # A nonempty prefix is no more a complete snapshot than an empty one.
        for damaged in ('{"HomeScore":"99","AwayScore":', '<score><HomeScore>99</HomeScore>',
                        'HomeScore,AwayScore,Clock,Period\n99,14', 'Name,Text\nHome Score,99\nAway Score,\"'):
            write(feed, damaged)
            time.sleep(0.8)
            got = db.send("SCOREFEED TEXT")
            note("a partial document keeps the last scores (" + damaged[:12] + ")",
                 got.endswith("LIONS 28 - 14 BEARS|Q2 09:58"), got)
        write(feed, sportzcast(99, 99, "00:00", 4) + " " * 1048576)
        time.sleep(0.8)
        got = db.send("SCOREFEED TEXT")
        note("an oversized feed is refused, not truncated", got.endswith("LIONS 28 - 14 BEARS|Q2 09:58"), got)
        write(feed, sportzcast(35, 14, "08:22", 2))
        ok, got = text_becomes(db, "LIONS 35 - 14 BEARS|Q2 08:22")
        note("a complete snapshot after an invalid one is accepted", ok, got)

        # 2. XML elements, then ScoreSight's CSV.
        xml = os.path.join(db.root, "scoreboard.xml")
        write(xml, "<?xml version=\"1.0\"?><scoreboard><HomeScore>3</HomeScore>"
                   "<VisitorScore>1</VisitorScore><Clock>05:00</Clock><Period>3</Period></scoreboard>")
        db.send("SCOREFEED FILE " + xml)
        ok, got = text_becomes(db, "LIONS 3 - 1 BEARS|Q3 05:00")
        note("XML from a file (Visitor stands for Away)", ok, got)
        csv = os.path.join(db.root, "scoresight.csv")
        write(csv, "Name,Text,State,X,Y,Width,Height\r\nTime,0:52,SameNoChange,843.6,663.0,359.1,207.1\r\n"
                   "Home Score,35,SameNoChange,525.9,638.4,214.6,175.2\r\n"
                   "Away Score,33,SameNoChange,1050.2,638.4,214.6,175.2\r\nPeriod,4,SameNoChange,1,1,1,1\r\n")
        db.send("SCOREFEED FILE " + csv)
        ok, got = text_becomes(db, "LIONS 35 - 33 BEARS|Q4 0:52")
        note("ScoreSight's CSV (Time stands for Clock)", ok, got)

        # 3. A web address, ScoreSight's /json.
        board = Board()
        try:
            board.fields.update({"Home Score": "2", "Away Score": "1", "Time": "71:10", "Period": "2"})
            reply = db.send("SCOREFEED URL http://127.0.0.1:%d/json" % board.port)
            note("SCOREFEED URL answers OK", reply.startswith("OK"), reply)
            ok, got = text_becomes(db, "LIONS 2 - 1 BEARS|Q2 71:10")
            note("the lower third fills from a web address", ok, got)
            board.fields["Home Score"] = "3"
            ok, got = text_becomes(db, "LIONS 3 - 1 BEARS|Q2 71:10")
            note("a goal on the web address reaches the lower third", ok, got)
        finally:
            board.stop()
        time.sleep(1.5)
        got = db.send("SCOREFEED TEXT")
        note("when the address stops answering, the last scores stay", got.endswith("LIONS 3 - 1 BEARS|Q2 71:10"), got)
        status = db.send("SCOREFEED STATUS")
        note("STATUS says the address is not answering", "state=ok" not in status, status)

        # 4. SET over the feed, then CLEAR.
        db.send("SCOREFEED SET Away_Score 2")
        ok, got = text_becomes(db, "LIONS 3 - 2 BEARS|Q2 71:10")
        note("SCOREFEED SET puts a value over the feed's", ok, got)
        db.send("SCOREFEED CLEAR")
        ok, got = text_becomes(db, "LIONS 3 - 1 BEARS|Q2 71:10")
        note("SCOREFEED CLEAR goes back to the feed's", ok, got)
        note("SCOREFEED URL refuses a file path", db.send("SCOREFEED URL /tmp/x").startswith("ERR"))

        # A response started by the previous URL must never go on air after
        # a new source is selected. The new board answers a little later to
        # expose the old result even if it would otherwise only flash briefly.
        old_board, new_board = Board(), Board()
        try:
            old_board.fields["Home Score"] = "99"
            old_board.delay = 0.8
            new_board.fields.update({"Home Score": "8", "Away Score": "2", "Time": "06:30", "Period": "3"})
            new_board.delay = 1.2
            db.send("SCOREFEED URL http://127.0.0.1:%d/json" % old_board.port)
            note("the old address has a response pending", old_board.requested.wait(2.0))
            db.send("SCOREFEED URL http://127.0.0.1:%d/json" % new_board.port)
            leaked = False
            got = ""
            deadline = time.time() + 5.0
            while time.time() < deadline:
                got = db.send("SCOREFEED TEXT")
                leaked |= "LIONS 99 -" in got
                if got.endswith("LIONS 8 - 2 BEARS|Q3 06:30"):
                    break
                time.sleep(0.05)
            note("a delayed old URL cannot overwrite the new feed", not leaked, got)
            note("the new URL's values reach the desk", got.endswith("LIONS 8 - 2 BEARS|Q3 06:30"), got)
        finally:
            old_board.stop()
            new_board.stop()

        # 5. The saved show keeps where the feed comes from.
        db.send("SCOREFEED FILE " + feed)
        db.send("SAVE")
        time.sleep(0.5)
        saved = open(db.show, encoding="utf-8").read()
        note("the saved show keeps the feed's source", ("score_feed\t" + feed) in saved)

        # 6. On the programme: the lower third's pixels follow the score.
        write(feed, sportzcast(7, 0, "14:00", 1))
        text_becomes(db, "LIONS 7 - 0 BEARS|Q1 14:00")
        db.send("DECK 2")
        db.send("SELECT LAST")
        db.send("VIDEO OUTPUT ASSIGN")
        db.send("TAKE")
        db.send("OUTPUT ON")
        time.sleep(1.5)
        before = output_frame(db, "before")
        if before is None:
            print("  (the output drew no frame here, so the programme half was not checked:")
            print("   an output needs a window, e.g. under xvfb-run)")
        else:
            write(feed, sportzcast(14, 0, "11:20", 1))
            text_becomes(db, "LIONS 14 - 0 BEARS|Q1 11:20")
            time.sleep(0.5)
            after = output_frame(db, "after")
            changed = 0
            if after:
                changed = sum(1 for x, y in zip(band(before), band(after)) if abs(x - y) > 24)
            note("the programme's lower third changes with the score", changed > 200, "%d bytes changed" % changed)
            if os.environ.get("SCORE_FEED_STILL"):
                subprocess.run(["ffmpeg", "-y", "-v", "error", "-i", after, os.environ["SCORE_FEED_STILL"]],
                               capture_output=True)
                print("  still:", os.environ["SCORE_FEED_STILL"])

    return finish("live scores in a lower third", fails)


if __name__ == "__main__":
    sys.exit(main())
