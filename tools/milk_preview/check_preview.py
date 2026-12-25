#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Opt-in off-air experimental IPC acceptance; never invoked by Deckboy.

One in-flight request, fixed frame bytes, no read from the live audio callback.
The caller receives only complete monotonically sequenced frames. Deadline
kills a wedged helper. A child process is not an OS/GPU security sandbox.
"""
import argparse
import math
import os
import queue
import struct
import subprocess
import tempfile
import threading
from pathlib import Path

W, H, MAX_PCM, FRAME_BYTES = 320, 180, 1600, 320 * 180 * 4


def read_exact(stream, size):
    data = bytearray()
    while len(data) < size:
        block = stream.read(size - len(data))
        if not block:
            raise EOFError("incomplete helper response")
        data.extend(block)
    return bytes(data)


class Preview:
    """Off-air test client only; never call on audio or render thread."""

    def __init__(self, helper, preset, timeout=8.0):
        self._dir = tempfile.TemporaryDirectory(prefix="deckboy-milk-preview-")
        self._p = subprocess.Popen([str(Path(helper).resolve()), str(Path(preset).resolve())],
                                   cwd=self._dir.name, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                   stderr=subprocess.DEVNULL, env={**os.environ, "EGL_PLATFORM": "surfaceless"})
        self._timeout = timeout
        self.seq = 0
        self.last = None
        self._closed = False
        try:
            if self._deadline(lambda: read_exact(self._p.stdout, 4)) != b"DBM1":
                raise ValueError("wrong visualizer protocol")
        except BaseException:
            self.close()
            raise

    def _deadline(self, call):
        result = queue.Queue(maxsize=1)

        def work():
            try:
                result.put((True, call()))
            except BaseException as err:
                result.put((False, err))

        thread = threading.Thread(target=work, daemon=True)
        thread.start()
        thread.join(self._timeout)
        if thread.is_alive():
            self._p.kill()
            self._p.wait(timeout=2)
            thread.join(2)
            raise TimeoutError("preview helper exceeded deadline")
        ok, value = result.get_nowait()
        if not ok:
            raise value
        return value

    def frame(self, stereo):
        if self._closed:
            raise RuntimeError("closed preview")
        n = len(stereo) // 2
        if not 0 < n <= MAX_PCM or len(stereo) != 2 * n or any(
                not math.isfinite(x) or abs(x) > 1 for x in stereo):
            raise ValueError("invalid PCM block")
        packet = struct.pack("<I", n) + struct.pack(f"<{2*n}f", *stereo)

        def transfer():
            self._p.stdin.write(packet)
            self._p.stdin.flush()
            seq = struct.unpack("<I", read_exact(self._p.stdout, 4))[0]
            if seq != self.seq + 1:
                raise ValueError("wrong frame sequence")
            return read_exact(self._p.stdout, FRAME_BYTES)

        try:
            data = self._deadline(transfer)
        except BaseException:
            self.close()
            raise
        self.seq += 1
        self.last = data
        return data

    def close(self):
        if self._closed:
            return
        self._closed = True
        try:
            if self._p.poll() is None:
                def stop():
                    self._p.stdin.write(struct.pack("<I", 0))
                    self._p.stdin.flush()
                    return self._p.wait(timeout=2)
                self._deadline(stop)
        except (OSError, TimeoutError, subprocess.TimeoutExpired):
            if self._p.poll() is None:
                self._p.kill()
                self._p.wait(timeout=2)
        finally:
            for stream in (self._p.stdin, self._p.stdout):
                stream.close()
            self._dir.cleanup()

    def __enter__(self):
        return self

    def __exit__(self, *_):
        self.close()


def signal(frame):
    # Pure 440-Hz diagnostic PCM; no music or playback.
    return [0.6 * math.sin(2 * math.pi * 440 * i / 48000)
            for i in range(frame * MAX_PCM, (frame + 1) * MAX_PCM) for _ in range(2)]


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--helper", required=True)
    p.add_argument("--preset", default=str(Path(__file__).with_name("deckboy-test.milk")))
    p.add_argument("--save-ppm", type=Path)
    a = p.parse_args()
    with Preview(a.helper, a.preset) as preview:
        frames = [preview.frame(signal(i)) for i in range(12)]
        assert preview.seq == 12 and all(len(x) == FRAME_BYTES for x in frames)
        assert len(set(frames)) > 1, "all preview frames identical"
        assert len(set(frames[-1][0::4])) > 4, "no visible red-channel variation"
        assert len(set(frames[-1][1::4])) > 4, "no visible green-channel variation"
        print("PASS actual .milk open; 12 complete varying RGBA frames, fixed 320x180")
        try:
            preview.frame([float("nan"), 0])
        except ValueError:
            print("PASS invalid PCM rejected in parent; previous frame preserved")
        else:
            raise AssertionError("NaN accepted")
        assert preview.last == frames[-1]
        if a.save_ppm:
            rgba = frames[-1]
            rgb = bytearray()
            for y in reversed(range(H)):  # GL bottom-up readback
                row = rgba[y*W*4:(y+1)*W*4]
                for x in range(0, len(row), 4):
                    rgb.extend(row[x:x+3])
            a.save_ppm.write_bytes(f"P6\n{W} {H}\n255\n".encode() + rgb)
    assert preview._p.returncode == 0
    with Preview(a.helper, a.preset) as silent:
        blank = None
        for _ in range(12):
            blank = silent.frame([0.0] * 2 * MAX_PCM)
        assert blank is not None
    light = lambda rgba: sum(rgba[0::4]) + sum(rgba[1::4]) + sum(rgba[2::4])
    print(f"signal RGB energy={light(frames[-1])} silence={light(blank)}")
    assert light(frames[-1]) > light(blank) * 1.25, "PCM stimulus didn't change visuals"
    print("PASS diagnostic PCM changes rendered output, against silent control")
    print("PASS graceful stop and helper reaped")
    with tempfile.TemporaryDirectory() as d:
        bad = Path(d) / "bad.milk"
        bad.write_text("invalid source")
        try:
            Preview(a.helper, bad)
        except (EOFError, ValueError):
            print("PASS malformed preset rejected, no frame published")
        else:
            raise AssertionError("malformed preset accepted")
        # Send invalid count straight to native process: no parent validation.
        r = subprocess.run([a.helper, a.preset], input=struct.pack("<I", MAX_PCM+1),
                           capture_output=True, timeout=10,
                           env={**os.environ, "EGL_PLATFORM": "surfaceless"})
        assert r.returncode == 5 and r.stdout == b"DBM1"
        print("PASS oversized packet rejected in native helper")
        r = subprocess.run([a.helper, a.preset], input=struct.pack("<I", 1)+b"\x00\x00",
                           capture_output=True, timeout=10,
                           env={**os.environ, "EGL_PLATFORM": "surfaceless"})
        assert r.returncode == 5 and r.stdout == b"DBM1"
        print("PASS truncated PCM packet rejected")
        r = subprocess.run([a.helper, a.preset], input=struct.pack("<Iff",1,float("nan"),0.0),
                           capture_output=True, timeout=10,
                           env={**os.environ, "EGL_PLATFORM": "surfaceless"})
        assert r.returncode == 5 and r.stdout == b"DBM1"
        print("PASS native nonfinite PCM rejected")
        unsupported = Path(d) / "double.milk2"
        unsupported.write_text(Path(a.preset).read_text())
        r = subprocess.run([a.helper, str(unsupported)], capture_output=True, timeout=10)
        assert r.returncode == 2 and not r.stdout
        print("PASS .milk2 rejected explicitly")
        # A disposable executable standing in for a wedged helper; Linux only.
        stalled = Path(d) / "stalled"
        stalled.write_text("#!/usr/bin/env python3\nimport time\ntime.sleep(30)\n")
        stalled.chmod(0o700)
        try:
            Preview(stalled, a.preset, timeout=0.2)
        except TimeoutError:
            print("PASS hung helper terminated by deadline")
        else:
            raise AssertionError("timeout not enforced")
        render_stall = Path(d) / "render-stall"
        render_stall.write_text(
            "#!/usr/bin/env python3\nimport struct,sys,time\n"
            "sys.stdout.buffer.write(b'DBM1');sys.stdout.buffer.flush()\n"
            "n=struct.unpack('<I',sys.stdin.buffer.read(4))[0]\n"
            "sys.stdin.buffer.read(n*8)\n"
            "sys.stdout.buffer.write(struct.pack('<I',1)+b'x'*230400);sys.stdout.buffer.flush()\n"
            "time.sleep(30)\n")
        render_stall.chmod(0o700)
        with Preview(render_stall, a.preset, timeout=1.0) as broken:
            good = broken.frame([0,0])
            try:
                broken.frame([0,0])
            except TimeoutError:
                print("PASS stalled frame deadline kills helper; last complete frame retained")
            else:
                raise AssertionError("frame deadline not enforced")
            assert broken.seq == 1 and broken.last == good and broken._p.poll() is not None



if __name__ == "__main__":
    main()
