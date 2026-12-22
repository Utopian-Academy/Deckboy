"""The tracker's music mode: a song of clips and sounds, heard, carried on air,
rendered, and show mode left as it was.

WHY THIS EXISTS. James asked on 2026-12-21 for the tracker to do what
PoopTracker does: notes that trigger video clips, and sounds as well, as a
second mode beside the show tracker. Four things have to hold, and none can be
seen from the core's own checks (tools/music_tracker_check.cpp):

  1. Clips and a sound load as instruments and the song plays from them.
  2. A playlist carries the song as its Tracker source: picture AND sound on
     the programme, which is what goes to the outputs.
  3. RENDER writes the song to a file with picture and sound.
  4. Show mode is the tracker it was: the switch back leaves it in show mode
     and the song does not play there.

It also leaves pictures and clips of both modes in --out, so a person can look
at them. Driven over the socket and read back from the replies, the pictures
and the files.

    python tools/check_tracker_music.py --out build/tracker-music
"""

import os
import re
import shutil
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from deckboy_harness import Deckboy, find_ffmpeg, finish, mean_rgb, parse_args  # noqa: E402


def music_status(db):
    reply = db.send("MUSIC")
    return dict(re.findall(r'(\w+)=("[^"]*"|\S+)', reply)), reply


def wait_for(db, test, seconds):
    deadline = time.monotonic() + seconds
    st, reply = music_status(db)
    while time.monotonic() < deadline and not test(st):
        time.sleep(0.25)
        st, reply = music_status(db)
    return st, reply


def wait_file(path, seconds=10.0, min_size=1000):
    deadline = time.monotonic() + seconds
    while time.monotonic() < deadline:
        if os.path.exists(path) and os.path.getsize(path) >= min_size:
            time.sleep(0.2)
            return True
        time.sleep(0.05)
    return False


def snap(db, verb, path):
    if os.path.exists(path):
        os.unlink(path)
    db.send("%s %s" % (verb, path) if verb == "UISNAP" else "%s %s 1" % (verb, path))
    return wait_file(path)


def bmp_rgb(path):
    """Mean colour of a BMP, by its own pixels (24 or 32 bit)."""
    import struct
    data = open(path, "rb").read()
    offset = struct.unpack_from("<I", data, 10)[0]
    width, height = struct.unpack_from("<ii", data, 18)
    bpp = struct.unpack_from("<H", data, 28)[0] // 8
    stride = (width * bpp + 3) & ~3
    height = abs(height)
    total = [0, 0, 0]
    n = 0
    for y in range(0, height, 8):
        row = offset + y * stride
        for x in range(0, width, 8):
            i = row + x * bpp
            total[0] += data[i + 2]
            total[1] += data[i + 1]
            total[2] += data[i]
            n += 1
    return [t / max(1, n) for t in total], width, height


def to_png(bmp):
    """A PNG beside the BMP, for people to look at; the BMP stays for the check."""
    try:
        from PIL import Image
        png = bmp[:-4] + ".png"
        Image.open(bmp).save(png)
        os.unlink(bmp)
        return png
    except Exception as e:  # noqa: BLE001 -- evidence, never the verdict
        print("   (kept %s as BMP: %s)" % (os.path.basename(bmp), e))
        return bmp


def probe(ffmpeg, path):
    """(has video, has audio, seconds, mean volume dB) of a media file."""
    run = subprocess.run([ffmpeg, "-nostdin", "-hide_banner", "-i", path, "-af", "volumedetect",
                          "-f", "null", "-"], capture_output=True, text=True)
    err = run.stderr
    video = re.search(r"Stream #\S+.*Video:", err) is not None
    audio = re.search(r"Stream #\S+.*Audio:", err) is not None
    m = re.search(r"Duration: (\d+):(\d+):([\d.]+)", err)
    seconds = int(m.group(1)) * 3600 + int(m.group(2)) * 60 + float(m.group(3)) if m else 0.0
    v = re.search(r"mean_volume: (-?[\d.]+|-inf) dB", err)
    mean = float(v.group(1)) if v and v.group(1) != "-inf" else -200.0
    return video, audio, seconds, mean


