#!/usr/bin/env python3
"""Every encoder format, on the clips that trip encoders up.

WHY THIS EXISTS. deckboy-media-encode-check proves what the encoder DECIDES;
this runs those very commands and looks at the files. Before it, an odd-sized
clip could not become H.264, a PNG sequence always "failed", a clip's second
sound track was dropped without a word and an RGB clip changed colour.

Each clip (HDR10, transparency in ProRes and in WebM, an odd size, interlaced
PAL with wide pixels, ten sound channels on three tracks, RGB, full range, a
phone's sideways picture and its uneven frame rate) is made here, taken
through every format this ffmpeg can encode, and the result is judged the way
the desk judges it: length, frames, size, rate, sound, transparency, depth,
HDR, and the picture against the original at three moments.

    python tools/check_encode_formats.py --check-exe build/deckboy-media-encode-check
"""

import argparse
import concurrent.futures
import os
import subprocess
import sys
import tempfile

PROBE = ["-show_entries",
         "format=duration,size:stream=index,codec_type,codec_name,width,height,pix_fmt,sample_aspect_ratio,"
         "r_frame_rate,avg_frame_rate,nb_frames,nb_read_packets,duration,color_space,color_primaries,"
         "color_transfer,color_range,field_order,channels,sample_rate,bits_per_raw_sample:"
         "stream_disposition=attached_pic:stream_tags=alpha_mode,ALPHA_MODE:stream_side_data", "-of", "default=nw=0"]

FORMATS = ["h264", "proxy", "h265", "prores", "prores4444", "dnxhr", "qtrle", "vp9", "av1", "ffv1", "datamosh",
           "datamosh_classic", "datamosh_extreme", "datamosh_mpeg2", "mpeg4", "mjpeg", "gif", "hap", "hap_alpha", "hap_q", "wav", "mp3"]
SHAPES = ["goal=custom;format=h264;size=640x360;shape=%s" % s for s in ("fit", "bars", "fill", "stretch")]
GOALS = ["goal=play", "goal=alpha", "goal=scratch", "goal=editor", "goal=small;rate=quality;quality=45;size=1920x1080;colour=sdr"]


def run(cmd, **kw):
    return subprocess.run(cmd, capture_output=True, **kw)


