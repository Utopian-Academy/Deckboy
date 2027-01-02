#!/usr/bin/env python3
"""A playlist as a turntable: do picture and sound follow the hand together?

Builds a clip that carries its own place twice over -- each frame its number as
a bar code across the top, and a short burst of sound every half second -- in
long-GOP H.264, which cannot be scratched as it is, so the desk has to make its
scratch copy first. Then it plays it, takes hold of the record over the wire
(TURNTABLE HOLD, MOVE, RELEASE), pulls it back, pushes it on, holds it still
and lets it go, records the output, and reads the recording back:

  together  each burst of sound against the frame on screen, forwards and
            backwards, compared with the same thing in ordinary playback
            before the record was touched
  held      one frame and silence
  let go    back at 1x, picture and sound
  jumps     SEEK moves the needle, PAUSE stops the motor, and the looped,
            sound-only and saved cases

    python3 tools/check_turntable.py --exe ./build/Deckboy

CI's sound card is SDL's stand-in, which runs off true time in steps, so the
limit there is wider (--loose).
"""
import array
import os
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import deckboy_harness as harness  # noqa: E402

W, H, FPS, RATE = 640, 360, 60, 48000
BITS, BAR = 16, 40
STEP = 0.5          # seconds between bursts
BURST = 0.012


