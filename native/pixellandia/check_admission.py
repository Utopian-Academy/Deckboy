#!/usr/bin/env python3
"""MANUAL full app integration acceptance; isolated fixture only, never operator show.

Requires a built opt-in Deckboy and the separate Pixellandia executable and
session-gate helper from the exact same tree. Do not run on a production desk.
Linux: xvfb-run -a python3 native/pixellandia/check_admission.py --deckboy ... --game ... --gate-helper ... --confirm-isolated-machine
This file is not enabled in default CI, and no full-app execution was performed
in the source-only qualification.
"""
import argparse
import hashlib
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
from example_show_runtime import Runtime

def files_at(root):
    return {str(p.relative_to(root)): hashlib.sha256(p.read_bytes()).hexdigest()
            for p in root.rglob("*") if p.is_file()}

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("deckboy", "game", "gate-helper"):
        parser.add_argument("--" + name, type=Path, required=True)
    parser.add_argument("--confirm-isolated-machine", action="store_true",
        help="all real/legacy Desk sessions closed; test machine only")
    args = parser.parse_args()
    if not args.confirm_isolated_machine:
        parser.error("explicitly confirm this is an isolated test machine")
    deck, game, helper = (args.deckboy.resolve(), args.game.resolve(), args.gate_helper.resolve())
    if not all(p.is_file() for p in (deck, game, helper)):
        parser.error("exact opt-in app, game and gate helper executables required")
    with tempfile.TemporaryDirectory(prefix="pixellandia-admission-") as work:
        root = Path(work)
        shutil.copytree(ROOT / "data/demos/starter-pack", root/"show")
        show = root/"show"/"02-running-a-show.deckboy"
        game_env = dict(os.environ, SDL_VIDEODRIVER="offscreen", SDL_AUDIODRIVER="dummy")
        # Fixture game process refuses while *actual* isolated Desk is open.
        prefix = root/"blocked-game"
        with Runtime(deck, root/"desk", show) as db:
            db.commands("OUTPUT ON", "SELECT 2", "TAKE")
            before = db.saved()
            assert "DECK 1 " in db.send("STATUS")
            result = subprocess.run([str(game), "--self-test", str(prefix), "--data-dir", str(ROOT / "data")],
                env=game_env, capture_output=True, text=True, timeout=15)
            assert result.returncode==2, result.stderr
            assert not list(root.glob("blocked-game*")), "game began despite Desk ownership"
            assert db.saved()==before, "blocked game changed project"
            assert "DECK 1 " in db.send("STATUS"), "Desk stopped responding"
        # After the Desk has closed, genuine game/calibration self-test runs,
        # writing only its own explicitly supplied temporary fixture paths.
        before = files_at(root/"show")
        result = subprocess.run([str(game), "--self-test", str(root/"game"), "--data-dir", str(ROOT / "data")],
            env=game_env, capture_output=True, text=True, timeout=30)
        assert result.returncode==0, result.stderr
        assert before==files_at(root/"show"), "game changed a show/asset"
        assert (root/"game-room.pixroom").is_file()
        # Simulate the identical exclusive game gate while the actual Desk
        # entrypoint tries to start, including --allow-multi-instance.
        holder = subprocess.Popen([str(helper), "game", "--production-path"],
            stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
        try:
            assert holder.stdout.readline().strip()=="READY"
            isolated_state=root/"denied-state"
            isolated_state.mkdir()
            env = dict(os.environ, DECKBOY_ROOT=str(root/"denied-root"),
                       DECKBOY_STATE_DIR=str(isolated_state), DECKBOY_PROJECT=str(show),
                       DECKBOY_HIDE_WINDOWS="1", SDL_AUDIODRIVER="dummy")
            result = subprocess.run([str(deck), "--allow-multi-instance", str(show)],
                env=env, capture_output=True, text=True, timeout=15)
            assert result.returncode==2, "Desk did not refuse active game gate"
            assert before==files_at(root/"show"), "denied Desk altered a show/asset"
            # Any state/log path created by the preexisting crash-handler
            # startup must be separately diagnosed; no show/desk settings.
            assert not list(isolated_state.glob("*.deckboy"))
        finally:
            holder.stdin.close()
            try:
                assert holder.wait(timeout=5)==0
            except subprocess.TimeoutExpired:
                holder.kill()
                holder.wait(timeout=5)
                raise
        # Reopen after exclusive gate closed to prove no stale ownership block.
        with Runtime(deck, root/"desk-reopened", show) as db:
            assert "DECK 1 " in db.send("STATUS")
        print("PASS actual opt-in Desk/game exclusion and fixture show isolation across launch/close")
if __name__ == "__main__":
    main()
