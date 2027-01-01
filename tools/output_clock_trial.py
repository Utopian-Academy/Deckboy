#!/usr/bin/env python3
"""Why does an output now and then show one picture for two refreshes? (Windows)

WHY THIS EXISTS. On 2027-01-01, on a laptop with its output on a second screen,
Deckboy left out 2 to 7 pictures in 30 s at every rate: an output's present
held the loop for 30 ms, two refreshes, with nothing else late. Such a present
waits for whatever takes the output's frames, so either Windows' compositor
skipped a refresh, or the screen and the compositor run on two clocks. This
runs the same show for half a minute in each of a few ways, traced, and prints
one line for each, so one sitting says which way loses nothing:

  playing       a clip plays on the output, nothing is recorded
  recording     the same, and recorded
  one-frame     recorded, the output queues one frame (DECKBOY_OUTPUT_FRAMES=1)
  three-frames  recorded, the output queues three
  on-top        recorded, the output above every window (DECKBOY_OUTPUT_ON_TOP=1)
  no-desk       recorded, the desk minimized

and, on request (--only):

  flip-fixes    recorded, DECKBOY_OUTPUT_FLIP_FIX=dwm,frame (builds that have it)
  software      recorded, the output drawn by SDL's own software renderer
  output-off    recorded, with no output window up

    python tools/output_clock_trial.py --exe Deckboy.exe [--seconds 30] [--only a,b]

CLOSE EVERY PROGRAM THAT ISN'T NEEDED FIRST: a browser with a video in it takes
turns with the output. What else is on the card is printed at the top.

It takes the output's screen for about five minutes, makes no sound, needs
nothing pressed, and changes no setting of the machine. The traces stay in the
folder it names. It prints the class names of the windows over the output,
never their titles.
"""
import argparse
import json
import os
import re
import subprocess
import sys
import tempfile
import time

import check_loop_seam as seam
import deckboy_testroot
import present_trace_report as report

WAYS = [
    ("playing", False, {}, False),
    ("recording", True, {}, False),
    ("one-frame", True, {"DECKBOY_OUTPUT_FRAMES": "1"}, False),
    ("three-frames", True, {"DECKBOY_OUTPUT_FRAMES": "3"}, False),
    ("on-top", True, {"DECKBOY_OUTPUT_ON_TOP": "1"}, False),
    ("no-desk", True, {}, True),
    ("flip-fixes", True, {"DECKBOY_OUTPUT_FLIP_FIX": "dwm,frame"}, False),
    ("software", True, {"DECKBOY_OUTPUT_RENDERER": "software"}, False),
    ("output-off", True, {}, False),
]
ON_REQUEST = ("flip-fixes", "software", "output-off")


