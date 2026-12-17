#!/bin/bash
# Where Mini's main loop spends a frozen frame: start it empty, ADD a clip,
# and sample the main thread's stack while the frame runs (the Pi runner held
# one frame 3-8 s, 12-17). Diagnostic only: always exits 0.
#   tools/mini_freeze_stacks.sh <deckboy-mini> [lib dir]
EXE=$1; LIB=$2
W=$(mktemp -d)
ffmpeg -v error -y -f lavfi -i testsrc2=s=640x360:r=25:d=8 -f lavfi -i sine=frequency=440:sample_rate=48000 -t 8 \
  -c:v libx264 -pix_fmt yuv420p -c:a aac "$W/clip.mp4" || exit 0
command -v gdb >/dev/null || sudo apt-get install -y -qq gdb >/dev/null 2>&1 || true
echo 0 | sudo tee /proc/sys/kernel/yama/ptrace_scope >/dev/null 2>&1 || true
LD_LIBRARY_PATH=$LIB:$LD_LIBRARY_PATH SDL_AUDIO_DRIVER=dummy SDL_VIDEO_DRIVER=offscreen \
  "$EXE" --plain --window --volume 0 --port 5875 > "$W/mini.log" 2>&1 &
P=$!
for i in $(seq 1 40); do python3 -c "import socket; socket.create_connection(('127.0.0.1',5875),1)" 2>/dev/null && break; sleep 0.25; done
python3 - "$W/clip.mp4" <<'PY' &
import socket, sys
s = socket.create_connection(("127.0.0.1", 5875), 3); s.sendall(("ADD " + sys.argv[1] + "\n").encode()); s.settimeout(15)
try: print("ADD answered:", s.recv(200))
except Exception as e: print("ADD:", e)
PY
ADDER=$!
for k in 1 2 3 4 5 6 7 8; do
  sleep 0.7
  echo "== sample $k"
  sudo gdb -p $P -batch -ex "thread 1" -ex "bt 25" 2>/dev/null | grep -E "^#" | cut -c1-220
done
# Only the ADD: a bare wait would wait for Mini too, which never exits (it hung
# the Pi job for 45 minutes on 12-17).
wait $ADDER 2>/dev/null
kill $P 2>/dev/null
echo "== mini log"; cat "$W/mini.log"
exit 0