def build_clip(ffmpeg, path, seconds):
    lum = ("if(lt(Y,%d),255*mod(floor(N/pow(2,floor(X/%d))),2),128+60*sin(2*PI*(X/160+N/%d)))"
           % (BAR, W // BITS, FPS))
    tone = "if(lt(mod(t+%g,%g),%g),0.6*sin(2*PI*1500*t),0)" % (BURST / 2, STEP, BURST)
    subprocess.run([ffmpeg, "-v", "error", "-y",
                    "-f", "lavfi", "-i", "color=c=gray:s=%dx%d:r=%d:d=%g" % (W, H, FPS, seconds),
                    "-f", "lavfi", "-i", "aevalsrc='%s':s=%d:d=%g" % (tone, RATE, seconds),
                    "-filter_complex", "[0:v]format=gray,geq=lum='%s',format=yuv420p[v]" % lum,
                    "-map", "[v]", "-map", "1:a", "-c:v", "libx264", "-preset", "veryfast", "-crf", "14",
                    "-g", "250", "-bf", "2", "-c:a", "pcm_s16le", path], check=True)


def read_recording(ffmpeg, path):
    raw = subprocess.run([ffmpeg, "-v", "error", "-i", path, "-vf",
                          "scale=%d:%d:flags=neighbor,format=gray,crop=%d:1:0:%d" % (W, H, W, BAR // 2),
                          "-r", str(FPS), "-f", "rawvideo", "-"], capture_output=True, check=True).stdout
    frames = []
    for off in range(0, len(raw) - W + 1, W):
        row, value, ok = raw[off:off + W], 0, True
        for bit in range(BITS):
            px = row[bit * (W // BITS) + W // BITS // 2]
            value |= (1 << bit) if px > 160 else 0
            ok = ok and (px > 190 or px < 64)
        frames.append(value if ok and value else None)
    pcm = array.array("h", subprocess.run([ffmpeg, "-v", "error", "-i", path, "-ac", "1", "-ar", str(RATE),
                                           "-f", "s16le", "-"], capture_output=True, check=True).stdout)
    return frames, pcm


def bursts(pcm):
    """The middle of each burst, in seconds."""
    hop = 24
    level = [max(abs(v) for v in pcm[i:i + hop]) for i in range(0, len(pcm) - hop, hop)]
    out, i = [], 0
    while i < len(level):
        if level[i] < 1500:
            i += 1
            continue
        j, quiet = i, 0
        while j < len(level) and quiet < 12:
            quiet = quiet + 1 if level[j] < 1500 else 0
            j += 1
        end = j - quiet
        if end - i < RATE * STEP * 0.5 / hop:
            out.append((i + end) / 2.0 * hop / RATE)
        i = j
    return out


def place_at(frames, t):
    """Where the picture was at `t`, in clip seconds, and how fast it went."""
    k = t * FPS
    lo, hi = int(k) - 9, int(k) + 10   # a third of a second: every move here is steady for longer
    pts = [(i, frames[i]) for i in range(max(0, lo), min(len(frames), hi)) if frames[i] is not None]
    if len(pts) < 15:
        return None
    n = len(pts)
    mx, my = sum(p[0] for p in pts) / n, sum(p[1] for p in pts) / n
    var = sum((p[0] - mx) ** 2 for p in pts)
    slope = sum((p[0] - mx) * (p[1] - my) for p in pts) / var
    # A frame is on screen from its own time to the next: its middle is half on.
    return (my + slope * (k - 0.5 - mx) + 0.5) / FPS, slope


def longest_still_run(frames, lo, hi):
    """Find a continuous, readable held picture on the recording's own clock."""
    best = (lo, lo, None)
    start, value = lo, None
    for i in range(lo, hi):
        f = frames[i]
        if f is None or f != value:
            if value is not None and i - start > best[1] - best[0]:
                best = (start, i, value)
            start, value = i, f
    if value is not None and hi - start > best[1] - best[0]:
        best = (start, hi, value)
    return best


def median(v):
    v = sorted(v)
    return v[len(v) // 2] if v else 0.0


def main():
    args = harness.parse_args(__doc__, 5641)
    ffmpeg = harness.find_ffmpeg(args.exe, getattr(args, "ffmpeg", ""))
    loose = os.environ.get("CI") is not None
    fails, notes = [], []

    def check(ok, what):
        print(("ok    " if ok else "FAIL  ") + what)
        if not ok:
            fails.append(what)

    with harness.Deckboy(args, "turntable-") as desk:
        def table(rest=""):
            return desk.send(("TURNTABLE " + rest).strip())

        def field(name):
            for word in table().split():
                if word.startswith(name + "="):
                    return word.split("=", 1)[1]
            return ""

        def ready(seconds=60):
            until = time.time() + seconds
            while time.time() < until:
                if field("ready") == "yes":
                    return True
                time.sleep(0.2)
            return False

        def move(speed, seconds):
            """A hand moving the record at `speed`, reporting 60 times a second."""
            start = last = time.perf_counter()
            while last - start < seconds:
                time.sleep(max(0.0, 1.0 / 60 - (time.perf_counter() - last)))
                now = time.perf_counter()
                table("MOVE %.5f" % ((now - last) * speed))
                last = now

        clip = os.path.join(desk.root, "numbered.mov")
        build_clip(ffmpeg, clip, 24)
        desk.send("MASTERVOL 100")     # the harness starts silent
        desk.send("OUTPUT ON")
        desk.send("VIDEO %dx%d" % (W, H))
        desk.send("RECFORMAT %dx%d %d" % (W, H, FPS))
        desk.send("RECCODEC prores_proxy")
        with open(os.path.join(desk.root, "drop.txt"), "w") as f:
            f.write(clip + "\n")
        desk.send("DROPTEST " + os.path.join(desk.root, "drop.txt"))
        time.sleep(1.5)
        desk.send("SELECT 1")
        table("ON")
        desk.send("TAKE")
        check(ready(), "a long-GOP clip is made ready: " + table()[:160])
        made = [f for _, _, files in os.walk(desk.root) for f in files if "_scratch_" in f]
        check(len(made) == 1 and made[0].endswith(".mov"), "by one scratch copy, whole (%s)" % made)

        desk.send("SEEK 6")
        time.sleep(1.0)
        # what happens while it records, from the RECORD on
        timeline = {}
        begun = [0.0]

        def mark(name):
            timeline[name] = time.perf_counter() - begun[0]

        real_sleep = time.sleep

        def act(seconds):
            begun[0] = time.perf_counter()
            real_sleep(3.2)
            mark("hold")
            print("      " + table("HOLD")[:170])
            real_sleep(0.7)
            mark("back")
            move(-1.0, 2.6)
            mark("still")
            real_sleep(0.6)
            mark("on")
            move(1.0, 2.6)
            mark("release")
            table("RELEASE")
            real_sleep(3.2)
            mark("end")

        harness.time.sleep = lambda s: act(s) if s == 99 else real_sleep(s)
        try:
            recording = desk.record(99)
        finally:
            harness.time.sleep = real_sleep
        check(bool(recording), "a recording was made")
        if recording:
            frames, pcm = read_recording(ffmpeg, recording)
            hits = bursts(pcm)
            print("      %d frames, %d bursts; marks %s" % (len(frames), len(hits), {k: round(v, 2) for k, v in timeline.items()}))
            before, forward, backward = [], [], []
            # Where the hand took hold, on the recording's own clock: the last
            # frame before the number stops moving.
            for t in hits:
                got = place_at(frames, t)
                if not got or abs(got[1]) < 0.5:
                    continue
                place, speed = got
                off = place - round(place / STEP) * STEP
                if abs(abs(speed) - 1.0) > 0.2:
                    continue                     # across a grab or a let-go
                late = 1000.0 * off / speed      # + : the sound comes after its picture
                kind = "backward" if speed < 0 else "forward" if t > timeline["hold"] else "before"
                {"before": before, "forward": forward, "backward": backward}[kind].append(late)
                print("      %6.3f s  place %7.3f  speed %5.2f  sound %+6.1f ms  %s" % (t, place, speed, late, kind))
            base = median(before)
            # A desk drawing 30 frames a second without a graphics card puts
            # each picture up to 33 ms from its time, one way and the other, in
            # any playback: so the middle of each run is what is compared.
            limit = 30.0 if loose else 15.0
            check(len(before) >= 3 and len(forward) >= 5 and len(backward) >= 3,
                  "bursts heard before, forwards and backwards: %d, %d, %d" % (len(before), len(forward), len(backward)))
            for name, group in (("forwards", forward), ("backwards", backward)):
                part = median(group) if group else 999.0
                check(abs(part) <= abs(base) + limit,
                      "%s, sound and picture are as together as in ordinary playback: %+.1f ms apart, and %+.1f there" % (name, part, base))
            # RECORD's output clock starts after the command returns and can
            # differ from the controller's wall clock on a loaded runner.
            # Locate the actual held plateau in the recorded frame numbers,
            # rather than sampling a wall-clock interval that can include the
            # next MOVE. Require a long unbroken still, bounded by reverse
            # and forward motion, and silence on that same recording clock.
            lo = max(0, int((timeline["still"] - 0.65) * FPS))
            hi = min(len(frames), int((timeline["on"] + 0.35) * FPS))
            first, end, value = longest_still_run(frames, lo, hi)
            prior = any(f is not None and f > value for f in frames[lo:first]) if value is not None else False
            after = any(f is not None and f > value for f in frames[end:hi]) if value is not None else False
            check(end - first >= int(0.35 * FPS) and prior and after,
                  "held still, one frame stays up between moves (%s, %d frames)" % (value, end - first))
            # Exclude the edges of the hold, where the transport is settling.
            a, b = (first + 3) / FPS, (end - 3) / FPS
            loud = max((abs(v) for v in pcm[int(a * RATE):int(b * RATE)]), default=0) if b > a else 32767
            check(loud < 200, "and it is silent (peak %d)" % loud)
        # A jump, and the motor.
        table("HOLD")
        table("RELEASE")
        desk.send("SEEK 3")
        time.sleep(0.4)
        at = float(field("position") or 0)
        check(3.0 <= at <= 4.2 and field("on_vinyl") == "1", "SEEK moves the needle and it plays on (%.2f)" % at)
        desk.send("PAUSE")
        time.sleep(0.5)
        one = float(field("position") or 0)
        time.sleep(0.3)
        two = float(field("position") or 0)
        check(abs(one - two) < 0.002 and abs(float(field("speed") or 9)) < 0.001, "PAUSE stops the record")
        desk.send("PLAY")
        time.sleep(0.5)
        check(abs(float(field("speed") or 0) - 1.0) < 0.01, "PLAY starts it again")
        # The end, by itself; and a hand can pull it back from there.
        desk.send("SEEK 23")
        time.sleep(1.8)
        held_end = desk.status("DECK 1", "state")
        table("HOLD")
        move(-2.0, 0.5)
        back = float(field("position") or 0)
        check(22.0 < back < 23.8, "played to its end (%s), it can be pulled back (%.2f)" % (held_end, back))
        table("RELEASE")
        # Round and round.
        desk.send("LOOP ON")
        desk.send("SEEK 23")
        desk.send("PLAY")
        time.sleep(1.8)
        round_ = float(field("position") or 99)
        check(round_ < 2.5, "a looped clip goes round on the platter (%.2f)" % round_)
        # A DJ controller, as its messages would come in: a hand on the
        # platter, a quarter turn back in five messages, the hand off.
        desk.send("LOOP OFF")
        desk.send("SEEK 12")
        desk.send("MIDIMAP PRESET ddj400")
        desk.send("MIDIIN NOTE 54 127 CH 1")
        time.sleep(0.3)
        took, at = field("held"), float(field("position") or 0)
        for _ in range(5):
            desk.send("MIDIIN CC 34 28 CH 1")
        time.sleep(0.4)
        to = float(field("position") or 0)
        desk.send("MIDIIN NOTEOFF 54 CH 1")
        time.sleep(0.2)
        check(took == "1" and abs(at - to - 0.45) < 0.03 and field("held") == "0",
              "a jog wheel holds it, turns it back a quarter and lets go (held=%s, %.3f to %.3f)" % (took, at, to))
        table("RECORD marble")
        table("COLOUR 1 #123456")
        saved = desk.saved_show()
        check("deck_turntable\t0\t1\tmarble\trings\t%d\t" % 0x123456 in saved, "the record's look is saved with the show")
        table("OFF")
        time.sleep(0.4)
        check(field("on_vinyl") == "0", "switched off, the deck plays as it always did: " + table()[:140])
    return harness.finish("turntable", fails, notes)


if __name__ == "__main__":
    sys.exit(main())