def machine():
    """What about this machine decides whether Windows can flip an output
    straight to its screen. Reads only."""
    if sys.platform != "win32":
        return ["not Windows: only the running of this is tried"]
    import ctypes
    import winreg
    from ctypes import wintypes
    lines = ["Windows build %d" % sys.getwindowsversion().build]
    for path, name, what in (
            (r"SOFTWARE\Microsoft\Windows\Dwm", "OverlayTestMode", "overlays turned off by hand (5 = off)"),
            (r"SYSTEM\CurrentControlSet\Control\GraphicsDrivers", "HwSchMode", "graphics scheduling on the card (2 = on)"),
            (r"SYSTEM\CurrentControlSet\Control\GraphicsDrivers", "DisableOverlays", "overlays turned off in the driver")):
        try:
            with winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE, path) as key:
                value = winreg.QueryValueEx(key, name)[0]
        except OSError:
            value = "not set"
        lines.append("%s: %s" % (what, value))

    class DisplayDevice(ctypes.Structure):
        _fields_ = [("cb", wintypes.DWORD), ("name", wintypes.WCHAR * 32), ("string", wintypes.WCHAR * 128),
                    ("flags", wintypes.DWORD), ("id", wintypes.WCHAR * 128), ("key", wintypes.WCHAR * 128)]

    class DevMode(ctypes.Structure):
        _fields_ = [("device", wintypes.WCHAR * 32), ("spec", wintypes.WORD), ("driver", wintypes.WORD),
                    ("size", wintypes.WORD), ("extra", wintypes.WORD), ("fields", wintypes.DWORD),
                    ("x", wintypes.LONG), ("y", wintypes.LONG), ("turn", wintypes.DWORD), ("fixed", wintypes.DWORD),
                    ("color", ctypes.c_short), ("duplex", ctypes.c_short), ("yres", ctypes.c_short),
                    ("tt", ctypes.c_short), ("collate", ctypes.c_short), ("form", wintypes.WCHAR * 32),
                    ("logpixels", wintypes.WORD), ("bits", wintypes.DWORD), ("width", wintypes.DWORD),
                    ("height", wintypes.DWORD), ("flags", wintypes.DWORD), ("hz", wintypes.DWORD),
                    ("rest", wintypes.DWORD * 8)]

    user32 = ctypes.windll.user32
    index = 0
    while True:
        device = DisplayDevice()
        device.cb = ctypes.sizeof(device)
        if not user32.EnumDisplayDevicesW(None, index, ctypes.byref(device), 0):
            break
        index += 1
        if not device.flags & 1:   # DISPLAY_DEVICE_ATTACHED_TO_DESKTOP
            continue
        mode = DevMode()
        mode.size = ctypes.sizeof(mode)
        user32.EnumDisplaySettingsW(device.name, -1, ctypes.byref(mode))
        lines.append("screen %s: %dx%d at %d Hz, %d bit, at %d,%d, on %s%s"
                     % (device.name[-8:], mode.width, mode.height, mode.hz, mode.bits, mode.x, mode.y, device.string,
                        " (main)" if device.flags & 4 else ""))
    return lines


def nvidia(*query):
    """What NVIDIA's own tool says, or nothing where there is none."""
    try:
        said = subprocess.run(["nvidia-smi", *query], capture_output=True, text=True, timeout=10)
    except (OSError, subprocess.TimeoutExpired):
        return []
    return [line.strip() for line in said.stdout.splitlines() if line.strip()] if said.returncode == 0 else []


def also_drawing():
    """The other programs on the graphics card now, by name only: whatever else
    draws takes turns with the output."""
    if sys.platform != "win32":
        return []
    names = set()
    for line in nvidia("--query-compute-apps=process_name", "--format=csv,noheader"):
        names.add(line.replace("/", "\\").split("\\")[-1])
    for line in nvidia():   # the table names the ones that only draw
        found = re.search(r"\bC?\+?[CG]\b\s+(\S.*?\.exe)", line)
        if found:
            names.add(found.group(1).split("\\")[-1])
    return sorted(n for n in names if n.lower() != "deckboy.exe")


def windows_of(pid):
    """(output window, desk window, class names of what is over the output)."""
    import ctypes
    from ctypes import wintypes
    user32 = ctypes.windll.user32
    found = []

    @ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
    def look(hwnd, _):
        if user32.IsWindowVisible(hwnd):
            owner = wintypes.DWORD()
            user32.GetWindowThreadProcessId(hwnd, ctypes.byref(owner))
            kind = ctypes.create_unicode_buffer(128)
            user32.GetClassNameW(hwnd, kind, 128)
            title = ctypes.create_unicode_buffer(64)
            if owner.value == pid:
                user32.GetWindowTextW(hwnd, title, 64)
            box = wintypes.RECT()
            user32.GetWindowRect(hwnd, ctypes.byref(box))
            found.append((hwnd, owner.value == pid, kind.value, title.value, (box.left, box.top, box.right, box.bottom)))
        return True

    user32.EnumWindows(look, 0)   # from the top down
    output = next((i for i, w in enumerate(found) if w[1] and w[3].startswith("Deckboy Output")), None)
    desk = next((w[0] for w in found if w[1] and w[3] and not w[3].startswith("Deckboy Output")), None)
    over = []
    if output is not None:
        left, top, right, bottom = found[output][4]
        over = [w[2] for w in found[:output]
                if w[4][0] < right and w[4][2] > left and w[4][1] < bottom and w[4][3] > top and w[4][2] > w[4][0]]
    return output is not None, desk, over