def make_media(ffmpeg, folder):
    """Two clips with a tone each, and a sound alone: a drum-like thump."""
    os.makedirs(folder, exist_ok=True)
    a = os.path.join(folder, "clip-bars.mp4")
    b = os.path.join(folder, "clip-swirl.mp4")
    c = os.path.join(folder, "thump.wav")
    runs = [
        [ffmpeg, "-nostdin", "-loglevel", "error", "-y", "-f", "lavfi", "-i", "testsrc2=s=480x854:r=30:d=2",
         "-f", "lavfi", "-i", "sine=f=262:d=2", "-c:v", "libx264", "-pix_fmt", "yuv420p", "-c:a", "aac",
         "-shortest", a],
        [ffmpeg, "-nostdin", "-loglevel", "error", "-y", "-f", "lavfi",
         "-i", "mandelbrot=s=480x854:r=30,trim=duration=2", "-f", "lavfi", "-i", "sine=f=392:d=2",
         "-c:v", "libx264", "-pix_fmt", "yuv420p", "-c:a", "aac", "-shortest", b],
        [ffmpeg, "-nostdin", "-loglevel", "error", "-y", "-f", "lavfi",
         "-i", "aevalsrc=sin(2*PI*(60+120*exp(-30*t))*t)*exp(-9*t):s=48000:d=0.6", c],
    ]
    for cmd in runs:
        subprocess.run(cmd, check=True)
    return a, b, c


