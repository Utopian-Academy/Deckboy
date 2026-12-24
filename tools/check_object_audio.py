#!/usr/bin/env python3
"""Object audio: a cue placed in the room the named outputs make, and moved.

A tone cue at -18 dBFS plays on a playlist patched to two named pairs on one
eight-channel interface, FRONT on outs 1-2 and REAR on 3-4: a square room.
Turning the cue's object on lays the speakers out (the first pair in front,
the second behind, each with its left on the left) and then each speaker
plays the tone by how near it is: the level on every out is checked against
the same sum worked out here (distance-based amplitude panning, the power
adding up to one), as the cue stands in front, in a back corner, at the end
of a glide across the room, spread wide, and back off again on the patch's own
pairs. The place survives a save, and pressing in the inspector's room moves
the cue to where it was pressed.

What the playlist hands the interface is recorded by the engine itself
(DECKBOY_PATCH_CAPTURE), as check_audio_patch.py explains.

    py -3 tools/check_object_audio.py --exe build/windows/Release/Deckboy.exe
"""
import argparse
import math
import re
import shutil
import socket
import struct
import sys
import tempfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
from example_show_runtime import Runtime  # noqa: E402
from check_audio_patch import read_capture, channel_samples, tone_db, patch_file  # noqa: E402

TONE = 1000.0
LEVEL = -18.0
fails = []


def note(name, ok, info=""):
    print("  %-66s %s" % (name, "ok" if ok else "FAIL  " + str(info)), flush=True)
    if not ok:
        fails.append(name)


# The same sums as native/core/object_audio.hpp.
def gains(speakers, at, spread=0.0, room=(10.0, 10.0)):
    hx, hy = room[0] / 2, room[1] / 2
    blur = (0.15 + spread * 1.2) * (hx + hy) / 2
    g = [1.0 / math.sqrt(((sx - at[0]) * hx) ** 2 + ((sy - at[1]) * hy) ** 2 + blur * blur) for sx, sy in speakers]
    scale = 1.0 / math.sqrt(sum(v * v for v in g))
    return [v * scale for v in g]


def expected_db(speakers, at, spread=0.0, room=(10.0, 10.0)):
    """Each out's level for a centred tone (both sides the same); a speaker
    that is None is out of the room and gets nothing."""
    live = [i for i, sp in enumerate(speakers) if sp is not None]
    speakers_live = [speakers[i] for i in live]
    clamp = lambda v: max(-1.0, min(1.0, v))
    side_scale = 0.70710678 + (1 - 0.70710678) * spread
    total = [0.0] * len(speakers)
    for side in (0, 1):
        point = (clamp(at[0] + (-spread if side == 0 else spread)), clamp(at[1]))
        for i, g in zip(live, gains(speakers_live, point, spread, room)):
            total[i] += g * side_scale
    return [LEVEL + 20 * math.log10(t) if t > 1e-9 else -200.0 for t in total]


def layout(pairs):
    """Where a layout puts that many pairs: as core/object_audio.hpp does."""
    at = lambda deg: (math.sin(math.radians(deg)) * 0.9, math.cos(math.radians(deg)) * 0.9)
    out = []
    for i in range(pairs):
        angle = 30.0 if i == 0 else 30.0 + 120.0 * i / max(1, pairs - 1)
        out += [at(-angle), at(angle)]
    return out


def osc(port, address, *floats):
    """One OSC message of floats, by UDP to the control port."""
    def pad(b):
        return b + b"\0" * (4 - len(b) % 4)
    packet = pad(address.encode()) + pad(("," + "f" * len(floats)).encode())
    packet += b"".join(struct.pack(">f", v) for v in floats)
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sock:
        sock.sendto(packet, ("127.0.0.1", port))


def biggest_step(folder, mark, seconds):
    """The largest change from one sample to the next on outs 1-4: a gain that
    steps instead of gliding shows here as a jump far bigger than the tone's own."""
    path = patch_file(folder, 1)
    channels, _, per = channel_samples(path, b"DBPC", 2, mark, seconds)
    worst = 0.0
    for c in range(min(4, channels)):
        x = per[c]
        worst = max([worst] + [abs(x[i] - x[i - 1]) for i in range(1, len(x))])
    return worst