def processor_seconds(app):
    """What the app itself has used of the processors so far."""
    if sys.platform != "win32":
        return None
    import ctypes
    times = [ctypes.c_uint64() for _ in range(4)]
    if not ctypes.windll.kernel32.GetProcessTimes(ctypes.c_void_p(int(app._handle)), *[ctypes.byref(t) for t in times]):
        return None
    return (times[2].value + times[3].value) / 1.0e7


def one_way(args, name, record, extra, no_desk, folder, commands=()):
    root = os.path.join(folder, name)
    os.makedirs(os.path.join(root, "data"))
    deckboy_testroot.populate(root)
    clip = os.path.join(folder, "numbers.mkv")
    trace = os.path.join(root, "trace.csv")
    env = dict(os.environ, DECKBOY_ROOT=root, DECKBOY_COMPANION_PORT=str(args.port), DECKBOY_PRESENT_TRACE=trace,
               SDL_AUDIO_DRIVER="dummy", **extra)
    log_path = os.path.join(root, "log.txt")
    over = []
    on_card = None
    with open(log_path, "w") as log:
        app = subprocess.Popen([args.exe, "--import", clip], env=env, cwd=os.path.dirname(args.exe) or ".",
                               stdout=log, stderr=subprocess.STDOUT)
        if extra.get("PROCESSORS") and sys.platform == "win32":
            import ctypes
            ctypes.windll.kernel32.SetProcessAffinityMask(ctypes.c_void_p(int(app._handle)),
                                                          ctypes.c_size_t((1 << int(extra["PROCESSORS"])) - 1))
        try:
            for _ in range(120):
                try:
                    seam.send(args.port, "HELP", timeout=1.0)
                    break
                except OSError:
                    time.sleep(0.5)
            for command in ("OUTPUT ON", "RECFORMAT %dx%d %s" % (seam.WIDTH, seam.HEIGHT, args.rate),
                            "RECCODEC prores_proxy", "SELECT 1", "TAKE", *commands):
                seam.send(args.port, command)
            if sys.platform == "win32":
                import ctypes
                _, desk, over = windows_of(app.pid)
                if no_desk and desk:
                    ctypes.windll.user32.ShowWindow(desk, 6)   # SW_MINIMIZE
            time.sleep(4)
            if name == "output-off":
                seam.send(args.port, "OUTPUT OFF")
            if record:
                seam.send(args.port, "RECORD on")
            used = processor_seconds(app)
            began = time.monotonic()
            clocks = []
            watch = subprocess.Popen([args.card, "--watch", "%.1f" % max(1.0, args.seconds - 1.0)],
                                     stdout=subprocess.PIPE, text=True) if args.card else None
            while time.monotonic() - began < args.seconds:
                time.sleep(min(5.0, max(0.1, args.seconds - (time.monotonic() - began))))
                if sys.platform == "win32":
                    clocks += nvidia("--query-gpu=pstate,clocks.gr,utilization.gpu", "--format=csv,noheader")[:1]
            busy = (processor_seconds(app) - used) / (time.monotonic() - began) if used is not None else None
            if record:
                seam.send(args.port, "RECORD off")
                time.sleep(3)
            if watch:
                try:
                    on_card = json.loads(watch.communicate(timeout=10)[0] or "{}")
                except (ValueError, subprocess.TimeoutExpired):
                    watch.kill()
        finally:
            app.terminate()
            try:
                app.wait(timeout=15)
            except subprocess.TimeoutExpired:
                app.kill()
    with open(trace, encoding="utf-8", errors="replace") as handle:
        read = report.analyse(report.parse(handle))
    with open(os.path.join(root, "trace-report.txt"), "w", encoding="utf-8") as out:
        out.write("\n".join(read["lines"]))
    says = open(log_path, errors="replace").read()
    clock = re.findall(r"present clock: output 1 (.*)", says)
    lost = re.findall(r"recording: (\d+) pictures doubled, (\d+) left out", says)
    output = read["windows"].get("out1", {})
    # The first five seconds hold the output opening and the take.
    late = [at for at in output.get("late", []) if at["t"] > 5.0]
    skipped = [n for at, n in read.get("dwm_skipped", []) if at > 5.0]
    print("%-13s %2d late of %d%s | the compositor skipped %d | its chain repeated %s | %s"
          % (name, len(late), output.get("presents", 0), " | the take left out %s" % lost[-1][1] if lost else "",
             sum(skipped), output.get("repeats", "?"), clock[-1] if clock else "no clock line yet"))
    if late:
        print("              late at " + " ".join("%.1f(%.0f)" % (at["t"], at["gap_ms"]) for at in late[:16]))
    if over:
        print("              over the output: " + ", ".join(sorted(set(over))))
    desk = read["windows"].get("desk", {})
    print("              the output kept %s a second, the desk drew %d%s"
          % ("%.1f" % output["steady_hz"] if output.get("steady_hz") else "?", desk.get("presents", 0),
             "; Deckboy used %.1f processors" % busy if busy is not None else ""))
    if on_card is not None:
        print("              on the card: " + (", ".join("%s %.0f%%" % pair for pair in on_card.items())
                                               or "nothing counted"))
    for line in re.findall(r"(output first on the card.*|compositor at multimedia.*|Output \d+ is missing frames.*)", says):
        print("              it said: " + line.strip())
    if clocks:
        print("              the card: " + " | ".join(clocks))
    sys.stdout.flush()