def main():
    args = parse_args(__doc__, 5763)
    out = os.path.abspath(getattr(args, "out", None) or os.environ.get("TRACKER_MUSIC_OUT", "tracker-music"))
    os.makedirs(out, exist_ok=True)
    fails = []
    notes = []

    def note(name, ok, info=""):
        print("  %-60s %s" % (name, "ok" if ok else "FAIL  " + str(info)[:240]), flush=True)
        if not ok:
            fails.append("%s -- %s" % (name, str(info)[:240]))

    ffmpeg = find_ffmpeg(args.exe, args.ffmpeg)
    if not ffmpeg:
        print("no ffmpeg: this check needs one to make its clips and read files back")
        return 1

    with Deckboy(args, prefix="deckboy-tracker-music-") as db:
        print("check: the tracker's music mode, on the desk, on air and in a file")
        print()
        clip_a, clip_b, thump = make_media(ffmpeg, os.path.join(db.root, "media"))

        # SHOW MODE FIRST, as it is today.
        db.send("DASH TRACKER")
        st, reply = music_status(db)
        note("a new show opens in show mode", st.get("mode") == "show", reply)
        time.sleep(0.6)
        path = os.path.join(out, "1-show-mode.bmp")
        note("a picture of the tracker in show mode", snap(db, "UISNAP", path))
        if os.path.exists(path):
            to_png(path)

        # MUSIC MODE: a song of two clips and a sound.
        reply = db.send("TRACKER MODE MUSIC")
        note("TRACKER MODE MUSIC switches it", "music" in reply.lower(), reply)
        db.send("MUSIC NEW")
        db.send("MUSIC TITLE Check song")
        note("three channels", "OK" in db.send("MUSIC CHANNELS 3")[:3])
        db.send("MUSIC BPM 125")
        db.send("MUSIC SPEED 6")
        for f in (clip_a, clip_b, thump):
            reply = db.send("MUSIC INST ADD %s" % f)
            note("instrument from %s" % os.path.basename(f), reply.startswith("OK"), reply)
        reply = db.send("MUSIC INST ADD %s" % os.path.join(db.root, "media", "no-such.mp4"))
        note("a missing file is refused", not reply.startswith("OK"), reply)

        deadline = time.monotonic() + 45
        loaded = ""
        while time.monotonic() < deadline:
            loaded = db.send("MUSIC LOADED")
            if "loaded=3 " in loaded or "failed=" in loaded and "failed=0" not in loaded:
                break
            time.sleep(0.5)
        note("all three instruments are read", "loaded=3 failed=0" in loaded, loaded)

        # 64 rows: a clip on the beat, the other clip off it with a punch, the
        # sound every quarter beat, one invert and one note up an octave.
        cells = []
        for r in range(0, 64, 8):
            cells.append((r, 1, "C-4 01 40 S30" if r % 16 == 0 else "C-4 01 30 ..."))
        for r in range(4, 64, 8):
            cells.append((r, 2, "G-4 02 40 S40" if r != 36 else "C-5 02 40 I01"))
        for r in range(0, 64, 4):
            cells.append((r, 3, "C-4 03 40 ..."))
        bad = 0
        for r, ch, text in cells:
            reply = db.send("MUSIC CELL 00 %02X %d %s" % (r, ch, text))
            if not reply.startswith("OK"):
                bad += 1
                print("   %s -> %s" % (text, reply))
        note("every cell written (%d)" % len(cells), bad == 0, "%d refused" % bad)
        reply = db.send("MUSIC CELL 00 40 1 C-4 01 40 ...")
        note("a row past the pattern is refused", not reply.startswith("OK"), reply)
        reply = db.send("MUSIC CELL 00 00 1 C-4 09 40 ...")
        note("an instrument the song has not got is refused", not reply.startswith("OK"), reply)

        time.sleep(0.6)
        path = os.path.join(out, "2-music-mode-editing.bmp")
        note("a picture of the music tracker", snap(db, "UISNAP", path))
        if os.path.exists(path):
            to_png(path)

        # PLAYING ON THE DESK.
        reply = db.send("MUSIC PLAY")
        note("MUSIC PLAY starts the song", reply.startswith("OK"), reply)
        st, reply = wait_for(db, lambda s: s.get("state") == "song" and s.get("voices", "0") != "0", 5)
        note("the song plays, with voices sounding", st.get("state") == "song" and st.get("voices", "0") != "0",
             reply)
        time.sleep(1.2)
        st2, reply2 = music_status(db)
        note("the song moves on", st2.get("row") not in (None, st.get("row")) or st2.get("order") != st.get("order"),
             "%s / %s" % (reply, reply2))
        path = os.path.join(out, "3-music-mode-playing.bmp")
        note("a picture of it playing", snap(db, "UISNAP", path))
        if os.path.exists(path):
            to_png(path)
        db.send("MUSIC STOP")
        st, reply = wait_for(db, lambda s: s.get("state") == "stopped", 3)
        note("MUSIC STOP stops it", st.get("state") == "stopped", reply)

        # ON AIR: a playlist carries it as the Tracker source.
        db.send("DASH HIDE")
        db.send("DECK 1")
        reply = db.send("PATTERN ADD tracker")
        note("PATTERN ADD tracker makes a Tracker cue", reply.startswith("OK"), reply)
        db.send("SELECT 1")
        db.send("TAKE")
        db.send("OUTPUT SELECT 1")
        db.send("OUTPUT ON")
        db.send("MASTERVOL 80")
        st, reply = wait_for(db, lambda s: s.get("deck") == "1" and s.get("state") == "song", 8)
        note("the playlist pulls the song (deck=1, playing)", st.get("deck") == "1" and st.get("state") == "song",
             reply)
        time.sleep(1.0)
        path = os.path.join(out, "4-on-air-9x16.bmp")
        got = snap(db, "OUTSNAP", path)
        note("a picture of the output", got)
        if got:
            rgb, w, h = bmp_rgb(path)
            note("the output shows the song (not black)", sum(rgb) > 30, "mean %s" % [round(c) for c in rgb])
            to_png(path)
        rec = db.record(6.0)
        note("the programme records", bool(rec), "no file")
        if rec:
            video, audio, seconds, mean = probe(ffmpeg, rec)
            note("the recording has picture and sound", video and audio, "video=%s audio=%s" % (video, audio))
            # A runner with no sound card gives the playlist no audio device
            # (deckseen's 2 bit), and then nothing reaches the programme's
            # sound from any generator: the song still plays, silently.
            flags = int((st.get("deckseen", "0/0/0").split("/") or ["0"])[0] or 0)
            if flags & 2:
                note("the song is heard on the programme (not silent)", mean > -60.0, "mean volume %.1f dB" % mean)
            else:
                notes.append("no audio device for the playlist on this machine: the programme's sound was not checked")
            frame = mean_rgb(db.frame(rec, "00:00:03"))
            note("the recording shows a picture", bool(frame) and frame["r"] + frame["g"] + frame["b"] > 30, frame)
            shutil.copy(rec, os.path.join(out, "5-on-air-programme.mp4"))
        db.send("MUSIC SHAPE FILL")
        time.sleep(0.8)
        path = os.path.join(out, "6-on-air-fill.bmp")
        if snap(db, "OUTSNAP", path):
            to_png(path)
        db.send("MUSIC SHAPE 916")
        db.send("STOP")
        st, reply = wait_for(db, lambda s: s.get("deck") == "0", 4)
        note("the playlist lets go when it stops", st.get("deck") == "0", reply)
        st, reply = wait_for(db, lambda s: s.get("state") == "stopped", 4)
        note("a song the playlist started stops with it", st.get("state") == "stopped", reply)

        # RENDER.
        render = os.path.join(out, "7-render.mp4")
        if os.path.exists(render):
            os.unlink(render)
        reply = db.send("MUSIC RENDER %s 8 540x960" % render)
        note("MUSIC RENDER starts", reply.startswith("OK"), reply)
        st, reply = wait_for(db, lambda s: "rendering" not in s.get("render", "") and s.get("render", '""') != '""',
                             180)
        note("the render finishes", os.path.exists(render) and os.path.getsize(render) > 10000, reply)
        if os.path.exists(render):
            video, audio, seconds, mean = probe(ffmpeg, render)
            note("the render has picture and sound", video and audio, "video=%s audio=%s" % (video, audio))
            note("the render is 8 seconds", abs(seconds - 8.0) < 0.6, "%.2f s" % seconds)
            note("the render is not silent", mean > -60.0, "mean volume %.1f dB" % mean)

        # THE DEMO SONG that ships (data/demos/tracker-demo.poop): it opens,
        # every clip is read, it plays on the desk and renders whole.
        db.send("DASH TRACKER")
        reply = db.send("MUSIC DEMO")
        note("MUSIC DEMO opens the demo song", reply.startswith("OK"), reply)
        deadline = time.monotonic() + 60
        loaded = ""
        while time.monotonic() < deadline:
            loaded = db.send("MUSIC LOADED")
            if re.search(r"loaded=(\d+) failed=0 of \1$", loaded) or "failed=0" not in loaded:
                break
            time.sleep(0.5)
        note("every clip of the demo song is read", re.search(r"loaded=(\d+) failed=0 of \1$", loaded) is not None,
             loaded)
        db.send("MUSIC PLAY")
        time.sleep(11.0)   # into the second pattern, where the lead comes in
        st, reply = music_status(db)
        note("the demo song plays", st.get("state") == "song" and st.get("voices", "0") != "0", reply)
        path = os.path.join(out, "9-demo-song-playing.bmp")
        note("a picture of the demo song playing", snap(db, "UISNAP", path))
        if os.path.exists(path):
            to_png(path)
        db.send("MUSIC STOP")
        demo = os.path.join(out, "10-demo-song.mp4")
        if os.path.exists(demo):
            os.unlink(demo)
        reply = db.send("MUSIC RENDER %s 0 540x960" % demo)
        note("the demo song renders", reply.startswith("OK"), reply)
        st, reply = wait_for(db, lambda s: "rendering" not in s.get("render", "") and "demo" in s.get("render", ""), 400)
        if os.path.exists(demo):
            video, audio, seconds, mean = probe(ffmpeg, demo)
            note("the demo render has picture and sound", video and audio, "video=%s audio=%s" % (video, audio))
            note("the demo render is the whole song (about 31 s)", 30.0 <= seconds <= 33.5, "%.2f s" % seconds)
            note("the demo render is not silent", mean > -50.0, "mean volume %.1f dB" % mean)
        else:
            note("the demo render finishes", False, reply)

        # BACK TO SHOW MODE.
        db.send("DASH TRACKER")
        reply = db.send("TRACKER MODE SHOW")
        note("TRACKER MODE SHOW switches back", "show" in reply.lower(), reply)
        st, reply = music_status(db)
        note("show mode: nothing of the song plays", st.get("mode") == "show" and st.get("state") == "stopped",
             reply)
        time.sleep(0.6)
        path = os.path.join(out, "8-show-mode-again.bmp")
        note("a picture of show mode after", snap(db, "UISNAP", path))
        if os.path.exists(path):
            to_png(path)

        # Where the playlist's source was drawn: on the graphics card or the CPU.
        db.log_excerpt(r"gpu-sources", lines=6)
        if fails:
            # The app's own account of the music mode and the deck's sound.
            db.log_excerpt(r"music|tracker|audio|sound", lines=40)

        # SAVED AND OPENED AGAIN: the song is in the show file.
        saved = db.saved_show()
        note("the show file keeps the song", "music_song" in saved and "Steel Circuit" in saved,
             "music_song %s" % ("present" if "music_song" in saved else "missing"))

    notes.append("evidence in %s: %s" % (out, ", ".join(sorted(os.listdir(out)))))
    return finish("tracker music mode", fails, notes)


if __name__ == "__main__":
    # --out is ours; the harness parses the rest.
    if "--out" in sys.argv:
        i = sys.argv.index("--out")
        os.environ["TRACKER_MUSIC_OUT"] = sys.argv[i + 1]
        del sys.argv[i:i + 2]
    sys.exit(main())
