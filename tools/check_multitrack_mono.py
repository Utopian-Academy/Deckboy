#!/usr/bin/env python3
"""Silent #13 decoder regression. Requires FFmpeg and deckboy-audio-decode-check.
No devices/windows; fixtures and measured JSON are retained in --out.
"""
import argparse
import array
import json
import math
import subprocess
import sys
from pathlib import Path


def run(args):
    try:
        return subprocess.check_output([str(x) for x in args], stderr=subprocess.PIPE, timeout=60)
    except subprocess.CalledProcessError as error:
        raise RuntimeError(error.stderr.decode('utf-8', errors='replace')) from error


def read_pcm(path):
    data = array.array('h', path.read_bytes())
    if sys.byteorder != 'little':
        data.byteswap()
    return data


def level(samples, channels, channel, hz, start, duration=0.2):
    first, count = round(start * 48000), round(duration * 48000)
    data = samples[first * channels + channel:(first + count) * channels:channels]
    assert len(data) == count, (len(data), count)
    real = sum(v * math.cos(2 * math.pi * hz * i / 48000) for i, v in enumerate(data))
    imag = sum(v * math.sin(2 * math.pi * hz * i / 48000) for i, v in enumerate(data))
    return 20 * math.log10(max(1e-12, 2 * math.hypot(real, imag) / count / 32768))


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--decoder', type=Path, required=True)
    ap.add_argument('--out', type=Path, default=Path('build/multitrack-mono-check'))
    args = ap.parse_args()
    args.out.mkdir(parents=True, exist_ok=True)
    decoder = args.decoder.resolve()
    results = []
    # A file can declare a later language/feed as its default. The cue's
    # explicit first sound track must still select the first, regardless of
    # that default. Distinct lengths of silent tracks let us identify the
    # decoded track exactly, without opening a device or making a sound.
    path = args.out / 'later-default.mov'
    run(['ffmpeg', '-v', 'error', '-y', '-f', 'lavfi', '-i', 'color=s=32x32:r=25:d=2',
         '-f', 'lavfi', '-i', 'anullsrc=r=48000:cl=stereo:d=1',
         '-f', 'lavfi', '-i', 'anullsrc=r=48000:cl=mono:d=2',
         '-map', '0:v', '-map', '1:a', '-map', '2:a', '-c:v', 'mpeg4', '-c:a', 'pcm_s16le',
         '-disposition:a:0', '0', '-disposition:a:1', 'default', path])
    for mode, frames, channels in (('legacy', 48000, 2), ('legacy:1', 96000, 2),
                                    ('legacy:7', 96000, 2), ('keep:0', 48000, 2)):
        raw = args.out / f'later-default-{mode.replace(":", "-")}.raw'
        stats = json.loads(run([decoder, path, raw, mode, 0, 1, 0]))
        assert stats['frames'] == frames and stats['channels'] == channels, (mode, stats)
        results.append(dict(fixture='later-default', mode=mode, **stats))
    # In-points are relative to the media, not absolute container PTS. MOV
    # can start at +2 seconds and broadcast MPEG-TS typically starts at
    # +1.4s. Both used to play all 3 seconds instead of the final 2.
    # All-intra red then blue lets the CPU video reader verify not only
    # length but that opening, looping and random access pick the right
    # picture. The audio is silent; no audio device opens.
    color_inputs = ['-f', 'lavfi', '-i', 'color=red:s=64x32:r=25:d=0.8',
                    '-f', 'lavfi', '-i', 'color=blue:s=64x32:r=25:d=2.2']
    for name, video, audio, offset, tolerance in (
            ('shifted.mov', 'mpeg4', 'pcm_s16le', ['-output_ts_offset', '2'], 0),
            ('shifted.ts', 'mpeg2video', 'mp2', ['-muxpreload', '0', '-muxdelay', '0.7'], 1152)):
        path = args.out / name
        run(['ffmpeg', '-v', 'error', '-y', *color_inputs,
             '-f', 'lavfi', '-i', 'anullsrc=r=48000:cl=stereo:d=3',
             '-filter_complex', '[0:v][1:v]concat=n=2:v=1:a=0[v]', '-map', '[v]', '-map', '2:a',
             '-c:v', video, '-g', '1', '-c:a', audio, *offset, path])
        origin = float(run(['ffprobe', '-v', 'error', '-show_entries', 'format=start_time',
                            '-of', 'default=nw=1:nk=1', path]))
        assert origin > 1.0, (name, origin)
        print(run([decoder, '--video-origin-check', path]).decode().strip())
        for mode in ('legacy', 'keep'):
            for rewind in (0, 1):
                raw = args.out / f'{name}-{mode}-{rewind}.raw'
                stats = json.loads(run([decoder, path, raw, mode, 1, 1, rewind]))
                assert stats['channels'] == 2 and abs(stats['frames'] - 96000 * (1 + rewind)) <= tolerance * (1 + rewind), (name, stats)
                results.append(dict(fixture=name, mode=mode, rewind=rewind, **stats))
    # HAP has its own packet reader and seeks separately from libav's frame
    # decoder. Not every system ffmpeg includes the optional HAP encoder.
    if b' hap ' in run(['ffmpeg', '-hide_banner', '-encoders']):
        path = args.out / 'shifted-hap.mov'
        run(['ffmpeg', '-v', 'error', '-y', *color_inputs,
             '-filter_complex', '[0:v][1:v]concat=n=2:v=1:a=0,format=rgba[v]',
             '-map', '[v]', '-c:v', 'hap', '-output_ts_offset', '2', path])
        print(run([decoder, '--video-origin-check', path]).decode().strip())
    # 12 and 24 have no named channel layout, so they take the other joining
    # path (amerge); 24 is the most a cue brings in (kMaxCueAudioSources).
    for channels in (2, 4, 8, 12, 24):
        for offset_short in (False, True):
            name = f'mono-{channels}' + ('-offset-short' if offset_short else '')
            path = args.out / (name + '.mov')
            cmd = ['ffmpeg', '-v', 'error', '-y', '-f', 'lavfi', '-i',
                   'color=size=32x32:rate=25:duration=4']
            for ch in range(channels):
                if offset_short and ch == 1:
                    cmd += ['-itsoffset', '0.5']
                duration = 2 if offset_short and ch == channels - 1 else 4
                rate = 44100 if offset_short and ch == channels - 1 else 48000
                cmd += ['-f', 'lavfi', '-i',
                        f'aevalsrc=0.1*sin(2*PI*{400 + ch*200}*t):s={rate}:d={duration}:c=mono']
            cmd += ['-map', '0:v']
            for ch in range(channels):
                cmd += ['-map', f'{ch+1}:a', f'-metadata:s:a:{ch}', f'handler_name=Recorder {ch+1}']
            cmd += ['-c:v', 'mpeg4', '-c:a', 'pcm_s16le', path]
            run(cmd)
            if channels == 2 and not offset_short:
                print(run([decoder, '--cancel-check', path]).decode('utf-8', errors='replace').strip())
            for seek, speed, rewind in ((0, 1, 0), (1, 1, 0), (0, 1, 1), (0, 1.25, 0)):
                raw = args.out / f'{name}-{seek}-{speed}-{rewind}.raw'
                stats = json.loads(run([decoder, path, raw, 'mono', seek, speed, rewind]))
                data = read_pcm(raw)
                assert stats['channels'] == channels, stats
                expected = (4.5 if offset_short and channels > 2 else 4) - seek
                # Format length includes the delayed full-length second stream.
                duration_error = stats['frames'] / 48000 - expected / speed * (1 + rewind)
                assert abs(duration_error) < (1 / 48000 if speed == 1 else 0.08), stats
                levels = []
                leaks = []
                for ch in range(channels):
                    db = level(data, channels, ch, 400 + ch * 200, 0.8)
                    assert abs(db + 20) < 0.35, (name, seek, speed, ch, db)
                    # Every other track's tone, or on a wide file its four
                    # nearest neighbours (the ones a misplaced lane would be).
                    others = [o for o in range(channels) if o != ch and (channels <= 8 or abs(o - ch) <= 2)]
                    leak = max(level(data, channels, ch, 400 + other * 200, 0.8) for other in others)
                    assert leak < -65, (name, ch, leak)
                    levels.append(round(db, 4))
                    leaks.append(round(leak, 4))
                if offset_short and seek == 0 and speed == 1:
                    assert max(abs(v) for v in data[1:round(.4*48000)*channels:channels]) == 0
                    assert max(abs(v) for v in data[round(3*48000)*channels+channels-1:round(3.2*48000)*channels:channels]) == 0
                    if channels > 2:
                        assert abs(level(data, channels, 1, 600, 4.2) + 20) < .05
                if rewind:
                    half = len(data) // 2
                    assert data[:half] == data[half:], name
                results.append(dict(fixture=name, seek=seek, speed=speed, rewind=rewind,
                                    levels_dbfs=levels, leakage_dbfs=leaks,
                                    duration_error_seconds=duration_error, **stats))
    # One multichannel stream retains every source, including LFE.
    path = args.out / 'single-8ch.mov'
    signal = '|'.join(f'0.1*sin(2*PI*{400+200*i}*t)' for i in range(8))
    run(['ffmpeg', '-v', 'error', '-y', '-f', 'lavfi', '-i',
         f'aevalsrc={signal}:s=48000:d=4:c=7.1', '-c:a', 'pcm_s16le', path])
    for mode in ('keep', 'legacy'):
        raw = args.out / f'single-{mode}.raw'
        stats = json.loads(run([decoder, path, raw, mode, 0, 1, 0]))
        assert stats['channels'] == (8 if mode == 'keep' else 2)
        data = read_pcm(raw)
        if mode == 'keep':
            for ch in range(8):
                assert abs(level(data, 8, ch, 400 + 200*ch, 0.8) + 20) < .05
        results.append(dict(fixture='single-8ch', mode=mode, **stats))
    # And one 24-channel stream (no named layout) kept whole.
    path = args.out / 'single-24ch.mov'
    signal = '|'.join(f'0.1*sin(2*PI*{400+200*i}*t)' for i in range(24))
    run(['ffmpeg', '-v', 'error', '-y', '-f', 'lavfi', '-i',
         f'aevalsrc={signal}:s=48000:d=4:c=24c', '-c:a', 'pcm_s16le', path])
    raw = args.out / 'single-24-keep.raw'
    stats = json.loads(run([decoder, path, raw, 'keep', 0, 1, 0]))
    assert stats['channels'] == 24, stats
    data = read_pcm(raw)
    for ch in range(24):
        assert abs(level(data, 24, ch, 400 + 200*ch, 0.8) + 20) < .05, (ch, level(data, 24, ch, 400 + 200*ch, 0.8))
    results.append(dict(fixture='single-24ch', mode='keep', **stats))
    (args.out / 'results.json').write_text(json.dumps(results, indent=2), encoding='utf-8')
    print(f'PASS: {len(results)} silent decoder runs; results: {args.out / "results.json"}')


if __name__ == '__main__':
    main()