def expected_delays(speakers, at, room=(10.0, 10.0), rate=48000):
    """Each speaker's delay in samples: its extra distance from the cue over the
    nearest speaker's, at 343 metres a second."""
    hx, hy = room[0] / 2, room[1] / 2
    metres = [math.hypot((sx - at[0]) * hx, (sy - at[1]) * hy) for sx, sy in speakers]
    return [round((m - min(metres)) / 343.0 * rate) for m in metres]


def onsets(folder, mark, seconds=1.0):
    """Where each of outs 1-4 first reaches a quarter of its own loudest: the
    same tone scaled on every out, so the onsets differ by the delays alone."""
    path = patch_file(folder, 1)
    channels, _, per = channel_samples(path, b"DBPC", 2, mark, seconds)
    out = []
    for c in range(min(4, channels)):
        x = per[c]
        peak = max((abs(v) for v in x), default=0.0)
        out.append(next((i for i, v in enumerate(x) if peak > 0 and abs(v) >= 0.25 * peak), -1))
    return out


def levels(folder, mark, seconds=0.8):
    path = patch_file(folder, 1)
    channels, rate, _ = read_capture(path, b"DBPC", 2)
    if not channels:
        return []
    _, _, per = channel_samples(path, b"DBPC", 2, mark, seconds)
    return [tone_db(per[c], rate, TONE) for c in range(min(4, channels))]


def size(folder):
    path = patch_file(folder, 1)
    return path.stat().st_size if path.exists() else 12


def close(got, want, tolerance=0.6):
    return len(got) == len(want) and all(
        (w < -60 and g < -60) or abs(g - w) <= tolerance for g, w in zip(got, want))


