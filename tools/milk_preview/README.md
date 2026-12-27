# Experimental MilkDrop preview helper — off-air only

This is a standalone feasibility/acceptance tool, **not a new Deckboy source
type or a released capability**. Nothing in Deckboy's normal app build starts
or links to it. Only standard local .milk source text is attempted. .milk2
(double presets), .milk3, external texture packs, automatic preset switching,
and fit-to-show performance are not supported or claimed. Use trusted local
presets. A subprocess is fault containment, **not an OS or GPU security
sandbox**. A GPU driver hang can affect another process using that GPU.

## Build and run (Linux EGL/GLES prototype)

Requires C++20, CMake 3.27+, Python 3 (test only), EGL/GLES3 headers/libs and
an independently installed **shared** projectM 4.1.8 built for GLES. No new
dependencies are fetched or bundled by this tool. The user's normal Deckboy
build is unchanged.

```sh
cmake -S tools/milk_preview -B build-milk-preview -DCMAKE_PREFIX_PATH=/path/to/projectm-prefix
cmake --build build-milk-preview --parallel 2
ctest --test-dir build-milk-preview --output-on-failure
python3 tools/milk_preview/check_preview.py --helper build-milk-preview/milk-preview-helper --save-ppm /tmp/milk-proof.ppm
```

The test uses a newly authored small preset in this directory, and a synthetic
440 Hz diagnostic PCM stimulus versus silence. It renders nothing on-air and
plays no audio. The optional PPM is a vertically corrected RGB copy of the
last complete preview frame.

Known cloud configuration: Debian 13 software Mesa, GNU 14.2, projectM
v4.1.8 commit 4967dc003e5206d7df3ff447287f7609c47d2343 and projectm-eval
e8c311e86f4d8c082e96e02b6a33525034eee6d4. Built the shared library with
`ENABLE_GLES=ON, ENABLE_SYSTEM_PROJECTM_EVAL=OFF, ENABLE_PLAYLIST=OFF,
BUILD_TESTING=OFF, BUILD_SHARED_LIBS=ON` in a scratch prefix. For the
cloud's runtime-only GL installation, explicitly supplied installed GL/EGL/GLES
runtime paths and public Khronos headers to CMake; the bundled SOIL2 source
needed an extra `-DSOIL_GLES2` C flag to select its compatible header branch
instead of unavailable X11 headers. This is a local test configuration, not
a proposed upstream patch or production dependency recipe.

## Protocol and limits

The helper reads only an explicitly selected regular local .milk file:
max 256 KiB, no embedded NUL, [preset00] marker required. This is a
structural bound, not an authoritative preset parser; projectM supplies parsing.
No texture search paths are set and the client launches from a fresh empty
working directory. projectM's preset-load failure callback prevents publication.
The client is single-caller, preview/off-air only, never from the render or
audio thread.

* Fixed 320×180 RGBA8, 30 fps nominal projectM settings, **not a throughput
  guarantee**. Display image is bottom-up GL orientation.
* Child emits four-byte DBM1 handshake after successful initialization/load.
* Host submits little-endian uint32 frame count, 1–1600, followed by
  stereo interleaved IEEE float32 PCM in [-1,1]; 0 requests graceful stop.
  Helper validates bounds/finite samples and uses library's PCM chunk size.
* Each successful response is a little-endian uint32 consecutive sequence
  number followed by exactly 230400 RGBA bytes. No unbounded size fields,
  no queue, one request in flight. Client only retains the latest complete
  frame; failed or truncated data never replaces it.
* Deadline kills a hung child, clean shutdown reaps it. Future app controller
  must use a worker and display stale-frame status/black fallback rather than
  block show rendering. No programme audio is captured or modified here.

Acceptance run with actual projectM/Mesa: 12 varying complete frames; PCM
vs silence visible difference; malformed preset, .milk2, oversized counts,
nonfinite/truncated PCM rejected; graceful stop, startup and render-time
stall deadlines reaped child; last complete frame retained after timeout.
CTest 1/1 passes; no physical GPU, Windows/macOS, sustained show, external
texture, license packaging or full renderer claim.

