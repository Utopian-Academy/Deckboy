#!/usr/bin/env python3
"""A beat-delayed TAKE must bind the intended cue, and STOP must cancel it.

Uses the real local transport commands and STATUS JSON, not a GPU/decoder.
"""
import argparse
import json
from pathlib import Path
import sys
import tempfile
import time

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
from example_show_runtime import Runtime  # noqa: E402


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--exe", default=str(ROOT / "build/linux/Deckboy"))
    args = ap.parse_args()
    failures = []

    def check(ok, name, detail=""):
        print(("ok " if ok else "FAIL ") + name + (" " + str(detail) if not ok else ""), flush=True)
        if not ok:
            failures.append(name)

    with tempfile.TemporaryDirectory(prefix="deckboy-quantised-take-") as tmp:
        folder = Path(tmp)
        show = folder / "show.deckboy"
        show.write_text("update_check\t0\nui_sounds\t0\n", encoding="utf8")
        with Runtime(Path(args.exe), folder / "run", show) as db:
            db.commands("PATTERN ADD full-white", "PATTERN ADD full-black", "PATTERN ADD smpte-bars")
            for cue in (1, 2, 3):
                db.commands(f"SELECT {cue}", "STILLDUR 60")
            db.commands("VJ ON", "VJ QUANTISE off", "SELECT 1", "TAKE", "VJ QUANTISE 1")

            def state():
                return json.loads(db.send("STATUS JSON"))["decks"][0]

            def beat_reset():
                # At 60 bpm and 1-bar quantisation the next boundary is four
                # seconds away. Reset the internal clock before each test.
                db.send("VJ BPM 60")
                origin = time.monotonic()
                time.sleep(.3)
                return origin

            def after_beat(origin):
                time.sleep(max(0, origin + 4.5 - time.monotonic()))

            start = beat_reset()
            db.commands("SELECT 2", "TAKE", "SELECT 3")
            interim = state()
            # A fixture that accidentally did an instant take cannot pass.
            check(interim["active"] == 1 and interim["selected"] == 3,
                  "before the beat: cue 1 remains live and cue 3 is inspected", interim)
            after_beat(start)
            landed = state()
            check(landed["active"] == 2 and landed["selected"] == 3,
                  "at the beat: the originally requested cue 2 takes, not cue 3", landed)

            # STOP on a generated picture clears it and reracks its engine,
            # which deliberately reports Paused (MediaEngine::stop). Measure
            # the immediate STOP control first, then assert the beat-held STOP
            # leaves the exact same cue/transport/position rather than taking
            # a different cue. This also covers the original pattern fixture.
            db.commands("VJ QUANTISE off", "SELECT 2", "TAKE", "STOP")
            direct = state()
            check(direct["status"] == "Paused" and direct["active"] == 2 and
                  direct["position"] == "00:00.0", "direct pattern STOP reracks at zero", direct)
            db.send("VJ QUANTISE 1")
            start = beat_reset()
            db.commands("SELECT 3", "TAKE", "STOP")
            after_beat(start)
            pattern_stop = state()
            keys = ("status", "activeCueId", "active", "position")
            check(all(pattern_stop[k] == direct[k] for k in keys),
                  "beat-held pattern STOP matches the direct rerack exactly", pattern_stop)

            # A text cue, like AV media, really enters Stopped on STOP. Keep
            # the strict original Stopped acceptance with this true-stop
            # fixture and assert the original cue wasn't replaced.
            db.commands("VJ QUANTISE off", "TEXTCUE NEW", "TEXTCUE BODY Stop fixture",
                        "SELECT 4", "TAKE", "VJ QUANTISE 1")
            text_live = state()
            check(text_live["active"] == 4 and text_live["status"] == "Playing",
                  "true-stop text fixture is live", text_live)
            start = beat_reset()
            db.commands("SELECT 3", "TAKE", "STOP")
            after_beat(start)
            stopped = state()
            check(stopped["status"] == "Stopped" and stopped["active"] == 4 and
                  stopped["position"] == "00:00.0",
                  "STOP cancels an outstanding beat-held TAKE", stopped)

            # A genuinely stopped deck can still have a beat-held TAKE. A
            # STOP ALL which just skipped that engine would miss it.
            start = beat_reset()
            db.commands("SELECT 1", "TAKE", "STOPALL")
            after_beat(start)
            stopped_all = state()
            check(stopped_all["status"] == "Stopped" and stopped_all["active"] == 4 and
                  stopped_all["position"] == "00:00.0",
                  "STOPALL cancels a queued TAKE even on an already stopped deck", stopped_all)

    print(f"{len(failures)} failures")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