def fmt(values):
    return " ".join("%6.1f" % v for v in values)


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--exe", default=str(ROOT / "build/windows/Release/Deckboy.exe"))
    ap.add_argument("--picture", help="keep a picture of the inspector's room here (.bmp)")
    args = ap.parse_args()
    exe = Path(args.exe).resolve()
    print("check: object audio\n")

    work = Path(tempfile.mkdtemp(prefix="deckboy-object-"))
    shutil.copytree(ROOT / "data/demos/starter-pack", work / "show")
    show = work / "show" / "01-picture-on-screen.deckboy"
    wide = {"DECKBOY_TEST_DEVICE_CHANNELS": "8", "SDL_AUDIO_CHANNELS": "8"}

    def ask(db, line):
        reply = db.send(line)
        reply = reply[3:] if reply.startswith("OK ") else reply
        verb = line.split()[0] + ": "
        return reply[len(verb):] if reply.startswith(verb) else reply

    def refused(db, line):
        try:
            db.send(line)
            return ""
        except RuntimeError as error:
            return str(error)

    with Runtime(exe, work / "run", show, env=wide) as db:
        db.send("TONECUE")
        db.send("SELECT LAST")
        why = refused(db, "OBJECT ON")
        note("no named outputs: OBJECT ON is refused, and says why", "no named outputs" in why, why)
        for line in ("OUTPUTS ADD FRONT CH 1-2", "OUTPUTS ADD REAR CH 3-4"):
            db.send(line)
        reply = ask(db, "OBJECT ON")
        print("    " + reply)
        note("on, out of the patch: it says the playlist has no room", "not in the patch" in reply, reply)
        db.send("PATCH 1 FRONT 0")
        db.send("PATCH 1 REAR 0")
        speakers = ask(db, "SPEAKER")
        print("    " + speakers)
        note("the first object on laid the speakers out, each left on the left",
             speakers == "FRONT: L -45,78 R 45,78 | REAR: L -45,-78 R 45,-78 | room 10 x 10 m, delays on", speakers)
        reply = ask(db, "OBJECT")
        note("and the cue stands in the middle of four speakers", reply == "on at 0,0 spread 0, 4 speakers", reply)
        why = refused(db, "SPEAKER NOBODY AT 0 0")
        note("a speaker that is not an output is refused", "no output called NOBODY" in why, why)
        why = refused(db, "SPEAKER FRONT AT 10")
        note("so is a point with one number", "a pair takes" in why, why)
        ask(db, "SPEAKER FRONT AT 0 100")
        reply = ask(db, "SPEAKER")
        note("one point for a pair: its two speakers either side of it",
             reply.startswith("FRONT: L -20,100 R 20,100"), reply)
        ask(db, "SPEAKER LAYOUT")
        reply = ask(db, "SPEAKER")
        note("LAYOUT puts every output back round the room", reply == speakers, reply)
        ask(db, "OBJECT AT 0 100")
        time.sleep(1.5)                       # the autosave

    room = layout(2)                     # FRONT L, FRONT R, REAR L, REAR R
    folder = work / "patch"
    folder.mkdir()
    env = dict(wide, DECKBOY_PATCH_CAPTURE=str(folder))
    with Runtime(exe, work / "run2", show, env=env) as db:
        time.sleep(0.8)
        reply = ask(db, "OBJECT")
        note("the place came back with the show", reply == "on at 0,100 spread 0, 4 speakers", reply)
        note("and so did the speakers", ask(db, "SPEAKER") == "FRONT: L -45,78 R 45,78 | REAR: L -45,-78 R 45,-78 | room 10 x 10 m, delays on")
        db.send("TAKE")
        time.sleep(1.2)

        def measure(label, at, spread=0.0, settle=0.3):
            mark = size(folder)
            time.sleep(settle + 0.9)
            got = levels(folder, mark + int(settle * 48000) * 2 * 8)
            want = expected_db(room, at, spread)
            print("    %-28s got %s\n    %-28s want %s" % (label, fmt(got), "", fmt(want)))
            return got, want

        got, want = measure("front centre", (0.0, 1.0))
        note("in front: each out at the room's sum for it", close(got, want), (got, want))
        note("the front pair louder than the back", len(got) == 4 and min(got[0], got[1]) > max(got[2], got[3]) + 3)

        route = db.send("PATCH ROUTE 1")
        note("the engine reports its object gains on all four outs",
             all(cell in route for cell in ("0:1=", "0:2=", "0:3=", "0:4=")), route)

        ask(db, "OBJECT AT -100 -100")
        got, want = measure("back left", (-1.0, -1.0))
        note("in the back left corner: REAR L loudest, FRONT R least",
             close(got, want) and got[2] == max(got) and got[1] == min(got), (got, want))

        reply = ask(db, "OBJECT AT 100 -100 2")
        note("a glide says where it is going", "gliding to 100,-100" in reply, reply)
        time.sleep(1.0)
        middle = ask(db, "OBJECT")
        m = re.match(r"on at (-?\d+),(-?\d+)", middle)
        note("halfway through, it is between the two corners",
             bool(m) and -60 < int(m.group(1)) < 60 and int(m.group(2)) == -100, middle)
        time.sleep(1.6)
        reply = ask(db, "OBJECT")
        note("and it lands, and stops", reply == "on at 100,-100 spread 0, 4 speakers", reply)
        got, want = measure("back right, after the glide", (1.0, -1.0))
        note("there, REAR R loudest", close(got, want) and got[3] == max(got), (got, want))

        ask(db, "OBJECT SPREAD 100")
        got, want = measure("back right, spread 100", (1.0, -1.0), 1.0)
        note("spread wide, every speaker plays it, nearly evenly",
             close(got, want) and max(got) - min(got) < 5.0, (got, want))
        ask(db, "OBJECT SPREAD 0")

        # A jump across the room in one go: the gains glide over a buffer, so
        # no sample steps by more than a 1 kHz tone at -18 dBFS moves on its own
        # (about 0.017 a sample); a gain that stepped would jump by ~0.07.
        ask(db, "OBJECT AT -100 100")
        time.sleep(0.6)
        mark = size(folder)
        ask(db, "OBJECT AT 100 -100")
        time.sleep(0.8)
        step = biggest_step(folder, mark, 0.6)
        note("a jump across the room does not click (largest sample step %.4f)" % step, step < 0.025, step)

        # A room twice as wide as it is deep.
        ask(db, "SPEAKER ROOM 20 10")
        ask(db, "OBJECT AT 0 50")
        got, want = measure("wide room, front middle", (0.0, 0.5), 0.0, 0.3)
        want = expected_db(room, (0.0, 0.5), 0.0, (20.0, 10.0))
        print("    %-28s want %s (20 x 10 m)" % ("", fmt(want)))
        note("in a 20 x 10 m room each out is at that room's sum", close(got, want), (got, want))
        ask(db, "SPEAKER ROOM 10 10")

        # ADM-OSC: object 1 is the cue playing on playlist 1.
        osc(db.port, "/adm/obj/1/xyz", -0.5, -0.5, 0.0)
        time.sleep(0.4)
        reply = ask(db, "OBJECT PLAYLIST 1")
        note("ADM-OSC /adm/obj/1/xyz places playlist 1's cue", reply.startswith("on at -50,-50"), reply)
        osc(db.port, "/adm/obj/1/aed", -90.0, 0.0, 1.0)
        time.sleep(0.4)
        reply = ask(db, "OBJECT PLAYLIST 1")
        note("and /aed by direction: -90 degrees is the right wall", reply.startswith("on at 100,0"), reply)
        for i in range(60):                    # a tracker at 100 Hz
            osc(db.port, "/adm/obj/1/x", -1.0 + i / 30.0)
            time.sleep(0.01)
        time.sleep(0.3)
        reply = ask(db, "OBJECT PLAYLIST 1")
        note("a tracker's stream lands where it stopped", reply.startswith("on at 97,0"), reply)
        got, want = measure("after the tracker", (0.9667, 0.0))
        note("and the sound is there", close(got, want), (got, want))

        # A speaker's interface goes missing mid-show: the others share the cue.
        ask(db, "OBJECT AT 0 0")
        db.send("OUTPUTS SET REAR DEVICE No Such Interface")
        time.sleep(1.2)
        got, want = measure("rear interface missing", (0.0, 0.0))
        want = expected_db([room[0], room[1], None, None], (0.0, 0.0))
        print("    %-28s want %s (front only)" % ("", fmt(want)))
        note("a speaker gone: the front pair carries it all, at the same total", close(got, want), (got, want))
        db.send("OUTPUTS SET REAR DEVICE")
        time.sleep(1.2)
        got, want = measure("rear back", (0.0, 0.0))
        note("and back when it returns", close(got, want), (got, want))

        # A word is not the middle of the room.
        for line in ("OBJECT AT left 50", "OBJECT SPREAD wide", "OBJECT X nan", "SPEAKER FRONT AT 10 up", "SPEAKER ROOM big 10"):
            why = refused(db, line)
            note("refused, and it says why: " + line, "number" in why or "metres" in why, why)
        note("...and nothing moved", ask(db, "OBJECT PLAYLIST 1").startswith("on at 0,0"), ask(db, "OBJECT PLAYLIST 1"))

        # Undo takes back edits, not a move a tracker made since.
        db.send("RENAME first name")
        ask(db, "OBJECT AT 0 0")
        db.send("PATTERN ADD smpte-bars")
        ask(db, "OBJECT PLAYLIST 1 AT 70 30")
        db.send("UNDO")
        time.sleep(0.3)
        reply = ask(db, "OBJECT PLAYLIST 1")
        note("Undo of an edit leaves a sound where a tracker moved it", reply.startswith("on at 70,30"), reply)
        ask(db, "OBJECT PLAYLIST 1 AT 0 0")

        # Each speaker in its own time: the cue on the front left, the tone
        # started from silence, and the outs' onsets apart by the extra paths.
        ask(db, "OBJECT AT -100 100")
        db.send("STOP")
        time.sleep(0.8)
        mark = size(folder)
        db.send("TAKE")
        time.sleep(1.4)
        got = onsets(folder, mark, 1.2)
        want = expected_delays(room, (-1.0, 1.0))
        rel = [g - got[0] for g in got] if len(got) == 4 and min(got) >= 0 else got
        print("    delays (samples)             got %s want %s" % (rel, want))
        note("each speaker plays behind the nearest by its extra distance (within 2 samples)",
             len(rel) == 4 and all(abs(a - b) <= 2 for a, b in zip(rel, want)) and max(want) > 200, (rel, want))
        reply = db.send("PATCH ROUTE 1")
        print("    " + reply)
        said = [int(m) for m in re.findall(r"delay 0:\d=(\d+)", reply)]
        note("the engine reports the same delays", said == [w for w in want if w > 0], (said, want))

        # A move with the delays on: each crossfades, so still no click.
        ask(db, "OBJECT AT -100 100")
        time.sleep(0.4)
        mark = size(folder)
        ask(db, "OBJECT AT 100 -100")
        time.sleep(0.8)
        step = biggest_step(folder, mark, 0.6)
        note("a jump with the delays crossfading does not click (largest step %.4f)" % step, step < 0.025, step)

        # Off: level alone, every out starts together.
        reply = ask(db, "SPEAKER DELAY OFF")
        note("SPEAKER DELAY OFF says so", reply.endswith("delays off"), reply)
        ask(db, "OBJECT AT -100 100")
        db.send("STOP")
        time.sleep(0.8)
        mark = size(folder)
        db.send("TAKE")
        time.sleep(1.4)
        got = onsets(folder, mark, 1.2)
        note("with the delays off every out starts on the same sample",
             len(got) == 4 and min(got) >= 0 and max(got) - min(got) <= 1, got)
        ask(db, "SPEAKER DELAY ON")

        ask(db, "OBJECT OFF")
        got, _ = measure("off", (0.0, 0.0))
        note("off: the patch's own pairs again, both at -18",
             len(got) == 4 and all(abs(v - LEVEL) <= 0.5 for v in got), got)

        # The inspector's room: press in it, and the cue goes there. On the
        # show's first clip, whose inspector has an AUDIO section.
        db.send("SELECT 2")                  # "A clip", the show's first video
        ask(db, "OBJECT ON")
        ask(db, "OBJECT AT 0 0")
        time.sleep(0.5)
        # The inspector scrolled until the whole room is on screen.
        status = db.send("STATUS")
        wm = re.search(r"desk_window=(\d+)x(\d+)", status)
        win_w, win_h = (int(wm.group(1)), int(wm.group(2))) if wm else (2400, 1350)
        pm = None
        for attempt in range(30):
            if attempt == 1 and ask(db, "OBJECT PAD").endswith(" 0x0"):
                db.send("SECTION AUDIO")         # folded on this desk: open it
                time.sleep(0.3)
            pad = ask(db, "OBJECT PAD")
            pm = re.match(r"(-?\d+),(-?\d+) (\d+)x(\d+)", pad)
            if pm and int(pm.group(3)) > 0 and 0 < int(pm.group(2)) and \
                    int(pm.group(2)) + int(pm.group(4)) < win_h * 0.78:
                break
            db.send("WHEEL %d %d -2" % (int(win_w * 0.88), int(win_h * 0.6)))
            time.sleep(0.25)
        if pm and int(pm.group(3)) > 0:
            x, y, w, h = (int(v) for v in pm.groups())
            db.send("CLICK %d %d" % (x + w * 3 // 4, y + h // 4))
            time.sleep(0.3)
            reply = ask(db, "OBJECT")
            m = re.match(r"on at (-?\d+),(-?\d+)", reply)
            note("a press in the inspector's room moves the cue there (front right)",
                 bool(m) and 40 <= int(m.group(1)) <= 60 and 40 <= int(m.group(2)) <= 60, reply)
            db.send("UNDO")
            time.sleep(0.3)
            reply = ask(db, "OBJECT")
            note("and Undo takes that drag back", reply.startswith("on at 0,0"), reply)
            db.send("REDO")
            time.sleep(0.3)
            if args.picture:
                db.send("UISNAP " + str(Path(args.picture).resolve()))
        else:
            note("the inspector drew the room", False, pad)

    print("\n%s" % ("all passed" if not fails else "%d failed: %s" % (len(fails), "; ".join(fails))))
    if not fails:
        shutil.rmtree(work, ignore_errors=True)
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