## Dependency/licensing checkpoint

No third-party files, binary libraries, artwork or presets are included in
this directory. The fixture is original, GPL-3.0-or-later as this tool.
The projectM 4.1.8 core is LGPL 2.1 (upstream public headers 2.1-or-later);
its pinned projectm-eval submodule and bundled hlslparser license are MIT.
SOIL2/stb has public-domain or permissive grants; its etc1 utility carries
Apache-2.0. Bundled GLM and all transitive third-party notices/provenance
must be resolved against their exact files before shipping (this scratch
build is not a distribution). Keep external library replaceable, preserve
required licenses/corresponding source/relink rights; do not assume the
license of every community preset/texture. Do not copy MilkDrop3 source,
closed shaders, binaries, presets or textures into Deckboy.

Primary references:
- https://github.com/projectM-visualizer/projectm/tree/v4.1.8
- https://github.com/projectM-visualizer/projectm/blob/v4.1.8/LICENSE.txt
- https://github.com/projectM-visualizer/projectm-eval/tree/e8c311e86f4d8c082e96e02b6a33525034eee6d4
- https://github.com/projectM-visualizer/projectm/blob/v4.1.8/src/api/include/projectM-4/audio.h
- https://github.com/projectM-visualizer/projectm/blob/v4.1.8/src/api/include/projectM-4/core.h
- https://github.com/projectM-visualizer/projectm/blob/v4.1.8/src/api/include/projectM-4/render_opengl.h
- https://github.com/milkdrop2077/MilkDrop3/blob/main/README.md (feature inspiration only)

## Integration gates, in order

1. Keep optional helper disabled by default. Add platform-specific hidden
   context provider (Windows + Linux + macOS, including actual target GL
   profiles); process monitor with bounded asynchronous request/response and
   failure/timeout status. Use fresh generation on preset change, last-good
   frame only for same generation. No path or shader loading from audio/render
   callback. No on-air CPU bridge until actual dry-run performance supports it.
2. Reuse exact existing source rather than rebuilding audio analysis:
   `native/app/app_numeric_params.ipp:1863–1922` `followLfoBands` /
   `serviceLfoAudio` already publishes requested playlist/live level+three
   bands, and `native/core/audio_effects.hpp:196,241,290` implements FFT
   and third-octave/three-band operations. Avoid changing existing demand
   and auto-listen semantics. `native/core/deck_audio_ring.hpp:225`
   provides per-consumer deck PCM without advancing the record/stream cursor,
   `native/app/app_output_egress.ipp:2226–2381` already composes selected
   programme audio; `native/app/app_output_audio.ipp:116–150` is a device
   postmix callback and must not be blocked or used for subprocess I/O.
   Select Deckboy's existing post-mix PCM or explicit live input, via bounded
   copy/mailbox off audio callback. Preserve 48 kHz stereo/time and drop
   stale audio instead of waiting. Shared Deckboy beat/FFT/waveform feature
   snapshot (separate from projectM's internal analysis) should serve
   ISF/Shadertoy, modulation and manual preset cue beat-snap alike. No
   second independent OS capture.
3. First standard .milk preview only, explicit selected file, no external
   textures or auto-advance. Test 100+ repeated opens/failed swaps, process
   exit/kill/resizing, silent input, sustained stream, missing runtime,
   malformed script and stale-data recovery. Then optional cue/source
   integration with preview/TAKE continuity, save/reopen, explicit preset
   selection, manual NEXT and strict asset collection/validation.
4. GPU-native bridge separately per backend (GL texture is not an
   SDL_GPU D3D12/Vulkan/Metal texture); quantify upload/readback cost and
   latency with GPU timing + encoding preflight. Physical 30/60 Hz dry run,
   recording, streaming, dual output and audio underrun must all pass before
   promoting the preview source to on-air. Never claim arbitrary .milk
   compatibility; build an original/permissively licensed preset corpus,
   record exact supported/unsupported features. Do not relax gates.
