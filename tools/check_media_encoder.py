#!/usr/bin/env python3
"""The media encoder in the real app: what happens to a cue when its file is
converted, and that nothing bad ever takes the place of something good.

  1. A clip that breaks off half way is refused, says why, and its cue keeps
     its file. (The encoder used to take ffmpeg's half file as a success.)
  2. Two clips with the same name in different folders make two files. (The
     second used to overwrite the first, and both cues played it.)
  3. A clip that is on air when its copy is ready plays on; the cue changes
     when it stops.
  4. ENCODEBACK puts the original back, the way back is saved with the show,
     and undo works.
  5. A job keeps the settings it was queued with.
  6. A sound file, a GIF or a folder of pictures never takes a video cue's
     place.
  7. The watched folder converts what lands in it, once, across a restart.
  8. The verbs a control surface already uses answer as they did.
  9. A datamosh copy still arrives beside the original.

The decisions themselves have their own checks: tools/media_encode_check.cpp
(no ffmpeg) and tools/check_encode_formats.py (every format, awkward clips).

    python tools/check_media_encoder.py --exe build/linux/Deckboy
"""

import glob
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time

from deckboy_harness import Deckboy, find_ffmpeg, finish, parse_args


def main():
    args = parse_args(__doc__, 5871)
    fails, notes = [], []

    def note(name, ok, info=""):
        print("  %-72s %s" % (name, "ok" if ok else "FAIL  " + str(info)[:600]), flush=True)
        if not ok:
            fails.append("%s -- %s" % (name, str(info)[:300]))
        return ok

    ffmpeg = find_ffmpeg(args.exe, args.ffmpeg)
    if not ffmpeg:
        print("no ffmpeg: this check needs one")
        return 1
    ffprobe = os.path.join(os.path.dirname(ffmpeg), "ffprobe" + (".exe" if ffmpeg.endswith(".exe") else ""))
    os.environ.setdefault("SDL_AUDIO_DRIVER", "dummy")
    print("check: the media encoder")

    clips = tempfile.mkdtemp(prefix="deckboy-encoder-clips-")

    def make(name, source, seconds, *extra):
        path = os.path.join(clips, name)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        subprocess.run([ffmpeg, "-v", "error", "-y", "-f", "lavfi", "-i", source, "-f", "lavfi", "-i",
                        "sine=f=440:d=%s" % seconds, "-t", str(seconds), "-pix_fmt", "yuv420p", "-c:a", "aac"]
                       + list(extra) + [path], check=True)
        return path

    x264 = ("-c:v", "libx264", "-preset", "veryfast", "-crf", "20")
    first = make("one/clip.mp4", "testsrc2=s=640x360:r=25", 3, *x264)
    second = make("two/clip.mp4", "smptebars=s=640x360:r=25", 3, *x264)
    longer = make("onair.mp4", "testsrc2=s=640x360:r=30", 40, *x264)
    whole = make("whole.ts", "testsrc2=s=640x360:r=25", 12, *x264)
    # Promises 12 s and holds 5: an MP4 whose index is at the front, cut off.
    fast = os.path.join(clips, "fast.mp4")
    subprocess.run([ffmpeg, "-v", "error", "-y", "-i", whole, "-c", "copy", "-movflags", "+faststart", fast], check=True)
    broken = os.path.join(clips, "broken.mp4")
    data = open(fast, "rb").read()
    open(broken, "wb").write(data[:int(len(data) * 0.45)])

    def show_of(app):
        return open(app.show, encoding="utf-8", errors="replace").read() if os.path.exists(app.show) else ""

    def drained(app, seconds=90):
        end = time.monotonic() + seconds
        while time.monotonic() < end:
            reply = app.send("STATUS ENCODER")
            if "jobs=0" in reply:
                return reply
            time.sleep(0.25)
        return app.send("STATUS ENCODER")

    def until(what, seconds=15):
        end = time.monotonic() + seconds
        while time.monotonic() < end:
            if what():
                return True
            time.sleep(0.25)
        return bool(what())

    def cue_paths(app):
        """The show's cue records that name a video, in order."""
        out = []
        for line in show_of(app).splitlines():
            if not line.startswith("cue\t"):
                continue
            for field in line.split("\t"):
                if re.search(r"\.(mp4|mov|ts|mkv|webm)$", field):
                    out.append(field.replace("\\\\", "\\"))
                    break
        return out

    def ready(app, count):
        return until(lambda: "probes=0" in app.send("DROPTEST") and "cues=%d" % count in app.send("DROPTEST"), 30)

    def select(app, n):
        app.send("SELECT %d" % n)

    order = [first, second, longer, broken]
    imports = []
    for clip in order:
        imports += ["--import", clip]
    with Deckboy(args, prefix="deckboy-encoder-", extra_args=imports) as app:
        note("0 the clips are loaded", ready(app, 4), app.send("DROPTEST"))
        time.sleep(1)
        paths = lambda: cue_paths(app)
        note("0 the show names them", until(lambda: len(paths()) >= 4), paths())
        names = [os.path.relpath(p, clips) if p.startswith(clips) else p for p in paths()]

        # 1. The broken one.
        select(app, 4)
        note("1 ENCODE is taken", app.send("ENCODE").startswith("OK"))
        reply = drained(app)
        note("1 a clip that breaks off is not a success", "DONE ok=0" in reply, reply)
        note("1 and the reason is said in words", re.search(r'ok=0 .*reason="[^"]{12,}"', reply) is not None, reply)
        notes.append("the broken clip: " + (re.findall(r'reason="([^"]*)"', reply) or ["?"])[0])
        time.sleep(2)
        note("1 its cue keeps its file", any(p.endswith("broken.mp4") and "_converted" not in p for p in paths()), paths())
        made = glob.glob(os.path.join(app.root, "**", "_converted", "*"), recursive=True) + \
            glob.glob(os.path.join(app.root, "**", "_converted", ".*"), recursive=True)
        note("1 and nothing of it is left on the drive", not made, made)

        # 2. Two of one name, and 5: the size is changed after the first is queued.
        app.send("ENCODEPAUSE")
        app.send("ENCODEGOAL play")
        select(app, 1)
        app.send("ENCODE")
        app.send("ENCODESET size 320x180")
        select(app, 2)
        app.send("ENCODE")
        app.send("ENCODESET size source")
        queued = app.send("STATUS ENCODER")
        note("2 both are in the queue", "jobs=2" in queued and queued.count("JOB state=queued") == 2, queued)
        app.send("ENCODEPAUSE")
        reply = drained(app)
        files = re.findall(r'ok=1 cue=(\w+) name="[^"]*" file="([^"]*)"', reply)
        note("2 two files, two names", len(files) >= 2 and files[0][1] != files[1][1], reply)
        note("2 each cue has its own", until(lambda: len({p for p in paths() if "_converted" in p}) == 2), paths())
        if len(files) >= 2:
            sizes = []
            for _, f in files[:2]:
                out = subprocess.run([ffprobe, "-v", "error", "-select_streams", "v", "-show_entries", "stream=width,height",
                                      "-of", "csv=p=0", f], capture_output=True, text=True).stdout.strip()
                sizes.append(out)
            note("5 each job kept the settings it was queued with", sizes == ["320,180", "640,360"], sizes)

        # 4. The way back.
        select(app, 1)
        note("4 ENCODEBACK is taken", app.send("ENCODEBACK").startswith("OK"))
        note("4 the first cue has its original again", until(lambda: paths() and paths()[0].endswith(os.path.join("one", "clip.mp4"))), paths())
        note("4 the copy is kept", bool(files) and all(os.path.exists(f) for _, f in files))
        note("4 the other cue's way back is saved with the show", "cue_original\t" in show_of(app))
        reply = app.send("ENCODEBACK")
        note("4 a cue on its original says so", "ERR" in reply and "original" in reply, reply)
        app.send("UNDO")
        note("4 undo gives the copy back", until(lambda: paths() and "_converted" in paths()[0]), paths())

        # 4b. A converted cue is converted again from its first file: cue 2 plays
        # a 320x180 copy, and what is made from it now has all 640x360.
        select(app, 2)
        app.send("ENCODE")
        reply = drained(app)
        again = re.search(r'ok=1 cue=copy name="[^"]*" file="([^"]*)"', reply)
        size = again and subprocess.run([ffprobe, "-v", "error", "-select_streams", "v", "-show_entries", "stream=width,height",
                                         "-of", "csv=p=0", again.group(1)], capture_output=True, text=True).stdout.strip()
        note("4 a copy that must play smoothly was timed here", re.search(r" plays=\d+\.\d", reply) is not None, reply)
        note("4 a copy is never made from a copy", size == "640,360", "%s\n%s" % (size, reply))
        note("4 and the way back still leads to the first file",
             until(lambda: "cue_original\t" in show_of(app) and os.path.join("two", "clip.mp4") in show_of(app).replace("\\\\", "\\")),
             [line for line in show_of(app).splitlines() if line.startswith("cue_original")])

        # 3. On air.
        select(app, 3)
        app.send("TAKE")
        note("3 the long clip is on air", until(lambda: app.status("DECK 1", "state") in ("PLAY", "PLAYING", "play", "playing") or
                                                (app.status("DECK 1", "pos") or "00:00.0") != "00:00.0", 10), app.send("STATUS"))
        app.send("ENCODE")
        reply = drained(app)
        waiting = re.search(r"DONE ok=1 cue=(\w+)", reply)
        note("3 the copy is ready and waits", waiting and waiting.group(1) == "waiting", reply)
        note("3 the cue still names the file that is playing", paths()[2].endswith("onair.mp4") and "_converted" not in paths()[2], paths())
        app.send("STOP")
        note("3 off air, it changes", until(lambda: "DONE ok=1 cue=copy" in app.send("STATUS ENCODER") and "_converted" in paths()[2]), app.send("STATUS ENCODER"))

        # 6. Things that are not a video cue.
        before = paths()
        select(app, 4)
        select(app, 1)
        for fmt in ("wav", "gif", "png_seq"):
            if "ERR" in app.send("ENCODEFORMAT " + fmt):
                notes.append("this ffmpeg has no " + fmt)
                continue
            app.send("ENCODE")
            reply = drained(app)
            note("6 %s is made" % fmt, "DONE ok=1 cue=none" in reply.split("\n")[1], reply)
        time.sleep(2)
        note("6 and no cue took one", paths() == before, "%s / %s" % (before, paths()))

        # 9. Datamosh.
        app.send("ENCODEPRESET datamosh")
        app.send("ENCODE")
        reply = drained(app)
        mosh = re.search(r'ok=1 cue=none name="[^"]*" file="([^"]*_mosh[^"]*)"', reply)
        note("9 a datamosh copy lands beside the original", mosh is not None, reply)
        note("9 and the cue keeps its file and knows the copy",
             until(lambda: paths() == before and mosh and os.path.basename(mosh.group(1)) in show_of(app)), paths())

        # 8. What control surfaces send.
        for verb in ("ENCODEPRESET delivery", "ENCODEPRESET proxy", "ENCODEPRESET match", "ENCODEFORMAT h264",
                     "ENCODEGOAL editor", "ENCODESET quality 80", "ENCODESET fps 25", "ENCODEGOAL play"):
            reply = app.send(verb)
            note("8 %s" % verb, reply.startswith("OK"), reply)
        for verb in ("ENCODEPRESET nonsense", "ENCODEFORMAT nonsense", "ENCODEGOAL nonsense", "ENCODESET size 9",
                     "ENCODESET dir /tmp"):
            reply = app.send(verb)
            note("8 %s is refused" % verb, "ERR" in reply, reply)
        note("8 STATUS ENCODER starts as it did",
             re.match(r"DECKBOY_0.01 encoder jobs=\d+ concurrency=\d+ paused=(on|off)", app.send("STATUS ENCODER")) is not None)

    # 10. The page itself, by its buttons.
    with Deckboy(args, prefix="deckboy-encoder-page-", extra_args=["--import", first, "--import", second, "--settings", "5"]) as app:
        ready(app, 2)

        def press(tip):
            """Click the page's button with this tip; the pointer goes where it is drawn."""
            def once():
                hit = re.search(r"at (-?\d+),(-?\d+) (\d+)x(\d+)", app.send("PRESS " + tip))
                app.send("PRESS OFF")
                if not hit:
                    return False
                x, y, w, h = map(int, hit.groups())
                return "ERR" not in app.send("CLICK %d %d" % (x + w // 2, y + h // 2))
            ok = until(once, 10)
            time.sleep(0.3)
            return ok

        def pick(tip, down=0):
            """Open a dropdown and take the choice this many rows below the one it is on."""
            ok = press(tip)
            for _ in range(down):
                app.send("KEY DOWN")
            app.send("KEY RETURN")
            time.sleep(0.3)
            return ok

        now = lambda: app.send("ENCODESET")
        note("10 COMPARE makes one large picture, and back", press("COMPARE") and press("SIDE BY SIDE") and press("COMPARE") and press("SIDE BY SIDE"))
        note("10 the job cards set the job", press("ProRes, full quality, all sound tracks") and "goal=editor" in now(), now())
        note("10 a dropdown sets its setting", pick("Quality", 4) and "rate=quality;quality=85" in now(), now())
        note("10 the output's size is offered first", pick("Size", 1) and re.search(r"size=\d{3,}x\d{3,}", now()), now())
        pick("PRESETS")
        app.send("TYPE Festival wall")
        app.send("KEY RETURN")
        kept = now()
        press("The easiest file for any computer to play")
        note("10 another job clears nothing you saved", "goal=play" in now(), now())
        note("10 a preset comes back by name", app.send("ENCODEPRESET Festival wall").startswith("OK") and now() == kept, "%s / %s" % (kept, now()))
        kept_file = os.path.join(os.path.dirname(app.show), "encoder-settings.deckboy")
        note("10 and is saved on this computer", os.path.exists(kept_file) and "Festival wall" in open(kept_file, encoding="utf-8").read())
        app.send("ENCODEGOAL play")
        press("ONLY THIS CLIP")
        pick("Frame rate", 2)
        note("10 a clip's own settings are its own", "fps=source" in now(), now())
        press("CONVERT THIS CLIP")
        reply = drained(app)
        made = re.search(r'ok=1 cue=copy name="[^"]*" file="([^"]*)"', reply)
        rate = subprocess.run([ffprobe, "-v", "error", "-select_streams", "v", "-show_entries", "stream=r_frame_rate", "-of",
                               "csv=p=0", made.group(1)], capture_output=True, text=True).stdout.strip() if made else ""
        note("10 CONVERT THIS CLIP uses them", rate == "24/1", "%s / %s" % (rate, reply))
        press("DONE")
        note("10 one tap goes back", press("The cue goes back to its first file; the copy is kept") and
             until(lambda: "cue=original" in app.send("STATUS ENCODER")), app.send("STATUS ENCODER"))

    # 7. A watched folder, from the settings file, over two launches.
    watched = os.path.join(clips, "watched")
    os.makedirs(watched)
    env_root = tempfile.mkdtemp(prefix="deckboy-encoder-watch-")
    settings = "watch\t%s\tgoal=small;after=file\n" % watched.replace("\\", "\\\\")
    done = os.path.join(watched, "_converted")
    listing = lambda: sorted(f for f in (os.listdir(done) if os.path.isdir(done) else []) if not f.startswith("."))

    class Watching(Deckboy):
        def __enter__(self):
            state = os.path.dirname(self.show)
            with open(os.path.join(state, "encoder-settings.deckboy"), "w", encoding="utf-8") as out:
                out.write(settings)
            return super().__enter__()

    with Watching(args, prefix="deckboy-encoder-watch-") as app:
        shutil.copy(first, os.path.join(watched, "lands.mp4"))
        note("7 what lands in a watched folder is converted", until(lambda: listing() == ["lands.mp4"], 40), listing())
        note("7 and adds no cue", "cues=0" in app.send("DROPTEST"), app.send("DROPTEST"))
    with Watching(args, prefix="deckboy-encoder-watch-") as app:
        time.sleep(8)
        note("7 a restart does not make it again", listing() == ["lands.mp4"], listing())
    shutil.rmtree(env_root, ignore_errors=True)
    if not fails:
        shutil.rmtree(clips, ignore_errors=True)
    return finish("the media encoder", fails, notes)


if __name__ == "__main__":
    sys.exit(main())