def settings_of(text):
    """A=1,B=card,compositor: a part with no = belongs to the one before."""
    found = {}
    last = None
    for part in text.split(","):
        if "=" in part:
            last, value = part.split("=", 1)
            found[last] = value
        elif part and last:
            found[last] += "," + part
    return found


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--exe", required=True)
    parser.add_argument("--seconds", type=float, default=30.0)
    parser.add_argument("--rate", default="24")
    parser.add_argument("--port", type=int, default=5621)
    parser.add_argument("--only", default="", help="names, comma separated")
    parser.add_argument("--way", action="append", default=[], metavar="NAME:SETTINGS:COMMANDS",
                        help="one more way, as quiet:DECKBOY_X=1,DECKBOY_Y=2:STOP;MUTE (not recorded; +NAME is;"
                        " PROCESSORS=2 keeps Deckboy to two)")
    parser.add_argument("--card", default="", metavar="LAB", help="deckboy-output-flip-lab, to say who was on the card")
    args = parser.parse_args()
    args.exe = os.path.abspath(args.exe)
    for line in machine():
        print("     | " + line)
    print("     | also drawing on the card: " + (", ".join(also_drawing()) or "nothing that it names"))
    folder = tempfile.mkdtemp(prefix="deckboy-output-clock-")
    seam.build_clip(os.path.join(folder, "numbers.mkv"), args.rate, args.seconds + 15)
    wanted = [n.strip() for n in args.only.split(",") if n.strip()]
    for name, record, extra, no_desk in WAYS:
        if name in wanted or (not wanted and not args.way and name not in ON_REQUEST):
            one_way(args, name, record, extra, no_desk, folder)
    for way in args.way:
        name, settings, commands = (way + "::").split(":")[:3]
        one_way(args, name.lstrip("+"), name.startswith("+"), settings_of(settings),
                False, folder, [one for one in commands.split(";") if one])
    print("traces: " + folder)
    return 0


if __name__ == "__main__":
    sys.exit(main())
