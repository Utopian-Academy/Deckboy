#!/usr/bin/env bash
# A small ffmpeg for Deckboy Mini's Linux downloads (x86_64 and ARM64).
#
# Mini only DECODES, so the general-purpose ffmpeg the desk ships -- every
# encoder, every external library, libavcodec alone 83 MB -- made "Mini" a
# 166 MB folder. This builds the same release (n8.1.4, the one the desk's build
# and Mini were compiled against, so the libraries are drop-in) with only what
# Mini uses: ffmpeg's own decoders, demuxers, filters and bitstream helpers
# (all built-in code, so they cost little; trimming them broke playback), the Linux hardware decoders
# (V4L2 memory-to-memory on a Raspberry Pi, VAAPI on a PC when present), and
# the one encoder and muxer Mini's subtitle extraction asks for (SRT), and
# raw video and audio out, for what Mini plays through the ffmpeg program
# (live streams, and anything the in-process decoder cannot open).
#
#   tools/build_mini_ffmpeg.sh [prefix]     # default /opt/ffmpeg-mini
set -euo pipefail
PREFIX="${1:-/opt/ffmpeg-mini}"
SRC="${TMPDIR:-/tmp}/ffmpeg-mini-src"
# x86 builds need an assembler for the hand-written decoders; ARM does not.
if [ "$(uname -m)" = x86_64 ] && ! command -v nasm >/dev/null; then sudo apt-get install -y nasm; fi
rm -rf "$SRC"
if [ "$(uname -m)" = aarch64 ]; then
  # ON ARM: RASPBERRY PI'S FFMPEG (12-17). Upstream's V4L2 decoder (the Pi's
  # hardware decoder) only hands out frames read into ordinary memory, and on
  # a Pi 3 reading one out takes 44-50 ms -- longer than a film frame lasts --
  # so Mini showed 20 fps of a 24 fps film. Raspberry Pi's own FFmpeg (what
  # Raspberry Pi OS ships; the same 8.1 libraries, drop-in) can hand the
  # decoder's buffers straight to the GPU (DRM PRIME), which Mini's zero-copy
  # display draws. Pinned to one commit of its 8.1.2 branch.
  RPI_FFMPEG_COMMIT=f60aae17021abae85b1ba9759e8b2da33f723902
  git init -q "$SRC"
  git -C "$SRC" fetch -q --depth 1 https://github.com/jc-kynesim/rpi-ffmpeg.git "$RPI_FFMPEG_COMMIT"
  git -C "$SRC" checkout -q FETCH_HEAD
  # Its V4L2 code names one format, P010, that the build machine's kernel
  # headers (Ubuntu 22.04: Linux 5.15) do not define; Linux 6 does, with this
  # code. Defined only where missing, so a newer machine uses its own.
  sed -i 's|#include <linux/videodev2.h>|#include <linux/videodev2.h>\n#ifndef V4L2_PIX_FMT_P010\n#define V4L2_PIX_FMT_P010 v4l2_fourcc('"'"'P'"'"', '"'"'0'"'"', '"'"'1'"'"', '"'"'0'"'"')\n#endif|' "$SRC/libavcodec/v4l2_fmt.c"
  grep -q "define V4L2_PIX_FMT_P010" "$SRC/libavcodec/v4l2_fmt.c"
else
  git clone --depth 1 --branch n8.1.4 https://github.com/FFmpeg/FFmpeg.git "$SRC"
fi
cd "$SRC"
./configure --prefix="$PREFIX" --enable-shared --disable-static \
  --disable-doc --disable-debug --disable-ffplay \
  --disable-encoders --enable-encoder=srt,subrip,text,rawvideo,pcm_s16le,wrapped_avframe \
  --disable-muxers --enable-muxer=srt,null,rawvideo,s16le,nut \
  --disable-devices --disable-indevs --disable-outdevs \
  --disable-lzma --disable-bzlib --disable-iconv --disable-xlib --disable-libxcb \
  --disable-sdl2 --disable-vulkan --enable-libdrm
make -j"$(nproc)"
sudo make install
# The notice travels with the build: this configuration is LGPL 2.1+
# (no --enable-gpl). package_mini_linux.sh looks for it here.
sudo install -Dm644 LICENSE.md "$PREFIX/share/doc/ffmpeg/LICENSE.md"
sudo install -Dm644 COPYING.LGPLv2.1 "$PREFIX/share/doc/ffmpeg/COPYING.LGPLv2.1"
sudo ldconfig
"$PREFIX/bin/ffmpeg" -hide_banner -version | head -1
du -sh "$PREFIX/lib"
