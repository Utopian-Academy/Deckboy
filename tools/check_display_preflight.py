"""Runtime regression for read-only CHECK DISPLAYS on an isolated hidden desk.

Run on a built app; physical duplicate displays require separate rehearsal.
"""
import argparse
import json
from pathlib import Path
import tempfile
from example_show_runtime import Runtime, ROOT


def route_snapshot(db):
    state = json.loads(db.send("STATUS JSON"))
    fields = ("index", "name", "outputId", "type", "hostDeck", "display",
              "enabled", "mirrorSourceOutput", "streamEnabled", "ndiEnabled")
    return [{key: out[key] for key in fields} for out in state["outputs"]]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", default=str(ROOT / "build/windows/Release/Deckboy.exe"))
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="deckboy-display-preflight-") as temp:
        work = Path(temp)
        show = work / "show.deckboy"
        show.write_text("title\tDisplay preflight\nupdate_check\t0\nui_sounds\t0\n",
                        encoding="utf-8")
        with Runtime(args.exe, work / "desk", show) as db:
            before = route_snapshot(db)
            if not before:
                raise RuntimeError("fixture has no outputs")
            for _ in range(3):
                response = db.send("CHECK DISPLAYS")
                if not all(token in response for token in ("displays=", "inspected=", "warnings=")):
                    raise RuntimeError("missing display diagnostics: " + response)
                if route_snapshot(db) != before:
                    raise RuntimeError("read-only CHECK DISPLAYS changed output routing")
            print("read-only CHECK DISPLAYS leaves configured output routes intact")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
