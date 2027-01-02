#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Commission Art-Net pixel source against a linked Deckboy executable.

Uses only loopback UDP, an isolated hidden Desk and actual OUTSNAP images.
This is an acceptance fixture; native parser tests cannot substitute for it.
"""
import argparse
from contextlib import nullcontext
from pathlib import Path
import socket
import struct
import tempfile
import time

from example_show_runtime import Runtime

BLACK = ((0, 0, 0),) * 4
COLORS = ((255, 0, 0), (0, 255, 0), (0, 0, 255), (255, 255, 255))
WHITE = ((255, 255, 255),) * 4
ROUTE = "ARTNET PIXELS SET 127.0.0.1 2 2 10 1 RGB LINEAR UNSYNC"


def packet(universe, sequence, slots):
    return (b"Art-Net\0" + struct.pack("<H", 0x5000) + struct.pack(">H", 14)
            + bytes((sequence, 0, universe & 255, universe >> 8))
            + struct.pack(">H", len(slots)) + bytes(slots))


def send_pixels(port, universe, sequence, slots, sender="127.0.0.1"):
    with socket.socket(type=socket.SOCK_DGRAM) as sock:
        sock.bind((sender, 0))
        sock.sendto(packet(universe, sequence, slots), ("127.0.0.1", port))


def check_status(db, expected):
    deadline = time.monotonic() + 5
    while time.monotonic() < deadline:
        result = db.send("ARTNET PIXELS STATUS")
        if all(field in result.split() for field in expected.split()):
            return
        time.sleep(.05)
    raise AssertionError(f"expected {expected}, got {result}")


def reject(db, command, reason):
    try:
        db.send(command)
    except RuntimeError as exc:
        if reason.lower() not in str(exc).lower().split("=>", 1)[-1]:
            raise
        return
    raise AssertionError(f"unsafe command succeeded: {command}")


def samples(path):
    data = path.read_bytes()
    assert data[:2] == b"BM" and len(data) >= 54
    offset, = struct.unpack_from("<I", data, 10)
    width, height = struct.unpack_from("<ii", data, 18)
    bits, = struct.unpack_from("<H", data, 28)
    assert width > 0 and height != 0 and bits in (24, 32)
    stride = ((width * bits + 31) // 32) * 4
    out = []
    for fx, fy in ((.375, .25), (.625, .25), (.375, .75), (.625, .75)):
        col, row = int(width * fx), int(abs(height) * fy)
        if height > 0:
            row = height - 1 - row
        start = offset + row * stride + col * (bits // 8)
        b, g, r = data[start:start+3]
        out.append((r, g, b))
    return tuple(out)


def check_picture(db, work, label, expected):
    deadline = time.monotonic() + 8
    while time.monotonic() < deadline:
        actual = samples(db.snapshot(work / (label + ".bmp"), output=True))
        if all(abs(a-b) <= 3 for rgb1,rgb2 in zip(actual, expected)
               for a,b in zip(rgb1,rgb2)):
            print(label, actual, flush=True)
            return
    raise AssertionError(f"{label}: {actual} != {expected}")


def check_cue(db):
    status = db.send("STATUS")
    if not any("selected=2" in line.split() and "active=2" in line.split()
               for line in status.splitlines()):
        raise AssertionError("lighting traffic changed the cue: " + status)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", type=Path, required=True)
    parser.add_argument("--work-dir", type=Path,
                        help="new directory to retain actual snapshots and logs")
    args = parser.parse_args()
    if args.work_dir:
        # Never overwrite a previous show or recording.
        args.work_dir.mkdir(parents=True, exist_ok=False)
    work_context = (nullcontext(str(args.work_dir.resolve())) if args.work_dir
                    else tempfile.TemporaryDirectory(prefix="deckboy-artnet-"))
    with work_context as temp:
        work = Path(temp)
        show = work / "artnet.deckboy"
        show.write_text("title\tArt-Net commissioning\nupdate_check\t0\nui_sounds\t0\n", encoding="utf8")
        env = {"DECKBOY_OUTPUT_RENDERER": "software"}
        with socket.socket(type=socket.SOCK_DGRAM) as probe:
            probe.bind(("127.0.0.1", 0))
            port = probe.getsockname()[1]
        with Runtime(args.exe, work / "desk", show, env=env) as db:
            db.commands(f"ARTNETPORT {port}", "ARTNET ON")
            reject(db, ROUTE, "Turn Art-Net triggers off first")
            db.commands("ARTNET OFF", ROUTE)
            check_status(db, "pixel_mode=on receiver=running triggers=off signal=waiting frames=0")
            db.commands("DECK 1", "PATTERN ADD full-white", "PATTERN ADD artnet-pixels",
                        "SELECT 2", "OUTPUT ON", "VIDEO 640x360", "OUTPUT DECK 1", "TAKE")
            if "scaling=hard" not in db.send("SCALING STATUS"):
                raise AssertionError("new pixel cue must default to discrete fixture cells")
            db.send("SCALING SMOOTH")
            if "scaling=smooth" not in db.send("SCALING STATUS"):
                raise AssertionError("operator cannot choose interpolation")
            db.send("SCALING HARD")
            check_picture(db, work, "waiting", BLACK)
            check_cue(db)
            send_pixels(port, 10, 1, sum(COLORS, ()))
            check_status(db, "frames=1")
            check_picture(db, work, "RGB", COLORS)
            reject(db, "ARTNET ON", "Turn Art-Net pixels off first")
            reject(db, ROUTE.replace("2 2", "65 2"), "Invalid Art-Net pixel mapping")
            send_pixels(port, 11, 2, sum(WHITE, ()))
            send_pixels(port, 10, 2, (255, 255))
            # A second loopback address is supported on Linux and many hosts.
            # If unavailable, report the precise omission rather than silently
            # pretending a packet from the commissioned sender was rejected.
            try:
                send_pixels(port, 10, 2, sum(WHITE, ()), sender="127.0.0.2")
                print("wrong-source UDP sent from 127.0.0.2", flush=True)
            except OSError as exc:
                print(f"wrong-source wire check unavailable: {exc}", flush=True)
            time.sleep(1.2)
            check_status(db, "signal=stale_hold frames=1")
            reject(db, "ARTNET ON", "Turn Art-Net pixels off first")
            check_picture(db, work, "hold", COLORS)
            check_cue(db)
            send_pixels(port, 10, 2, sum(WHITE, ()))
            check_status(db, "frames=2")
            check_picture(db, work, "recover", WHITE)
            check_cue(db)
            db.send(ROUTE.replace("10 1 RGB", "11 1 GRB"))
            check_status(db, "signal=waiting frames=0")
            check_picture(db, work, "remap clears", BLACK)
            send_pixels(port, 11, 1, (0,255,0,255,0,0,0,0,255,255,255,255))
            check_status(db, "frames=1")
            check_picture(db, work, "GRB", COLORS)
            db.send("ARTNET PIXELS OFF")
            check_status(db, "pixel_mode=off")
            send_pixels(port, 11, 2, sum(WHITE, ()))
            check_picture(db, work, "off remains black", BLACK)
            check_cue(db)

            # Re-arm legacy triggers only by an explicit local command.
            # Legacy channel 5 is NEXT, and uses any universe only in legacy mode.
            db.send("SELECT 1")
            send_pixels(port, 123, 1, (0,0,0,0,127,0))
            time.sleep(.2)
            if not any("selected=1" in line.split() for line in db.send("STATUS").splitlines()):
                raise AssertionError("pixel OFF silently re-armed legacy trigger")
            db.send("ARTNET ON")
            send_pixels(port, 123, 1, (0,0,0,0,127,0))
            deadline = time.monotonic()+5
            while time.monotonic()<deadline:
                if any("selected=2" in line.split() for line in db.send("STATUS").splitlines()):
                    break
                time.sleep(.05)
            else:
                raise AssertionError("legacy NEXT did not return after explicit re-arm")
            print("explicit legacy any-universe NEXT recovered", flush=True)
            db.send("ARTNET OFF")

            # Odd first channel alignment: one ignored slot then four RGB cells
            # and an even packet length. Verify real output, not only mapper.
            db.send("ARTNET PIXELS SET 127.0.0.1 2 2 12 2 RGB LINEAR UNSYNC")
            check_status(db, "signal=waiting frames=0")
            send_pixels(port, 12, 1, (127,)+sum(COLORS, ())+(0,))
            check_status(db, "frames=1")
            check_picture(db, work, "offset channel", COLORS)
            check_cue(db)
            # Like a live generator, the source continues receiving and drawing
            # even with its transport paused. STOP must remove the picture;
            # retaking racks the latest complete frame, not the stale one.
            db.send("PAUSE")
            send_pixels(port, 12, 2, (127,)+sum(WHITE, ())+(0,))
            check_status(db, "frames=2")
            check_picture(db, work, "paused live input", WHITE)
            if not any("status=Paused" in line.split() and "active=2" in line.split()
                       for line in db.send("STATUS").splitlines()):
                raise AssertionError("PAUSE did not pause the cue transport")
            db.send("STOP")
            send_pixels(port, 12, 3, (127,)+sum(COLORS, ())+(0,))
            check_status(db, "frames=3")
            check_picture(db, work, "stopped new packet", BLACK)
            db.send("TAKE")
            check_picture(db, work, "retake latest frame", COLORS)
            check_cue(db)
            db.send("ARTNET OFF")
            check_status(db, "pixel_mode=off")
            check_picture(db, work, "legacy off alias black", BLACK)
            if "artnet-pixels" not in db.saved():
                raise AssertionError("pixel source cue failed to persist")
        with Runtime(args.exe, work / "reopen", show, env=env) as db:
            check_status(db, "pixel_mode=off")
            print("reopened: route is intentionally not persisted")
    print("Art-Net Desk commissioning acceptance passed.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