def clips(ff, d):
    """name -> path. Two seconds each, made side by side."""
    x265 = ("log-level=error:hdr10=1:repeat-headers=1:colorprim=bt2020:transfer=smpte2084:colormatrix=bt2020nc:"
            "range=limited:max-cll=600,200")
    tone = ["-f", "lavfi", "-i", "sine=440:d=2"]
    src = lambda s, r: ["-f", "lavfi", "-i", "testsrc2=s=%s:r=%s:d=2" % (s, r)]
    make = {
        # testsrc2's codes read as PQ: not a pretty picture, a perfectly good HDR one.
        "hdr.mp4": src("480x270", 25) + ["-vf", "scale=out_color_matrix=bt2020:out_range=limited,format=yuv420p10le,"
                                         "lutyuv=y=val*0.7+19:u=(val-512)*0.5+512:v=(val-512)*0.5+512", "-c:v", "libx265", "-x265-params", x265,
                                         "-color_primaries", "bt2020", "-color_trc", "smpte2084", "-colorspace", "bt2020nc"],
        "alpha.mov": ["-f", "lavfi", "-i", "testsrc2=s=320x180:r=30:d=2,format=rgba,colorchannelmixer=aa=0.5"] +
                     ["-c:v", "prores_ks", "-profile:v", "4444", "-pix_fmt", "yuva444p10le"],
        "alpha.webm": ["-f", "lavfi", "-i", "testsrc2=s=320x180:r=30:d=2,format=rgba,colorchannelmixer=aa=0.5"] +
                      ["-c:v", "libvpx-vp9", "-cpu-used", "8", "-pix_fmt", "yuva420p", "-auto-alt-ref", "0"],
        "odd.mp4": src("427x241", "24000/1001") + tone + ["-c:v", "libx264", "-pix_fmt", "yuv444p", "-c:a", "aac"],
        "pal.mpg": src("720x576", 50) + ["-vf", "interlace,setdar=16/9", "-flags", "+ildct+ilme", "-c:v", "mpeg2video",
                                         "-b:v", "8M", "-pix_fmt", "yuv420p"],
        "tracks.mov": src("320x180", 30) + tone + tone +
                      ["-f", "lavfi", "-i", "aevalsrc=sin(300*2*PI*t)|0|0|0|0|0|0|sin(900*2*PI*t):d=2",
                       "-map", "0", "-map", "1", "-map", "2", "-map", "3", "-c:v", "libx264", "-pix_fmt", "yuv420p", "-c:a", "pcm_s24le"],
        "patches-rgb.mov": ["-f", "lavfi", "-i", "smptehdbars=s=1280x720:r=10:d=2,format=gbrp", "-c:v", "qtrle", "-pix_fmt", "rgb24"],
        "patches-sd.mp4": ["-f", "lavfi", "-i", "smptehdbars=s=640x480:r=10:d=2,format=gbrp", "-vf", "scale=out_color_matrix=bt601,format=yuv420p",
                           "-c:v", "libx264", "-crf", "8"],
        "rgb.mov": src("320x180", 30) + ["-c:v", "qtrle", "-pix_fmt", "rgb24"],
        "full.avi": src("320x180", 30) + ["-c:v", "mjpeg", "-q:v", "2", "-pix_fmt", "yuvj420p"],
        "uneven.mp4": ["-f", "lavfi", "-i", "testsrc2=s=320x180:r=60:d=2", "-vf", "select=not(mod(n\\,2))+gt(random(0)\\,0.6)",
                       "-fps_mode", "vfr", "-c:v", "libx264", "-pix_fmt", "yuv420p"],
    }

    def one(item):
        path = os.path.join(d, item[0])
        r = run([ff, "-v", "error", "-y"] + item[1] + [path])
        if r.returncode:
            raise SystemExit("could not make %s: %s" % (item[0], r.stderr.decode()[-300:]))
        return item[0], path
    with concurrent.futures.ThreadPoolExecutor(4) as pool:
        out = dict(pool.map(one, make.items()))
    turned = os.path.join(d, "turned.mp4")
    r = run([ff, "-v", "error", "-y", "-display_rotation", "90", "-i", out["tracks.mov"], "-map", "0:v", "-map", "0:a:0", "-c:v", "copy", "-c:a", "aac", turned])
    if r.returncode == 0:
        out["turned.mp4"] = turned
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--check-exe", required=True)
    ap.add_argument("--ffmpeg", default="ffmpeg")
    ap.add_argument("--only", default="", help="clips or formats whose name holds this")
    ap.add_argument("--jobs", type=int, default=max(1, (os.cpu_count() or 2)))
    args = ap.parse_args()
    ff = args.ffmpeg
    probe = os.path.join(os.path.dirname(ff), os.path.basename(ff).replace("ffmpeg", "ffprobe"))
    have = set(l.split()[1] for l in run([ff, "-hide_banner", "-encoders"], text=True).stdout.splitlines() if len(l.split()) > 1)
    needs = {"av1": "libsvtav1", "vp9": "libvpx-vp9", "hap": "hap", "hap_alpha": "hap", "hap_q": "hap", "h265": "libx265"}
    d = tempfile.mkdtemp(prefix="deckboy-formats-")
    print("check: every encoder format, on awkward clips (%s)" % d)
    cubes = {k: os.path.join(d, k + ".cube") for k in ("pq", "hlg")}
    for k, p in cubes.items():
        run([args.check_exe, "--cube", k, p], check=True)
    sources = clips(ff, d)
    probes = {}
    for name, path in sources.items():
        text = run([probe, "-v", "error"] + PROBE + [path], text=True).stdout
        probes[name] = os.path.join(d, name + ".probe")
        open(probes[name], "w").write(text)

    def picture(path, at, chain, decoder, matrix=""):
        dec = ["-c:v", decoder] if decoder else []
        r = run([ff, "-nostdin", "-v", "error"] + dec + ["-ss", "%.3f" % at, "-i", path, "-an", "-map", "0:v:0", "-frames:v", "1", "-vf",
                (chain + "," if chain else "") + "scale=64:36:flags=area" + (":in_color_matrix=" + matrix if matrix else "") +
                 ",setsar=1,format=rgb24", "-f", "rawvideo", "-"])
        return r.stdout

    def limit(settings):
        return 6.0 if "mosh" in settings or "gif" in settings else 3.0

    def one(job):
        clip, settings = job
        tag = "%s-%s" % (clip, "".join(c if c.isalnum() else "_" for c in settings))
        cube = cubes["pq"]
        r = run([args.check_exe, "--plan", probes[clip], settings, sources[clip], "OUT", cube], text=True)
        if r.returncode:
            why = r.stderr.strip()
            silent = "no sound" in why or "at least 256" in why   # refusals that are right
            return clip, settings, silent, "refused: " + why, 0.0
        blocks = [b.split("\n") for b in r.stdout.strip().split("\n\n")]
        head = dict(l.split("=", 1) for l in blocks[0])
        out = os.path.join(d, tag + "." + head["ext"])
        err = ""
        for cmd in blocks[1:]:
            cmd = [ff if i == 0 else out if a == "OUT" else a for i, a in enumerate(cmd)]
            e = run(cmd)
            err = e.stderr.decode(errors="replace")
            if e.returncode == 0:
                break
        else:
            return clip, settings, False, "ffmpeg: " + err.strip()[-260:], 0.0
        rp = out + ".probe"
        open(rp, "w").write(run([probe, "-v", "error", "-count_packets"] + PROBE + [out], text=True).stdout)
        v = run([args.check_exe, "--verify", probes[clip], settings, cube, rp], text=True)
        if v.returncode:
            return clip, settings, False, v.stdout.strip(), 0.0
        worst = 0.0
        matrix = (v.stdout.split() + [""])[1] if len(v.stdout.split()) > 1 else ""
        if head["filter"]:
            chain = head["filter"].split(",split[a][b]")[0]
            far = []
            for at in (0.3, 1.0, 1.6):
                a, b = picture(sources[clip], at, chain, head["decoder"]), picture(out, at, "", "", matrix)
                far.append(sum(abs(x - y) for x, y in zip(a, b)) / max(1, len(a)) if a and len(a) == len(b) else 255.0)
            worst = sorted(far)[1]
            # The colour patches stand still, so nothing but colour can differ.
            if worst > (limit(settings) if clip.startswith("patches") else 18.0):
                return clip, settings, False, "the picture is %.1f from the original" % worst, worst
        os.remove(out)
        return clip, settings, True, "", worst

    jobs = [(c, "goal=custom;format=" + f) for c in sources for f in FORMATS if needs.get(f, "") in have or f not in needs]
    jobs += [("patches-sd.mp4", "goal=custom;format=%s;size=1280x960" % f) for f in ("h264", "prores", "mjpeg", "ffv1")]
    jobs += [(c, s) for c in ("odd.mp4", "pal.mpg", "turned.mp4") if c in sources for s in SHAPES]
    jobs += [(c, g) for c in sources for g in GOALS]
    jobs = [j for j in jobs if args.only in j[0] or args.only in j[1]]
    fails, worst = [], {}
    with concurrent.futures.ThreadPoolExecutor(args.jobs) as pool:
        for clip, settings, ok, why, far in pool.map(one, jobs):
            if not ok:
                fails.append("%-12s %-60s %s" % (clip, settings, why))
            worst[clip + " " + settings] = far
    top = sorted(worst.items(), key=lambda kv: -kv[1])[:5]
    print("  %d results, furthest pictures: %s" % (len(jobs), ", ".join("%s %.1f" % (k.replace("goal=custom;format=", ""), v) for k, v in top)))
    for f in fails:
        print("  FAIL  " + f)
    print("encoder formats: %s" % ("FAILED (%d)" % len(fails) if fails else "all pass"))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
