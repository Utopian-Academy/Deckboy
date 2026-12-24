#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Pocket over NDI: the library the operator adds, and what goes out.

NDI's own library is not here, so a stand-in (tools/fake_ndi.cpp) takes its
place and writes down what Pocket hands it. A desktop Pocket in a folder of
its own, with a red clip that plays a tone:

- with no library, NDI ON says so and nothing is sent;
- a file that is not a library is refused, and nothing is kept, even if
  another NDI library could be found by the system loader;
- the stand-in is taken: copied into Pocket's own folder, read only, loaded;
- a wrong replacement, or a candidate that fails final initialization, does
  not lose the working library; a valid replacement takes its place;
- NDI ON makes a sender named after the phone; with no receiver connected
  nothing is read back or sent;
- with a receiver, pictures go out at 1280x720 RGBX at the program's rate,
  red in the middle, with the tone as 48 kHz stereo sound;
- BLACK sends black; SIZE 1080 sends 1920x1080;
- a backup that has not taken over sends black and silence;
- the receiver's tally shows on the phone;
- picture and sound leave in step: on a cut from black and silence to white
  and a tone, both reach NDI as close together as the engine holds them on
  the phone (two of the clip's frames) plus one of the phone's frames for
  the read-back, every time alike;
- NAME renames the source; OFF destroys the sender and sending stops;
- after a restart the library and NDI ON are still there.

    SDL_RENDER_DRIVER=software xvfb-run -a python3 tools/check_pocket_ndi.py --pocket build/linux/deckboy-pocket
"""
import argparse
import os
import re
import shutil
import stat
import subprocess
import sys
import tempfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
from check_pocket_backup import Pocket, fields  # noqa: E402

fails = []


def note(name, ok, info=""):
    print("  %-62s %s" % (name, "ok" if ok else "FAIL  " + str(info)), flush=True)
    if not ok:
        fails.append(name)


def ndi(pocket):
    return fields(pocket.send("NDI STATUS"))


def lines(log, kind):
    if not log.exists():
        return []
    return [l.split() for l in log.read_text().splitlines() if l.startswith(kind + " ") or l == kind]


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--pocket", default=str(ROOT / "build/linux/deckboy-pocket"))
    ap.add_argument("--pocket-port", type=int, default=5853)
    args = ap.parse_args()
    work = Path(tempfile.mkdtemp(prefix="deckboy-pocket-ndi-"))
    fake = work / "libfake_ndi.so"
    include = str(ROOT / "native/extras/ndi-sdk/include")
    subprocess.run(["g++", "-shared", "-fPIC", "-O1", "-I", include,
                    str(ROOT / "tools/fake_ndi.cpp"), "-o", str(fake)], check=True)
    # A same-architecture ELF is not necessarily the NDI runtime. Put a valid
    # stand-in in the normal search path to catch a false-positive fallback.
    fallback = work / "fallback"
    fallback.mkdir()
    shutil.copyfile(fake, fallback / "libndi.so")
    old_ld = os.environ.get("LD_LIBRARY_PATH")
    os.environ["LD_LIBRARY_PATH"] = str(fallback) + (os.pathsep + old_ld if old_ld else "")
    truncated = work / "truncated.so"
    truncated.write_bytes(fake.read_bytes()[:64])  # right ELF header, dlopen must fail
    wrong = work / "not-ndi.so"
    subprocess.run(["g++", "-shared", "-fPIC", "-x", "c++", "-", "-o", str(wrong)],
                   input='extern "C" int not_ndi() { return 1; }', text=True, check=True)
    fake_source = (ROOT / "tools/fake_ndi.cpp").read_text()
    fake2 = work / "libreplacement.so"
    subprocess.run(["g++", "-shared", "-fPIC", "-O1", "-I", include, "-x", "c++", "-", "-o", str(fake2)],
                   input=fake_source.replace("Fake NDI 6.0 (test)", "Fake NDI 6.1 (replacement)"),
                   text=True, check=True)
    failed_final = work / "libfail-final.so"
    final_source = '#include <dlfcn.h>\n' + fake_source.replace(
        "PROCESSINGNDILIB_API bool NDIlib_initialize(void) { return true; }",
        """PROCESSINGNDILIB_API bool NDIlib_initialize(void) {
  Dl_info info {};
  return dladdr(reinterpret_cast<void*>(&NDIlib_initialize), &info) && info.dli_fname &&
         std::string(info.dli_fname).find(".part") != std::string::npos;
}""")
    subprocess.run(["g++", "-shared", "-fPIC", "-O1", "-I", include, "-x", "c++", "-",
                    "-ldl", "-o", str(failed_final)], input=final_source, text=True, check=True)
    log = work / "ndi.log"
    (work / "ndi.log.connections").write_text("0")
    (work / "ndi.log.tally").write_text("")
    os.environ["FAKE_NDI_LOG"] = str(log)
    home = work / "pocket"
    (home / "media").mkdir(parents=True)
    subprocess.run(["ffmpeg", "-y", "-v", "error", "-f", "lavfi", "-i", "color=c=red:s=320x180:r=25:d=120",
                    "-f", "lavfi", "-i", "sine=f=440:r=48000:d=120", "-c:v", "libx264", "-pix_fmt", "yuv420p",
                    "-c:a", "aac", "-shortest", str(home / "media" / "red.mp4")], check=True)
    subprocess.run(["ffmpeg", "-y", "-v", "error", "-f", "lavfi", "-i", "color=c=black:s=320x180:r=30:d=4",
                    "-f", "lavfi", "-i", "aevalsrc='if(gt(t,2),0.5*sin(2*PI*1000*t),0)':d=4:s=48000",
                    "-vf", "geq=lum='if(gt(T,2),255,0)':cb=128:cr=128", "-c:v", "libx264", "-pix_fmt", "yuv420p",
                    "-c:a", "aac", "-ac", "2", "-shortest", str(home / "media" / "cut.mp4")], check=True)
    print("check: Pocket over NDI\n")
    pocket = Pocket(Path(args.pocket).resolve(), home, args.pocket_port)
    try:
        st = ndi(pocket)
        note("no library at first", st.get("library") == "no", st)
        reply = pocket.send("NDI ON")
        note("NDI ON without a library says so", reply.startswith("ERR") and "library" in reply.lower(), reply)
        junk = work / "not-a-library.so"
        junk.write_text("this is a text file, not NDI's library\n" * 4)
        reply = pocket.send(f"NDI LIBRARY {junk}")
        note("a file that is not a library is refused, nothing kept", reply.startswith("ERR") and ndi(pocket).get("library") == "no", reply)
        reply = pocket.send(f"NDI LIBRARY {truncated}")
        note("truncated ELF cannot fall back to the system library",
             reply.startswith("ERR") and ndi(pocket).get("library") == "no", reply)
        reply = pocket.send(f"NDI LIBRARY {fake}")
        st = ndi(pocket)
        note("the library is taken and loaded", reply.startswith("OK") and st.get("library") == "yes" and "Fake NDI" in st.get("version", ""),
             (reply, st))
        kept = list((home / "state" / "ndi").glob("libndi.so"))
        note("copied into Pocket's own folder, read only", len(kept) == 1 and not (kept[0].stat().st_mode & stat.S_IWUSR), kept)
        cues = re.findall(r'CUE (\d+) kind=\S+ end=\S+ name="red"', pocket.send("STATUS"))
        pocket.send("TAKE " + (cues[0] if cues else "1"))
        reply = pocket.send("NDI ON")
        time.sleep(2.0)
        made = lines(log, "C")
        note("NDI ON makes a sender named after the phone", reply.startswith("OK") and made and "Deckboy Pocket" in " ".join(made[-1]), made)
        note("no receiver: nothing read back or sent", not lines(log, "V") and not lines(log, "A"), len(lines(log, "V")))

        (work / "ndi.log.connections").write_text("1")
        time.sleep(3.0)
        v = lines(log, "V")
        a = lines(log, "A")
        fps = float(pocket.status()["deck"].get("fps", "1"))
        note("a receiver: pictures go out", len(v) >= 3, len(v))
        last = v[-1] if v else []
        note("at 1280x720, RGBX, the program's rate", last[1:7] == ["1280", "720", "RGBX", "5120", "60000", "1000"], last)
        note("red in the middle", last and int(last[7]) > 200 and int(last[8]) < 40 and int(last[9]) < 40, last)
        note("as fast as the phone draws (within a frame a tick)", len(v) >= 0.5 * fps * 2.5, "%d in 3 s at %.0f fps" % (len(v), fps))
        note("with the tone, 48 kHz stereo", a and a[-1][1:3] == ["48000", "2"] and max(int(x[4]) for x in a) > 1000,
             a[-1] if a else None)

        # The operator can choose the wrong shared library while sending NDI.
        # Both validation failure and failure after replacing the pathname
        # must keep the old copy and restore the live sender.
        installed = home / "state" / "ndi" / "libndi.so"
        for candidate, label in ((wrong, "wrong library"), (failed_final, "failed final initialization")):
            old_contents = installed.read_bytes()
            reply = pocket.send(f"NDI LIBRARY {candidate}")
            time.sleep(.75)
            st = ndi(pocket)
            note(label + " leaves the working sender and file intact",
                 reply.startswith("ERR") and st.get("on") == "yes" and st.get("library") == "yes" and
                 installed.exists() and installed.read_bytes() == old_contents and
                 not (installed.stat().st_mode & stat.S_IWUSR), (reply, st))
        reply = pocket.send(f"NDI LIBRARY {fake2}")
        time.sleep(.75)
        st = ndi(pocket)
        note("a valid replacement is installed read-only and sending",
             reply.startswith("OK") and st.get("on") == "yes" and "replacement" in st.get("version", "") and
             installed.read_bytes() == fake2.read_bytes() and not (installed.stat().st_mode & stat.S_IWUSR) and
             list(installed.parent.iterdir()) == [installed], (reply, st))

        pocket.send("BLACK ON")
        time.sleep(1.5)
        v = lines(log, "V")
        note("BLACK sends black", v and v[-1][7:10] == ["0", "0", "0"], v[-1] if v else None)
        pocket.send("BLACK OFF")
        pocket.send("NDI SIZE 1080")
        time.sleep(1.5)
        v = lines(log, "V")
        note("SIZE 1080 sends 1920x1080", v and v[-1][1:3] == ["1920", "1080"], v[-1] if v else None)
        pocket.send("NDI SIZE 720")

        # A backup that has not taken over: dark and silent on NDI too.
        pocket.send("SYNC FOLLOW 127.0.0.1:9 BACKUP")
        time.sleep(1.5)
        mark = len(lines(log, "A"))
        time.sleep(1.5)
        v = lines(log, "V")
        a = lines(log, "A")[mark:]
        note("a dark backup sends black", v and v[-1][7:10] == ["0", "0", "0"], v[-1] if v else None)
        note("and silence", a and max(int(x[4]) for x in a) == 0, [x[4] for x in a[-3:]])
        pocket.send("SYNC STOP")
        pocket.send("SYNC FOLLOW 127.0.0.1:9 OUTPUT")
        pocket.send("SYNC STOP")

        (work / "ndi.log.tally").write_text("program")
        time.sleep(1.0)
        st = ndi(pocket)
        note("the receiver's tally shows on the phone", st.get("tally") == "program" and st.get("receivers") == "1", st)

        # Lip sync over NDI: a clip that cuts from black and silence to white
        # and a tone at 2 s. The first white picture and the first sound
        # handed to NDI must arrive within two of the phone's frames (a frame
        # is as late as a picture can be; a card's one-frame flash would be
        # missed by a slow CPU renderer, a cut is not).
        pocket.send("NDI SIZE NATIVE")
        cut = [k for k, name in re.findall(r'CUE (\d+) kind=\S+ end=\S+ name="([^"]*)"', pocket.send("STATUS")) if name == "cut"]
        offsets = []
        for _ in range(4):
            pocket.send("TAKE " + (cut[0] if cut else "1"))
            start = len(log.read_text().splitlines())
            time.sleep(3.5)
            rows = [l.split() for l in log.read_text().splitlines()[start:]]
            pics = [r for r in rows if r[0] == "V" and len(r) >= 12]
            dark = next((k for k, r in enumerate(pics) if int(r[10]) < 40), None)   # the clip's black start
            white = next((int(r[11]) for r in pics[dark:] if int(r[10]) > 128), None) if dark is not None else None
            sound = next((int(r[6]) - (int(r[3]) - int(r[5])) * 1e9 / int(r[1]) for r in rows
                          if r[0] == "A" and len(r) >= 7 and int(r[5]) >= 0), None)
            if white and sound:
                offsets.append((sound - white) / 1e6)
        offsets.sort()
        median = offsets[len(offsets) // 2] if offsets else None
        frame_ms = 1000.0 / max(1.0, float(pocket.status()["deck"].get("fps", "60")))
        # The engine holds a clip's picture within two of ITS frames of the
        # sound (here 30 fps), on the phone's own screen as on NDI; reading
        # the picture back adds at most one of the phone's frames.
        bound = 2 * 1000.0 / 30 + frame_ms + 10
        note("picture and sound leave NDI as in step as the phone plays them",
             len(offsets) >= 3 and abs(median) <= bound and max(offsets) - min(offsets) <= frame_ms + 20,
             "%d cuts, sound %s ms after the picture (each: %s), within %.0f ms, phone frames of %.0f ms"
             % (len(offsets), "%+.0f" % median if median is not None else "-", ", ".join("%+.0f" % o for o in offsets), bound, frame_ms))
        print("    (sound %s ms after the picture on NDI)" % ("%+.0f" % median if median is not None else "-"))
        pocket.send("TAKE " + (cues[0] if cues else "1"))
        pocket.send("NDI SIZE 720")

        reply = pocket.send("NDI NAME Stage left phone")
        time.sleep(1.0)
        made = lines(log, "C")
        note("NAME renames the source", reply.startswith("OK") and made and " ".join(made[-1][1:]) == "Stage left phone", made[-1:])

        destroyed = len(lines(log, "D"))
        reply = pocket.send("NDI OFF")
        time.sleep(0.5)
        count = len(lines(log, "V"))
        time.sleep(1.5)
        # The replacement tests have already destroyed other senders. This
        # OFF must destroy its own sender, not pass on an earlier log entry.
        note("OFF destroys the sender and sending stops", reply.startswith("OK") and len(lines(log, "D")) == destroyed + 1 and
             len(lines(log, "V")) == count, (reply, destroyed, len(lines(log, "D")), count, len(lines(log, "V"))))
        pocket.send("NDI ON")
        time.sleep(0.5)
    finally:
        pocket.close()
    pocket = Pocket(Path(args.pocket).resolve(), home, args.pocket_port)
    try:
        time.sleep(2.0)
        st = ndi(pocket)
        note("after a restart: the library and NDI ON are still there",
             st.get("library") == "yes" and st.get("on") == "yes" and st.get("name") == "Stage left phone" and
             "replacement" in st.get("version", ""), st)
        reply = pocket.send("NDI REMOVE")
        note("REMOVE takes the library away", reply.startswith("OK") and ndi(pocket).get("library") == "no", reply)
    finally:
        pocket.close()
    print("\n" + ("all passed" if not fails else "%d failed: %s" % (len(fails), ", ".join(fails))))
    if fails:
        print("work folder kept:", work)
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
