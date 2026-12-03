#!/usr/bin/env python3
"""Silent multitrack engine routing check, both decoders, using the patch capture.
Retains fixtures, raw PCM, transcripts and measured JSON under --out.
"""
import argparse
import json
import math
import shutil
import subprocess
import time
from pathlib import Path
from example_show_runtime import Runtime
from check_audio_patch import channel_samples, tone_db
from check_output_limiter import quick_action

ROOT = Path(__file__).resolve().parents[1]
FREQUENCIES = [400 + 200 * c for c in range(8)]


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--exe', type=Path, required=True)
    ap.add_argument('--out', type=Path, required=True)
    ap.add_argument('--decoder', choices=('both', 'inproc', 'pipe'), default='both')
    args = ap.parse_args()
    args.out = args.out.resolve()
    args.out.mkdir(parents=True, exist_ok=True)
    results = []
    for count in (2, 4, 8):
        path = args.out / f'mono-{count}.mov'
        cmd = ['ffmpeg', '-v', 'error', '-y', '-f', 'lavfi', '-i', 'color=s=32x32:r=25:d=32']
        for hz in FREQUENCIES[:count]:
            cmd += ['-f', 'lavfi', '-i', f'aevalsrc=0.1*sin(2*PI*{hz}*t):s=48000:d=32']
        cmd += ['-map', '0:v']
        for c in range(count):
            cmd += ['-map', f'{c+1}:a', f'-metadata:s:a:{c}', f'title=Input {c+1}']
        subprocess.run(cmd + ['-c:v', 'mpeg4', '-c:a', 'pcm_s16le', str(path)], check=True, timeout=60)
    single = args.out / 'single-8.mov'
    signal = '|'.join(f'0.1*sin(2*PI*{hz}*t)' for hz in FREQUENCIES)
    subprocess.run(['ffmpeg', '-v', 'error', '-y', '-f', 'lavfi', '-i', 'color=s=32x32:r=25:d=32',
                    '-f', 'lavfi', '-i', f'aevalsrc={signal}:s=48000:d=32:c=7.1',
                    '-c:v', 'mpeg4', '-c:a', 'pcm_s16le', str(single)], check=True, timeout=60)
    for decoder in (('inproc', 'pipe') if args.decoder == 'both' else (args.decoder,)):
        for name, count, choice in [('mono-2', 2, 'ALL'), ('mono-4', 4, 'ALL'),
                                    ('mono-8', 8, 'ALL'), ('single-8', 8, 'CHANNELS')]:
            work = args.out / f'{decoder}-{name}'
            work.mkdir(exist_ok=True)
            show = work / 'test.deckboy'
            shutil.copyfile(ROOT / 'data/demos/starter-pack/01-picture-on-screen.deckboy', show)
            # The numbered route uses the playlist's requested width. The
            # test-device override alone only changes hardware discovery.
            lines = show.read_text(encoding='utf8').splitlines()
            for index, line in enumerate(lines):
                if line.startswith('deck\t'):
                    fields = line.split('\t')
                    fields[56] = '8'  # audioOutputChannels, after warp interpolation
                    lines[index] = '\t'.join(fields)
            show.write_text('\n'.join(lines) + '\n', encoding='utf8')
            capture = work / 'capture'
            capture.mkdir(exist_ok=True)
            extra = ['--import', str(args.out / f'{name}.mov')]
            if decoder == 'pipe': extra += ['--no-inproc-decode']
            transcript = []
            with Runtime(args.exe, work / 'runtime', show, extra=extra,
                         env={'DECKBOY_TEST_DEVICE_CHANNELS': '8', 'SDL_AUDIO_CHANNELS': '8',
                              'DECKBOY_PATCH_CAPTURE': str(capture)}) as db:
                def send(cmd):
                    reply = db.send(cmd)
                    transcript.append([cmd, reply])
                    return reply
                time.sleep(.8)
                send('SELECT LAST')
                send('MASTERVOL 100')
                for c in range(4):
                    send(f'OUTPUTS ADD PA{c} CH {c*2+1}-{c*2+2}')
                    send(f'PATCH 1 PA{c} 0')
                # Exercise the same action the inspector's track row invokes.
                for _ in range(count if choice == 'ALL' else 1):
                    send('QUICK ' + str(quick_action('AudioTrackCycle')))
                label = send('AUDIOTRACK')
                assert ('All mono tracks' if choice == 'ALL' else 'Keep source channels') in label, label
                send('AUDIOTRACK ' + choice)
                send('TAKE')
                def measure(label, mapped=False):
                    raw = capture / 'deck1-dest0.raw'
                    mark = raw.stat().st_size if raw.exists() else 12
                    monitor = capture / 'deck1-dest8.raw'
                    mixmark = monitor.stat().st_size if monitor.exists() else 12
                    time.sleep(1.6)
                    channels, rate, per = channel_samples(raw, b'DBPC', 2, mark + 48000 * 8, .5)
                    assert channels == 8 and len(per[0]) == 24000, (channels, len(per[0]))
                    levels = [[tone_db(samples, rate, hz) for hz in FREQUENCIES[:count]] for samples in per]
                    for out in range(8):
                        for source in range(count):
                            expected = (out == (7-source if mapped else source))
                            target = -26.0206 if mapped else -20
                            assert abs(levels[out][source]-target) < .12 if expected else levels[out][source] < -65, (decoder, name, label, out, source, levels[out][source])
                    _, rate, mix = channel_samples(monitor, b'DBPC', 2, mixmark + 48000 * 2, .5)
                    mixlevels = [[tone_db(samples, rate, hz) for hz in FREQUENCIES[:count]] for samples in mix]
                    for side in range(2):
                        for source in range(count):
                            target = -20 - 20*math.log10(count/2)
                            assert abs(mixlevels[side][source]-target) < .12 if source % 2 == side else mixlevels[side][source] < -65, (decoder, name, 'mix', side, source, mixlevels[side][source])
                    results.append(dict(decoder=decoder, fixture=name, stage=label, levels=levels, stereo_mix=mixlevels))
                    print(decoder, name, label, 'PASS', flush=True)
                time.sleep(.6)
                measure('identity')
                for source in range(count):
                    dest = 7-source
                    send(f'MATRIX SET {source+1} PA{dest//2} {"R" if dest%2 else "L"} 50')
                measure('reverse-half-gain', True)
                # Leave the patch: numbered matrix must preserve the same
                # eight-source routing, and mode changes must reach a live cue.
                send('PATCH 1 CLEAR')
                send('MATRIX CLEAR')
                send('AUDIOTRACK 1')
                send('AUDIOTRACK ' + choice)
                time.sleep(.6)
                measure('numbered-identity-after-live-switch')
                for source in range(count):
                    send(f'MATRIX SET {source+1} {8-source} 50')
                measure('numbered-reverse-half-gain', True)
                send('STOP')
            (work / 'transcript.json').write_text(json.dumps(transcript, indent=2), encoding='utf8')
            (args.out / 'results.json').write_text(json.dumps(results, indent=2), encoding='utf8')
    print(f'PASS: {len(results)} engine capture windows, each with eight outputs and stereo mix', flush=True)


if __name__ == '__main__':
    main()
