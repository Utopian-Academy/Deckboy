# CLAUDE.md — Deckboy Quick-Reference for AI Sessions

This file gives Claude Code the architectural context it needs to work on Deckboy efficiently without re-reading everything each session. Keep it updated when significant new systems land.

---

## Build

**Windows (primary dev platform)**
```
cmake -B build/windows -G "Visual Studio 17 2022" -A x64 \
  -DCMAKE_TOOLCHAIN_FILE=<path-to-vcpkg>/scripts/buildsystems/vcpkg.cmake
cmake --build build/windows --config Release
```
Binary lands at `build/windows/Release/Deckboy.exe`; run from there (needs
`data/` in the working dir, resolved via walk-up).

**There is ONE Windows build tree.** There used to be two -- `build/windows`
from before the SDL3 migration and `build/windows-sdl3` created alongside it so
both could coexist. The migration finished in v0.77.0 and nobody deleted the
old one, so a stale 0.84.0 binary sat in the path this document pointed at and
caused two separate confusions: it was staged into an 0.86.0 zip, and it was
launched by an operator who then reported the new effects as missing. They were
not missing; they were not in that binary. Do not recreate the second tree.

**Quick rebuild (no reconfigure)**
```
cmake --build build/windows --config Release
```

---

## Shared working tree

Several sessions work in this one checkout at the same time, each with
uncommitted changes the others can see. Commit by naming files (`git add
<file>`), never `git add -A`. **Never `git pull --rebase --autostash` here, and
never `git stash` the tree:** the stash takes every session's work, and the
restore can be partial without saying so. On 2026-09-25 it put back one file of
six and reported success, while another session was editing the other five.
Push when origin has not moved (a push that is behind fails safely), and after
any git command that touches the working tree, compare `git status` with what
was modified before it.

---

## Version Flow

- Single source of truth: `VERSION` file (root)
- CMake reads it, generates `native/core/deckboy_version.hpp`
- CHANGES.md must have a dated entry for each version
- `private-notes/DEVNOTES.md` must be updated when architectural decisions are made
- Tag CI validates VERSION matches git tag before builds run
- **Never hardcode version strings** in source code

**The README and the site describe RELEASED versions only.** `README.md` and
`docs/` are the public pages (GitHub's front page and Pages): pushing them to
main announces whatever they say. Text for the next version (what's new, a
download button, a release link) waits in CHANGES.md "Unreleased" and is
written into the README and site in the release step, when James says
"release". `tools/audit_site_version.py` (CI) fails if either names a version
without a dated CHANGES heading. On 2026-11-24 both said "0.99.430" with 430
nowhere near done, and the README linked a release page that did not exist.

---

## Key File Map

| Path | Purpose |
|------|---------|
| `native/main.cpp` | The App class, the CLI and the UI helpers. The show file used to live here too |
| `native/core/project_file.ipp` | saveProject / loadProject — the whole `.deckboy` format. Included into anonymous namespaces in main.cpp and core/show_file.cpp. Both use core/show_helpers.ipp; non-desk consumers call deckboy::showfile::save/load from core/show_file.hpp. CTest show-file checks the standalone codec |
| `native/engine/media_engine.cpp/hpp` | Core playback: decode, transport, fade, transition |
| `native/engine/media_engine_patterns.ipp` | The static test patterns (bars, PLUGE, multiburst, the Pocket test card...), included by `media_engine.cpp` |
| `native/engine/media_engine_generators.ipp` | Generated pictures (Swirl, moire, Lumia, Illusion, ISF, Portal), the Portal and Shatter transitions, the music tracker's frame and the GPU source plans, included by `media_engine.cpp` |
| `native/core/types.hpp` | All domain types: `Cue`, `Deck`, `OutputTarget`, `Project` |
| `native/core/optical_lab.hpp` | Experimental pure CPU reference for Optical Laboratory: bounded raster, deterministic cue-time loops, thin-film/two-beam/polarizer models, independent CTest `optical_lab`. Offline compiler for the built-in GLSL in `native/engine/optical_lab_gpu.hpp` generates native payloads via `tools/build_optical_lab_shader.py` (CTest `optical_lab_gpu`); platform output testing is still required. |
| `native/core/numeric_params.hpp` | Shared source control metadata in `deckboy::params`: numeric IDs/specs, Cue read/write, conditional inspector rows and simple choices. Header-only; shader metadata comes from a host-installed `setShaderLookup` (the desk uses `isf::loadShader`). Theme-palette capture stays in the App wrapper. CTest `numeric_params` links no engine or main.cpp |
| `native/core/audio_effects.hpp` | The per-cue AUDIO chain: nine ordinary effects, the five that read `AudioEffectContext` (the picture, the geometry, the length, the video clock, the hold), and eight BENDS (crush, word, skip, rail, resolution, scrub, short, ouroboros) that damage the signal the way a corrupted file does. Runs on the audio thread between the cue's gain and the peak limiter. Verify with `--audio-fx-check` |
| Cross-domain effects | The loop runs both ways. On the picture side (`cue_effects.hpp`), `Databend` plays the frame through an audio chain and paints the result, and `Audioprint` draws the deck's played audio through the picture (`CueEffectContext::audioSamples`, filled only when `cueEffectStackDrawsWithAudio`). On the audio side, the `Audio` LFO shape follows `programAudioLevel01()` and the `Ouroboros` bend reads the post-effect picture. Put one of each on a cue and each bends the other |
| `native/core/constants.hpp` | `kOutputWidth/Height`, `kMaxVideoFrames`, `kAppTitle`, etc. |
| `native/core/scopes.hpp/cpp` | SDL-free video analysis: BT.709/BT.2020 NCL waveform/parades, vectorscope references, histograms and raw/filtered EBU R 103 gamut counts, on the R'G'B' frame or (`Bgra422View`) the 4:2:2 SDI/ST 2110 send. UI: `app/app_scopes.ipp`; the 4:2:2 encoder all three share: `core/ycbcr422.hpp`. Contract and standards: `docs/SCOPES_CORE.md`; generated-signal checks: CTest `scopes` / `tools/scopes_check.cpp` |
| `native/engine/gpu_scopes.hpp/cpp` | The scopes' 8-bit analysis as a compute shader on the output's capture texture; only the counts come back. EXACT: on the monitor's axes every bin is an integer ratio (`exactCoefficients`), so the shader equals `analyze(Rgba8View)` bin for bin -- `tools/scopes_gpu_check.cpp` proves it on every 8-bit colour, and `check_scopes.py --gpu` runs the app-level signals through it (the default run uses the software renderer, which has NO GPU analyser, so it only ever tests the CPU). Backends: Direct3D 11 and SDL_GPU (Metal/Vulkan/D3D12) from ONE shader, `gpu_scopes.hlsl` (+ `gpu_scopes.metal`, line for line); edit both, then `py -3 tools/build_scopes_shaders.py` (CI `--check`s the embed's hash). SDL_GPU's renderer submits only at present, so its analysis is issued one present late (`sdlSubmit` stages). 4:2:2 wire and HDR stay on the CPU. `DECKBOY_CPU_SCOPES=1` forces the CPU. Wired in `scopesGpuFrame` (`app_scopes_pipeline.ipp`) |
| SHADERS AS A SOURCE (ISF: `native/engine/isf.hpp/cpp`, `native/core/isf_cue.hpp`, `native/app/app_isf.ipp`) | A `.fs` file (GLSL + a `/*{ JSON }*/` header of INPUTS) as a cue (2026-11-14): path `pattern://isf:<file>` (`normalizePatternTypeId` returns `isf` BEFORE it lowercases, so the file keeps its case; the file is `isf::pathFromCuePath`). `isf::parseShader` reads the header and WRAPS the body as one GLSL 450 compute shader (inputs are members of one std140 block, `TIME`/`RENDERSIZE`/... are block members, `gl_FragCoord`/`gl_FragColor`/`main` are renamed by token, y is flipped on write, `#line` keeps the file's own line numbers); `compileShader` (glslang -> SPIR-V, SPIRV-Cross -> HLSL SM5 for Direct3D 11 and MSL for Metal, offsets read back from the SPIR-V) runs once per file version (`loadShader` caches by size + mtime). `DECKBOY_ISF` (CMake, default ON) fetches both at pinned tags; OFF still builds and the cue says why it cannot run. V1: ONE pass, NO image inputs, no persistent buffers (refused with a reason shown on the cue); no Direct3D 12 (needs DXIL). It rides the GPU SOURCE pipeline: `SourcePlan::Isf` carries the shader, four floats per input (LFOs applied by `isf::cueValues`), time and frame; `runGpuSource` packs the block itself (full size and the desk copy's), `d3d11Isf` / `sdlIsf` build one pipeline per shader id per device. `planGpuSource` returns false for a shader that cannot run, so the CPU path draws `buildPatternFrameInto`'s card with the reason. Cue values are `Cue::isf` (by input name, appended to the cue record at vs+191); rows are `NumericParam` ids `kIsfParamBase + input*4 + component`, floats' LFOs `kIsfLfoPackBase + input`. Remote: `SHADER`. Shipped shaders: `data/shaders/`. Checks: `--smoke` (CPU: every shipped shader compiles and cross-compiles) and `tools/check_isf.py` (the card: an exact colour, orientation, every shipped shader, the app) |
| GPU SOURCES (in `gpu_effects`) | A generated source made on the card (2026-11-13, Lumia first): `MediaEngine::planGpuSource` works out the frame's small inputs from the SAME code the CPU builder runs (Lumia: `lumiaWithFrame` traces once per moment per cue, and both `lumiaDraw` and the plan read that trace), `runGpuSource` (kernel `sourceMain`, both shaders) draws the full size. The engine makes a plan only while `setSourcesOnGpu` (app: `deckSourcesCanStayOnGpu`, every live output runs GPU effects) and the cue has no CPU look (grade, key, effects, a sound reading the picture); `DecodedFrame::gpuSource` then carries it, `pixels` is a SMALL picture of the same moment for the desk, scopes and Web Monitor, and `logicalWidth/Height` the full size -- the output places by that. Slot = the deck's effects slot (so a transition's kept look works unchanged). `DECKBOY_CPU_SOURCES=1` forces the CPU. Check: `tools/check_gpu_sources.py` (`--gpu-source-dump` against `--pattern-dump`, then a 1080p output in the app). A new source: a kind in `SourcePlan`, its case in `planGpuSource` + `patternMadeOnGpu`, the same arithmetic in both shaders. A source with nothing to trace is ONE pass (Illusion: `illusionStep` makes the moment's numbers, `buildIllusion` and `illusionMain` both draw from them, every size a share of the short side so the desk copy is the same picture; `lumiaPasses` returns just that pass). NEW KERNELS: add the name to `kEntryNames` only -- `tools/build_effects_shaders.py` reads its list from there and embeds a by-name table, and `--check` (CI) fails on a kernel with no code or no SPIR-V. Before 2026-11-18 the script kept its own list; `bendMain` was missing from it and Direct3D 12 and Vulkan lost every GPU effect in 0.99.428-429 THE SUTEKH TIME TUNNELLER (2026-12-19) keeps its whole frame on the card: `sutekh::stepFrame` moves the tunnel and works out every number (the CPU picture and the plan both start from it), `packForCard` lays them in `tab` (the recipe first, in `SUTEKH_RECIPE_FIELDS` order: the shaders read it as `SR_<field>`, and `build_effects_shaders.py` fails when those defines are out of step with the macro -- add a recipe field to both shader files with it), and `sutekhPasses` runs scan lines, the main pass, glow, composite and the draw from the slot's five buffers (layout in gpu_effects.hlsl; the feedback pictures and the 16-frame store live there across frames). The beam is drawn on the CPU and sent with the moment. Its plan is drawn at the size the CPU picture is (halved above 1200 rows). Stills: `DECKBOY_SOURCE_WARM=<n>` gives `--pattern-dump`/`--gpu-source-dump` n frames of history first, `DECKBOY_SOURCE_EVERY=<prefix>` writes each of them |
| `native/engine/gpu_effects.hpp/cpp` | Picture effects as compute shaders (2026-11-12): 25 of the effects (the channel-table ones, threshold, colour, colour replace, vignette, grain, channel offset, mirror, luma key, edges, the five warps, mosaic, blur, glow, sharpen). A layer's stack runs here only when EVERY effect in it has a GPU version and the output's renderer is Direct3D 11 or SDL_GPU (Metal, Direct3D 12; Vulkan needs SPIR-V, which the Windows SDK's dxc cannot make). Anything else, any GPU failure, and `DECKBOY_CPU_EFFECTS=1` take the CPU path, which stays the REFERENCE: `tools/check_gpu_effects.py` runs every GPU effect against `--effect-dump` (`--gpu-effect-dump` is the GPU half; `DECKBOY_OUTPUT_RENDERER=gpu SDL_GPU_DRIVER=direct3d12` tests the SDL_GPU path on Windows). Table effects get their tables by running the CPU effect on a grey ramp, so they are exact. Shaders: `gpu_effects.hlsl` + `gpu_effects.metal` line for line, embedded by `tools/build_effects_shaders.py` (CI `--check`s). A GPU look a transition needs is read back once, when the cue changes (`layerGpuLooks`). A deck whose sound reads the picture (Ouroboros) stays on the CPU. FROM THE DECODED PICTURE on Direct3D 11 (2026-11-12): when every live output runs GPU effects (`deckEffectsCanStayOnGpu`, told to the engine each tick by `MediaEngine::setEffectsOnGpu`), a cue whose every effect has a GPU version no longer asks for RGBA -- its decode stays NV12, zero-copy, and `runGpuEffectsNv12` converts (the frame's own matrix and range, `nv12Constants`) and reduces it in `nv12Main`; a CPU NV12 frame that cannot do that is converted to RGBA first (`nv12AsRgba`), never shown without its look. 10-BIT SDR (P010, which SDL cannot wrap) goes through Direct3D 11's VIDEO PROCESSOR on the decoder's own surface (`runGpuEffectsDecoded`, `videoProcess`: an input view on the array slice, no copy, the frame's own colour space), with effects or with none -- a shader view on a P010 texture crashed inside the NVIDIA driver. Transitions: an outgoing GPU look is kept on the card (`heldGpuLookTextures`, read back only for portal/shatter/clouds/ghastly), and a playing outgoing clip on the same device is drawn from a wrap of its own (`transitionGpuWraps`) instead of being downloaded every frame. `check_fx_shrink --against cpu [--tenbit] [--style portal]` covers all three. PORTAL, SHATTER, CLOUDS AND GHASTLY run their per-pixel pass on the card too (2026-11-12, `runGpuTransition`, kernel `transMain`): each frame's small inputs (blob field, shard table, cloud field, wisp line) come from `MediaEngine::planGpuTransition`, the same `prepare*` code the CPU builders run, packed into one float texture; the outgoing picture reaches the card once per frame that changes it (a kept look is copied, a decoder frame goes through the video processor, pixels in memory are uploaded). 4K outgoing draw: 46-55 ms -> 3.4-5.8 ms. Outputs only, not the preview. `DECKBOY_CPU_TRANSITIONS=1` forces the CPU builders, which stay the reference: `tools/check_gpu_transitions.py` compares `--gpu-transition-dump` with `--transition-dump` (D3D11, D3D12 and Vulkan all matched; Metal untested). A new style: a `prepare*` function, a case in `planGpuTransition`, the same arithmetic in both shaders. Adding one: a kind in `planEffect`, the same arithmetic in both shaders, `supportedKind`, and `EFFECTS` in check_gpu_effects.py. AN EFFECT THAT REMEMBERS (Melt, 2026-11-13): K0/K1 are the only buffers that live across frames -- half size, made only while a plan has a `Pass::kept` pass. A step pass (`kept = 1`) is seeded by an init entry when the slot's kept picture is new, its `keptKey` (size, direction) changed, or the frame went back or jumped (a new cue); it is skipped on the same frame (paused, a second output); otherwise it steps K[cur] into the other and that becomes current. A show pass (`kept = 2`) reads K[cur]. One per stack (`gpuEffectsSupportStack`). 8 bits with dithered rounding where the CPU keeps 16, so the check allows Melt mean 0.6. AN EFFECT WHOSE STATE STAYS ON THE CPU (Mega Ripple, 2026-11-26): `planEffect` gets the effect's `effectState` slot and runs the CPU's own `megaRippleWater` (the simulation, honouring `stateHold`), then hands the result to the card as `Pass::table`, a float texture bound as a THIRD sampled texture (`table`, t2/s2; Metal texture(2), output at texture(3)). Only the kernels after `kCoreEntries` are built with three samplers, and apart: if they fail, Mega Ripple alone stays on the CPU (`gMripGpuOk`). Every GPU call site must pass `ctx.effectState` and `stateHold` like the CPU path, or the plan refuses. `--gpu-effect-dump ... [frame] [passes]` carries the state across frames, as the CPU dump does (`PASSES_FOR` in check_gpu_effects.py). Entry names must end in `Main`: build_effects_shaders.py names a blob by stripping the last four letters |
| THE ENCODER (`core/media_encode.hpp`, `core/media_encode_run.cpp`, `app/app_encoder_page.ipp`) | Settings > Encoder (rebuilt 2026-12-23). EVERY DECISION IS IN `media_encode.hpp`, with no I/O: the format table (`formats()`), the jobs (`goals()`), `planEncode` (what a clip becomes: attempts in order, card first and CPU last, filter, notes, what the result must be), `checkResult` and `checkPictures` (the verdict), `failureReason` (ffmpeg's log to a sentence). `encodeMedia` runs a plan: a hidden `.deckboy-*` part file, ffmpeg's exit code, the checks, and only then the final name (`freeName`, never over another file). A sentence for the operator is a `phrase("... {1}", {...})`, drawn by `sayPhrase`; the audit reads `phrase(` like any drawn string. `finishConversion` -> `EncoderDone`; a cue changes file in `serviceCueSwitches`, by cue id and only off air; `Cue::originalPath` (keyed line `cue_original`) is the way back (`useOriginalFile`). `cueConvertReason` goes by a timed decode (`playTests_`), not by the codec's name. The page hands out ids from ONE block (`encoderHit`, `kSettingsActionEncoderHitBase`): add a control by drawing it and calling `encoderHit`. A new format or setting: the table or `setByName`, then `tools/media_encode_check.cpp` and `tools/check_encode_formats.py` (every format on awkward clips, colour included). In the app: `tools/check_media_encoder.py` A PATH IS NEVER ASKED ABOUT FROM THE MAIN THREAD: `fileLook_.look()` (`core/file_look.hpp`) gives the last answer, or Silent for a drive that dropped out, and a worker on such a drive is let go of (`runDetached`). `tools/check_encoder_silent_drive.py`. |
| DIRECTION (`Cue::playDirection`, `core/direction_bake.hpp`) | Forward / reverse / bounce on a video cue (2026-11-14). A reversed or bounced COPY of the cue's in-to-out range is made once by the encoder queue (`queueDirectionCopyForCue`, `runDirectionBake`) and played instead of the file: `MediaEngine::directionCopyFor` (copy fits = `cueDirectionCopyFits`: same direction and trim, `cueDirectionKey`), and `playedRangeFor` gives the range that plays (the whole copy). The bake reverses the range in 4-second PIECES (ffmpeg's reverse filter holds every frame it reverses) with `-ss`/`-t` BEFORE `-i` (after it, `-t` only cuts the output and reverse reads to the end of the file), PCM sound so the stream-copy join has no gaps, H.264 (ProRes 4444 with alpha). Bounce leaves out the two turnaround frames. A file whose every frame stands alone (libav's `AV_CODEC_PROP_INTRA_ONLY` AND every packet a keyframe) gets a LOSSLESS copy first: `engine/direction_remux.cpp` writes the range's packets in reverse order (no decode, no encode; seconds), the sound is reversed by ffmpeg and joined by stream copy; anything else, or a build without libav, falls back to the encode. The update loop queues a copy for the selected and live cues once their direction and trim have held still 1.5 s. Remote: `DIRECTION`. Check: `tools/check_direction.py` (frame numbers in the copies and on a recorded output) |
| HDR INPUT OFF THE CARD (`DecodedFrame::hdrLinear`, 2026-12-23) | An HDR clip the CPU converts (`core/hdr_to_sdr.hpp`: every HDR clip on macOS and Linux; on Windows HLG and anything not decoded zero-copy; HDR stream feeds off Windows) keeps its highlights on an HDR output: while `anyOutputRunsHdr()`, `MediaEngine::setHdrLinearWanted` makes the decoder (`VideoPipeline::setHdrLinear`) and the feed thread write the picture in linear light too (RGBA half floats, BT.709, 1.0 = 203 nits, before the roll-off) in the same pass, and `drawLayerHdrLinear` draws it on HDR outputs from an RGBA64_FLOAT texture with SDR white 1 and HEADROOM 1 (PQ's headroom made SDL squeeze it into the compositor's: 4000 nits sent at 191). `pixels` stay SDR for everything else; a grade, key or effects keep the SDR picture. `Converter::row` is the fast path and `Converter::pixel` its reference: change both, `tools/hdr_convert_check.cpp` (ctest `hdr_convert`) holds them within one 8-bit step. Check: `tools/check_hdr_cpu_input.py` (Direct3D 11 and SDL GPU on Vulkan, PQ in software and HLG) |
| LIVE UPSCALE (`Cue::liveUpscale`, in `gpu_effects`) | The graphics card's own video upscaler on a video cue as the output draws it bigger than its own size (2026-12-23). Direct3D 11 video processor + each maker's published extension: NVIDIA RTX Video Super Resolution (GUID d43ce1b3..., needs Video Super Resolution on in the NVIDIA app) and Intel's (GUID edd1d4b9...). A driver can take the request and do nothing, so `liveUpscaleProbe` scales a test picture off and on and only a changed picture counts (`works`); `drawLiveUpscaled` (app_render_output.ipp) runs only on 8-bit SDR NV12 zero-copy frames without effects and notes why not (`LiveUpscaleSeen`, the inspector row and `LIVEUPSCALE STATUS`). `--live-upscale-check` probes every card in the machine; `tools/check_live_upscale.py`. A card that takes more than half a frame is dropped until the next take (`OutputRuntime::liveUpscaleOff`, keyed on `MediaEngine::cueTakenAt`; `DECKBOY_LIVE_UPSCALE_SLOW=1` tests it on a fast card). `DECKBOY_LIVE_UPSCALE_ASSUME=1` treats a card that took the request as working, to test the draw path on a card whose upscaler is off. Not on macOS or Linux (no upscaler to ask) |
| `native/platform/link_session.hpp/cpp` | Ableton Link (vendored header-only in `native/extras/link`, `ENABLE_LINK`, default ON; the .cpp is a stub when OFF). The VJ beat clock: `vjBeatCount()` is the Link session's beat when `vjLinkEnabled`, else the tapped grid; LFOs, the beat light and quantised takes all read it. A peer's tempo is copied into `vjTempoBpm` each frame (`serviceVjLink`); TAP/BPM propose to the session. Quantise arithmetic (no SDL): `core/vj_clock.hpp`. Tested against Ableton Live 12 on Windows (2026-11-14: 1 peer, VJ BPM 133 moved Live's tempo). Live on Windows hides its LINK button unless its driver type is ASIO |
| `native/platform/ndi_api.hpp` | NDI send runtime (dynamic load) |
| `native/platform/ndi_trigger_api.hpp` | NDI recv + find runtime (dynamic load) |
| `native/platform/integration_backend.cpp` | Backend catalog for ATEM/NDI/MTC/LTC/Art-Net |
| `native/platform/capture_backend.cpp/hpp` | Source capture (camera/window/screen). Windows WINDOW capture is Windows.Graphics.Capture via ffmpeg's `gfxcapture` (DPI-correct, follows the window, ignores occlusion), selected by HWND; gdigrab is the desktop/region path and the automatic fallback. WGC is REPAINT-driven, so the engine's `serviceWindowCaptureWatchdog` nudges a silent window and swaps to the fallback if nothing ever arrives |
| `native/platform/pdf_import.hpp/cpp` | Slide decks. A PDF imports as one image cue per page, rendered once at import via each platform's OWN engine -- `Windows.Data.Pdf` (Edge's), CoreGraphics (Preview's), `pdftoppm` on Linux -- so nothing is bundled and nothing during a show depends on a document renderer. PowerPoint flattens builds and drops transitions on export; capture it live with a window-source cue instead. CoreGraphics' `CGPDFPageGetDrawingTransform` only scales DOWN, so the Mac sets the scale itself (every Mac slide came in at a quarter width from v0.89.0 to 0.99.421); `pdftoppm` needs `-cropbox` and `-scale-dimension-before-rotation` to match the other two; `tools/check_pdf_render.py` renders known pages on all three in CI |
| `native/app/app_render_settings.ipp` | Settings modal render |
| `native/core/dj_mix.hpp`, `native/app/app_dj_mix.ipp` | DJ decks' mixer: the crossfader's law for sound (`Project::vjSoundCurve`: off, smooth equal power, cut) multiplied into each deck engine's master gain every tick (`deckSoundGain`), and each deck's three-band isolator (Linkwitz-Riley 4th order at 250 Hz and 2.5 kHz, KILL at -40 dB, gains glide over ~5 ms, idle until a band first moves) run in `MediaEngine` stage 1b before the limiter. Saved as `vj_sound` and `deck_eq` lines. CTest `dj-mix`; app check `tools/check_dj_mix.py` |
| `native/core/tempo_detect.hpp`, `native/app/app_dj_tempo.ipp` | DJ decks' tempo: onset envelope, autocorrelation candidates, a comb over the tempo's family (x2, /2, 3:2...) and a fine comb for BPM and first beat; CTest `tempo-detect` on made-up tracks. The app decodes 4 min mono 11025 Hz via ffmpeg on a worker, stores `Cue::detectedBpm`/`firstBeatSeconds` (vs + 249), and `TEMPO SYNC` sets `playbackSpeed` (atempo, pitch kept) to `vjTempoBpm`. A quantised take in VJ mode starts a track with a tempo on its matching beat (`beatAlignedStart`, `MediaEngine::setNextStartOffset`). App check: `tools/check_dj_tempo.py` |
| `native/app/app_settings_actions.ipp` | Settings action handler (`handleSettingsClick` and its Part2/Part3), included by `app_render_settings.ipp` |
| `native/app/app_render_output.ipp` | Output compositor → window/NDI/DeckLink/Spout blit |
| `native/app/app_presenter_view.ipp` | The presenter screen and the prompter, included by `app_render_output.ipp` |
| `native/app/app_render_titles.ipp` | Lower thirds and text cues drawn on an output, included by `app_render_output.ipp` |
| `native/app/app_test_card.ipp` | The output test card and its movie export, included by `app_render_output.ipp` |
| `native/app/app_output_mgmt.ipp` | Output lifecycle: windows, displays, audio devices and patching, runtimes, warp. Includes the three below where their code used to stand |
| `native/app/app_output_audio.ipp` | The system playback device, the output limiter and card effects, the main audio device, LTC out and in, audio input |
| `native/app/app_output_egress.ipp` | Recording, SRT/RTMP streams, the ffmpeg stream writer, the preview tap, HDR readback, `sendOutputStreamFrame()` |
| `native/app/app_output_network.ipp` | NDI (with key and tally), DeckLink, Spout, ST 2110 + PTP, the NMOS node |
| `native/platform/output_backend.hpp/cpp` | Output backend catalog + route planning |
| `native/platform/nmos_node.hpp/cpp` | NMOS IS-04 registration + Node API and IS-05 Connection API for the ST 2110 senders. Own HTTP server + registration threads. Tear down ONLY via `shutdownNmosNode()` — see DEVNOTES |
| `native/platform/siphon_spout.hpp/cpp` | Spout (Windows) / Syphon (macOS) texture sharing |
| `native/platform/syphon_input.hpp/.mm` | SYPHON RECEIVE (macOS, 2026-12-23): a Syphon/Spout source cue on the Mac, the twin of `spout_input` (BGRA frames to `MediaEngine::pushAppTextureFrame`). Syphon's CLIENT classes are built from Syphon-Framework's own sources (BSD, FetchContent at a pinned commit, eleven files, ARC + its prefix header; `DECKBOY_SYPHON_INPUT`, default ON) so CI compiles it with no framework installed; with `ENABLE_SIPHON` the installed framework is used instead. The frame is the client's IOSurface, locked and read (no GL, no Metal); a 0.5 s timer on its own queue connects, and reconnects when the server goes. `SyphonServerDirectory` must first be made on the MAIN thread (its distributed notifications arrive on that run loop). `SYPHON LIST` lists servers. `package_macos.sh` ships `LICENSE-Syphon.txt`. NOT RUN ON A MAC YET |
| `CHANGES.md` | User-facing changelog |
| `MANUAL.md` | The manual. **It is also a published web page** — `docs/manual.html` is GENERATED from it by `tools/build_manual_page.py`, and CI fails if the two have drifted. Edit the manual, then run the generator and commit the page. Do not hand-edit `docs/manual.html` |
| `private-notes/DECISIONS.md` | The decision log: every decision with who made it (James or Claude). James's are binding and win on conflict. Moved out of the repo root 2026-09-12 — it carries bugs and root causes, which public repo text does not |
| `private-notes/DEVNOTES.md` | Internal architectural decisions (must be kept updated). NOT in the public repo — `private-notes/` is gitignored and carries its own local git history. See `private-notes/README.md` |
| `docs/CODEMAP.md` | Full structural code map: file inventory, data flow, threading model |
| `docs/VERSION_FLOW.md` | Version flow doc |
| `tools/package_windows.ps1` | Build portable `dist\Deckboy-<VERSION>-windows-x64.zip`. Defaults to `build\windows\Release` — pass `-BuildDir` if you built elsewhere. It verifies the binary reports the VERSION it is named after and refuses otherwise |
| `tools/audit_warnings.py` | Fail the build on a name that hides another or a local nothing reads. Reads a build log (MSVC or GCC/Clang), exempts `native/extras/upstream`. CMakeLists promotes just those warnings out of level 4, where the several hundred int-to-float conversions into SDL's float APIs would bury them |
| `tools/audit_encoding.py` | Fail on text that went into the source encoded TWICE and draws as mojibake (the effect arrows, then the Orientation button's degree sign — neither caught by a compiler, a test or a screenshot). A second, ADVISORY check lists non-ASCII inside drawn string literals |
| `tools/audit_actions.py` | Find dead controls: QuickActions with no handler, actions nothing can fire, duplicate settings action ids, and an id inside another control's `Base .. Base + N` range. `--strict` fails on unreachable actions too. Run it before claiming a control works |
| `tools/check_preview_effects.py` | Sweep every pixel effect through the CONTROL PREVIEW with **no output armed** (seeks + pauses so each case is the same frame). `check_effects.py` only proves an effect reaches the recording, which is the output's composite -- it cannot see a preview-only fault |
| `tools/check_effects_offline.py` | Run every effect through `--effect-dump` on one picture: seconds, exactly repeatable, and `--sheet` writes a contact sheet. Use this while WRITING an effect -- the app-driven sweeps cost minutes and land on whatever frame the seek reached. `--params` is the only gate that catches a control which does nothing -- it caught SHATTER arriving completely inert after twelve days in shipped builds. All three modes (plain, `--params`, `--animation`) run in CI on every push as of 2026-09-17, on the Linux feature build |
| `tools/linux_build.sh` | Dependencies + build on a fresh Debian/Ubuntu box, including building SDL 3.4 from source where the distro's is older |
| `tools/record_rate_check.py` | Record a known duration and count what landed in the file: frames delivered vs owed, plus the app's own dropped-frame alarm. `--renderer` / `--readback` pin the backend so one platform's behaviour can be measured from another |
| `tools/deckboy.iss` | Inno Setup Windows installer (Start Menu, `.deckboy` assoc, uninstaller). Needs the zip packager's staging dir. `iscc /DDeckboyVersion=<ver> tools\deckboy.iss` |
| `tools/package_macos.sh` | macOS `.app` bundle → `.zip` AND `.dmg` (drag-to-Applications). Relocates dylibs to Frameworks, re-signs ad-hoc AFTER `install_name_tool` (order is load-bearing), bundles libltc + builds `.icns` |
| `tools/package_linux.sh` | Portable Linux `.tar.gz` (bin/lib/data + `$ORIGIN` RPATH). Host provides GPU/X11/audio/glibc/libstdc++ — see comments |
| `tools/package_linux_appimage.sh` | Single-file `.AppImage` (wraps the portable tree; fetches appimagetool) |
| `docs/PACKAGING.md` | The full per-platform packaging/installer guide — read this first for anything build-distribution |
| `native/core/system_browser.hpp` | Cross-platform `openExternalUrl()` for dep prompts |
| `native/core/sdl_compat.hpp` | SDL3 compat layer: int-rect draw overloads, display-index helpers, `deckboyCreateTexture*` (nearest scale), audio pause helper |
| `native/engine/libav_decoder.hpp/.cpp` | In-process libav decode pipelines (v0.78.0): d3d11va zero-copy video, audio→s16/48k, D3D11 interop helpers. Behind `DECKBOY_INPROC_DECODE` |
| `native/app/app_overlays.ipp` | `renderDependencyPrompt()` + detection helpers (`ndiRuntimeAvailable` etc.) |
| `native/core/media_browser.hpp` | One folder listed for adding media (up, folders, playable files; type-to-narrow by every word), SDL-free. The desk's media browser (`openMediaBrowser` in app_cue_import.ipp) and Mini's A browser both use it, so they agree. CTest `media-browser` |
| `native/app/app_music_tracker.ipp` | The tracker's MUSIC mode: screen, keys, drops, render, `MUSIC` remote verbs |
| `native/core/music_tracker.hpp`, `music_engine.hpp`, `poop_import.hpp`, `music_live.hpp` | Music mode's song format, engine (sample clock, picture and sound from one timeline), `.poop` import, and the one live engine the desk and a deck share. SDL-free; checked by `tools/music_tracker_check.cpp` |
| `native/app/app_colour_picker.ipp` | The effect colour picker: a chip on every colour row (`cueEffectParamIsHue` = a 0-1 hue slot, `cueEffectColourSlot` = the row carrying the effect's whole `CueEffect::colour`), the panel, typed colours (`core/named_colours.hpp`: hex, R G B, CSS, RAL, the operator's own CSVs in `stateDir()/colours`; NO Pantone is bundled), and PICK FROM SCREEN (`platform/screen_colour`: a low-level mouse hook + desktop DC on Windows, NSColorSampler on the Mac, X11 root or the desktop portal on Linux). `DECKBOY_TEST_SCREEN_PICK=#rrggbb` stands in for the screen in `tools/check_colour_picker.py`; `--colour-check` is the headless half. A new effect that draws a colour: return its row from `cueEffectColourSlot`, read `fx.colour`, keep white meaning what the effect did before, and add it to `COLOUR_EFFECTS` in `check_effects_offline.py` |
| `companion-module-utopianacademy-deckboy/` | Bitfocus Companion module (Node/ESM). Polls `STATUS` for tally/feedbacks; `npm test` covers the parser against a captured reply |

## Program-Monitor Tap (v0.81.0)

The control window's preview is sampled from the **output's** finished composite,
not the decoder. `captureOutputPreviewTap()` (`app_output_egress.ipp`) renders
`compositorTexture` into a small target on the output renderer and reads it back
once per presented frame; `app_update.ipp` uploads it to `controlPreviewTex_`.
Two invariants: the tap is taken **before** warp/AOI -- the monitor is the
programme, not one projector's correction of it -- EXCEPT while the warp editor
is open on that output's own warp (`previewTapShowsWarp`): then the tap is the
window's present drawn small, so the warp shows and the handles (drawn where
the corners land) sit on the picture's corners. `previewTapWarped` marks such a
tap; the mesh heightfield skips it. `warpEditTarget` maps handles to the
letterboxed PICTURE rect (`cuePlacementFor` with no cue), not the monitor
panel, or they sit off the picture by the bars. And `controlPreviewIsComposite_` tells
`app_render_main.ipp` to draw it **without** re-applying cue geometry — the
composite already has it baked in. When no window output is armed it falls back
to the old decoder-frame path. Don't restore the ~10fps hwframe-download path as
the primary source; that was the "preview lags the output" bug.

**The fallback must apply the cue's look itself** (`applyCueVisualEffectsToPixels`
+ `applyCueEffectStack` in `app_update.ipp`). The tap gets the grade and the
effect stack for free because it is sampled from the finished composite; the
decoder frame is raw. When the fallback uploaded it untouched, effects appeared
only once an output was armed. `tools/check_preview_effects.py` guards this: it
never arms an output.

## Who paces a present (Windows)

Every renderer Deckboy uses keeps ONE frame in flight: SDL 3.4's Direct3D 11
backend calls `SetMaximumFrameLatency(1)` on a two-buffer flip chain, its
Direct3D 12 backend sets latency 1 on a waitable chain, and the GPU renderer
calls `SDL_SetGPUAllowedFramesInFlight(1)`. So a present waits until whatever
consumes that window's frames has taken the last one -- **with vsync off too**:
vsync off presents with `DXGI_PRESENT_ALLOW_TEARING` and no `DO_NOT_WAIT`, so
the desk's present still blocks. A window flipped straight to its screen
(independent flip) is consumed at that screen's vblank; a COMPOSED window is
consumed by DWM on DWM's clock, which follows one screen. With the desk at 60 Hz
and an output on a 59.94 Hz screen (2026-11-01), the loop ticked at 60, and one
output present every ~17 s (the beat) came a refresh late. To see which case an
output is in, run with `DECKBOY_PRESENT_TRACE=<file>` and read the file with
`tools/present_trace_report.py`. STATUS's `paced_hz=` is the rate its presents kept,
to compare with `target_hz=`, alongside `compositor_hz=`, `same_gpu=`,
`covers_screen=` and `windows_above=` (`checkOutputPresentClock`, `platform/display_topology`).
An output keeping the compositor's clock while its screen runs at another rate
gets a warning toast once. What keeps it composed on 2026-11-01's screens:
Windows' taskbars sit over it whenever the desk has the focus, because SDL 3.4
places a full-screen window `HWND_NOTOPMOST` unless it is always-on-top, and
its "exclusive" full screen is only a display-mode change on that same window
(no SDL renderer calls `SetFullscreenState`). Raising the output once and an
explicit 59.94 Hz mode were both measured not to help. `deckboy-output-flip-lab`
(`tools/output_flip_lab.cpp`) tries the remaining candidates on the real screens
in about two minutes and says which one keeps the screen's own clock.

PRESENT WHEN READY (2026-12-23, `outputReadyForFrame` in app_update.ipp): an
output Windows flips straight to its screen (STATUS `dxgi_mode=overlay|none`)
draws only once its last present is ON the screen (the swap chain's shown
present count has reached that present's number) and otherwise skips the
pass, while the loop sleeps to its next vblank (`waitForReadyOutputs`), so
its present never waits and it keeps its screen's clock beside a desk on
DWM's. STATUS `ready_skips=` counts the skipped passes. A COMPOSED output
keeps the plain present: on Windy (every output composed) four gating rules
were measured -- the shown count, the vblank stamps, DWM's vblank, the
return of a waiting present -- and each raised the desk from 39 to 46-50 fps
but cost the output 33-73 missed frames in 40 s against 11, because DWM
holds more frames than the swap chain admits and its statistics go stale.
`DECKBOY_PRESENT_WHEN_READY=0` is the A/B; `tools/check_present_when_ready.py`
runs it and judges a flipped output.

## Writing an effect (`native/core/cue_effects.hpp`)

Three rules, all of them learned by measuring:

- **If the output channel depends only on the input channel, build a 256-entry
  table** (`detail::buildChannelLut` + `applyChannelLut`). Build it with the same
  expression the per-pixel code used and the result is byte-identical. This is
  worth 10-66x.
- **Wrap the row loop in `detail::parallelRows`** unless the rows genuinely are
  not independent (block glitch is the only one: it shifts overlapping random
  bands in RNG order). Any per-row scratch buffer must move INSIDE the band --
  a shared one is a race.
- **Match the threading to the shape of the work.** `parallelRows` hands its
  bands to `detail::RowPool`, threads made once and kept (2026-11-11: starting
  them per call cost more than the work once a show had a dozen layers with
  effects), which suits one pass over a frame. For many small DEPENDENT
  steps use `detail::iteratedBands`, which creates them once and parks them on a
  barrier: reaction-diffusion with per-step dispatch was 1.8x SLOWER than a
  single core.
- **Hoist anything that does not vary per pixel, and table anything that
  depends only on one byte.** Grain flow computed `cos`/`sin` of a constant and
  a `std::pow` inside the pixel loop — four million trig calls and two million
  pows a frame. Chladni evaluated twenty `sin` per pixel until the separable
  form made it two tables and zero: **24ms → 7ms**.
- **A smear can be computed small.** Anything whose job is to destroy detail
  (grain flow's strokes, caustics' light field, wavefront's wave) runs on a
  reduced raster and scales back up; grain flow went **119ms → 13ms** that way,
  and the third-resolution result is visually indistinguishable. Sample the
  small buffer BILINEARLY on the way back up — wavefront read its grid per cell
  and put visible squares across the picture.
- **A layer's effects run at the size the output draws it**, not the decoded
  size (`layerFxShrinkFor`, `app_render_output.ipp`): the frame is reduced by
  a power of two first and placed by `DecodedFrame::logicalWidth`. So size
  anything from `ctx.width`/`ctx.height` (blur, glow and mosaic use the short
  side) unless a pitch in OUTPUT pixels is what you mean (scanlines, grain).
  `DECKBOY_FX_FULL_SIZE=1` turns it off; `tools/check_fx_shrink.py` compares
  the two.
- **An effect that needs to remember something** takes a slot from
  `CueEffectContext::effectState`, indexed by its position in the stack (so two
  stateful effects in one chain cannot tread on each other), and honours
  `ctx.stateHold` — true for every consumer after the first in a frame, so two
  outputs showing one deck do not each advance the state and drift apart. It
  must also be listed in `cueEffectKindAnimates`, or it freezes on a still cue.

## Writing an AUDIO effect (`native/core/audio_effects.hpp`)

The same contract as the picture effects, with three differences that come from
what audio is.

- **Amount always means "less of this".** Dry/wet for the shaping effects, gain
  reduction for the dynamics, a SEND for the delay and the reverb. A delay
  treated as a dry/wet means amount 100% removes the source and leaves only the
  echo -- and on a cue shorter than the delay time, that is a cue which plays
  silence. That shipped for about an hour.
- **The struct defaults and the ARRIVAL defaults are different things, and
  both are load-bearing.** `AudioEffect`'s 0.5/0/0/0 exist so a show saved
  before a parameter reproduces what the effect did without it; that rule is
  about old shows. `audioEffectDefaults(kind)` is what a NEW effect arrives
  set to. For half of these they are opposites: the backward-compatible
  compressor ratio is 1:1, which is a compressor that does not compress.
- **A cap of eight.** The chain runs per sample on the audio thread, where
  overrunning does not drop a frame -- it clicks.

The five deck-aware effects read `AudioEffectContext`, published by the engine
into atomics (`audioCtx*_` in media_engine.hpp) because the audio thread must
never touch `activeCue_`, `state_` or a `DecodedFrame`. Every field has a
neutral value that makes the effect pass through, and
`audioEffectUnavailableReason()` puts the reason on the inspector row --
passing through silently is the "control that does nothing" bug.

`Picture` needs CPU pixels, so `cueNeedsCpuPixelPath` returns true for a cue
whose chain contains one, and every edit that can change that answer calls
`refreshLiveCueIfPixelPathChanged` -- the decode format is frozen at TAKE, so
without it the effect does nothing until the next one.

**Checklist for a new audio effect**: kind + label + token + `fromToken`,
`audioEffectParamLabel` and `audioEffectParamTip` for every slot it uses,
`audioEffectDefaults`, a `case` in `applyAudioEffectStack`, and the `rings`
list in `runAudioFxCheck` if it is supposed to keep sounding after the input
stops. Then run `--audio-fx-check` and READ IT: its first run found four real
faults, including a delay whose output was silence.

## Theme creatures (`native/core/creatures.hpp`, `app_creatures.ipp`)

A theme can ask for animals with `creature<TAB><species><TAB><count>`. The
simulation is SDL-free and lives in core; the drawing and the "should any of
this be happening" decision live in the app half.

Three constraints, all load-bearing:

- **Never over a control.** The habitat is `playlistFreeRect_`, the space below
  the last cue. An earlier version used the strip above the bottom bar and it
  overlapped the transport row.
- **Nothing moves while an output is live.** `creaturesShouldBeAwake()` is the
  single place that decides; it fades rather than cutting.
- **Both colours are inks ON TILE** (`pal.fg` / `pal.fgSoft`), because the
  habitat is a tile-filled panel. Using `pal.light` — a bright FILL role — made
  a moth invisible on bright themes.

Creatures are placed against the habitat, so `rebuildCreatures()` refuses to
run until there IS one; placing against an empty rect pins everything to 0,0
and it stays clamped to an edge for the session.

**`near` is a macro** in the Windows headers. So are `min`, `max`, `small` and
`far`. A local variable with one of those names silently stops being C++.

**Deckboy is a GUI-subsystem binary on Windows**, so PowerShell does NOT wait
for it: `& .\Deckboy.exe --smoke` returns immediately, `$LASTEXITCODE` is
never set from it, and any check written that way passes no matter what the
app did. Use `Start-Process -Wait -PassThru` and read `.ExitCode`, or pipe the
call so the pipeline forces a wait. Two CI gates were vacuous for exactly this
reason; the tell is the app's output appearing after the step that ran it.

**Adding a parameter to an existing effect**: a show saved before it carries
`paramA = 0.5`, `paramB = 0`, and no C or D. Define the mapping so those values
reproduce what the effect did WITHOUT the parameter, or every show that already
used it is silently restaged. Name it in `cueEffectParamLabel` (the inspector
draws a row per named slot and nothing for an unnamed one) and add it to
`PARAM_SLOTS` in `tools/check_effects_offline.py`, whose `--params` mode checks
it actually moves the picture. paramC/paramD serialise AFTER the bypass flag so
old shows still load.

**Checklist for a NEW effect** — miss one of these and it half-works in a way
nothing catches:

1. `CueEffectKind` entry, label, and token (two separate switches).
2. `cueEffectParamLabel` + `cueEffectParamTip` for every slot it uses.
3. `cueEffectKindAnimates` if it advances with the frame index OR carries state.
   Wrong here and it renders once on a still cue and freezes.
4. `EFFECTS` and `PARAM_SLOTS` in `tools/check_effects_offline.py`, plus
   `ANIMATES_BY_INDEX` / `ANIMATES_BY_STATE`, and a line in
   `tools/check_preview_effects.py`.
5. `--effect-bench <token> 1920x1080` — it has to fit inside a 60fps frame.
6. Look at it. `--effect-dump` and an actual contact sheet: wavefront passed
   every automated check while rendering visible square blocks.

**Parameter LFOs**: any parameter (and the amount) can be driven by
`ParamLfo`. The oscillators are evaluated OUTSIDE the effects, by
`modulateCueEffectStack`, into a modulated copy of the stack — the effects
themselves stay pure functions of their inputs, which is what keeps them
dumpable, benchable, and runnable by the output and the preview independently.
Both paths read one clock (`sampleLfoClock`) so they cannot disagree.

Keep button glyphs ASCII. The effect move arrows were written as UTF-8 arrows,
went into the source double-encoded, and the app drew mojibake.

Verify with `tools/check_effects_offline.py` (seconds, exactly repeatable, and
`--sheet` writes a contact sheet) and `--effect-bench`. To prove an optimisation
changed nothing, compile the old header into a second binary and compare the
rendered frames byte for byte -- `--effect-dump` exists for that.

---

## Settings Action Constants

Settings button actions are integer constants defined at the top of `main.cpp`.
**Do not allocate from a list of free ids written down anywhere, this file
included.** This paragraph carried one and it was wrong three times; the third
time it called 737 free while 736–739 belonged to the encoder queue's row
block, and RESET DEFAULTS did nothing from v0.99.414 to 0.99.422. A `Base`
constant whose handler takes `action >= Base && action < Base + N` reserves
all N values, and a grep shows only the first. Forty controls had landed inside
someone else's block that way (the whole Streaming page, ATEM, HyperDeck, NMC,
the captions OUT chips).

**Run `python tools/audit_actions.py` after allocating** (CI runs it with
`--strict`). Check 3 finds two constants with one value; check 4 finds a
constant inside another control's range, reading every range from the
handlers' own `action >= X && action < Y` tests and sizing runtime bounds
(`decks.size()`, `outputs.size()`, the encoder format list) from their limits.
A new kind of bound makes it fail with "teach size_limits() this bound" rather
than skip the range. Pick a candidate by listing what is taken
(`grep -o "kSettingsAction\w* = [0-9]*;" native/main.cpp | sort -t= -k2 -n`)
and let the audit confirm it. Two constants sharing a value once killed the
Processing sub-tab (634–637, v0.76.24); a value inside a block does the same
thing to whichever handler runs second.

Pattern: define constants → add UI in `app_render_settings.ipp` → handle in the settings action handler (`app_settings_actions.ipp`).

Recent additions (v0.76.14):
- `kSettingsActionMascotToggle = 634` — flips `Project::splashCharacter` between `deckbot` and `deckgirl`; calls `refreshSplashAsset`.
- `kSettingsActionUiScaleDropdown = 635` — picks a `Project::uiScale` from a fixed list; calls `applyUiScale` to reload fonts.
- `kSettingsActionPocket3Preset = 636` — toggles `Project::uiScale` between 1.0 and 2.0.

---

## Serialization (Save/Load)

Tab-delimited `.deckboy` project files. Fields appended at end of record; backward-compat guard: `if (fields.size() >= N)`. Helpers: `safeDouble`, `safeInt`, `safeBool`, `safeString`.

Current field counts:
- **OutputTarget**: 28 base fields + 4 AOI (28–31) + 2 Spout (32–33) + streamKey (34) + displayName (35) → guard `>= 36`
- **Cue**: check existing guard indices in `native/core/project_file.ipp`
- Careful: `app_smoke.ipp` constructs `OutputTarget` with positional aggregate init — adding a struct member mid-struct breaks those sites (prefer appending or update them)
- **Project scalars** serialize as `key\tvalue` lines (not positional): e.g. `splash_character`, `ui_scale`, `midi_device`, `theme` (the saved colorway dir under `data/themes/`, applied on open + at boot unless empty). Add new ones as a `<<` write in saveProject + a branch in **`applyProjectScalarLine`** — NOT in loadProject itself. That chain reached 112 `else if` branches and MSVC refused it (C1061, the same wall `handleSettingsClick` was split for), so the scalar keys were lifted into their own function. `update_check` is the newest one.

---

## MediaEngine Internals

- `loadCue()` → sets `activeCue_`, geometry, calls `initStillTimer` for still-type cues, then `startDecoderThreads` or `loadStillFrame`/`loadPatternFrame`
- `startDecoderThreads()` → **in-process libav decode first** (v0.78.0, file-backed cues, `startInprocDecoders`): d3d11va zero-copy onto the program output's D3D11 device when the cue takes the NV12 path (frames ride `DecodedFrame::gpu*`, composited via per-deck GPU bridge in `app_render_output.ipp`), CPU frames otherwise. Falls back to the classic ffmpeg subprocess pipes for live streams (SRT/NDI), rotated files, open failures, or `--no-inproc-decode`. CLI path picks `nv12` pipe format when the cue has no chroma key / color controls, otherwise `rgba` (so the CPU effects path stays valid). Scaler is `fast_bilinear` — bicubic is too expensive and visually indistinguishable on moving video.
- Decode watchdog: `consumeDecodeStall()` polled in `app_update.ipp` — a wedged in-process decode reracks the deck dark + toasts. See DEVNOTES "In-Process GPU Decode".
- `startBrowserFrameMode()` → called when first browser frame arrives; must preserve `duration_` from `activeCue_->stillDurationSeconds`
- `visualFadeGainAt()` → returns 1.0 when no duration or fade defined; suppressed for auto-advance cues. Evaluated at `position()`, so paused stills MUST keep a sane `currentPosition_` (held at `pausedPosition_`, not 0) or the fade-in ramp drives the held frame to 0 alpha — see DEVNOTES `Still Cue Hold / Fade Interaction`.
- Still-type cues (`isDefaultStillDurationCueKind`) default to `fadeOutSeconds = 0` in `applyDeckDefaultsToCue` so a held graphic doesn't dip to black; per-cue fade-out still works if enabled.
- `suppressVisualFadeOutForCurrentCue_` → set `true` for auto-advancing cues (crossfade handles the outgoing visual)
- **A PLAYING cue keeps playing through the transition out of it** (0.99.418): `takeSelected` → `handOffToOutgoingTail` moves the deck's engine and its audio streams into `DeckRuntime::outgoingTail` and gives the deck a fresh engine (`reopenDeckAudioOutput` + `inheritDeckSettingsFrom`); `serviceOutgoingTail` (per tick) feeds the tail's frames into the new engine's held frame (`feedLiveOutgoingFrame`), so the compositor needs no change; `beginTailFade` fades its sound (equal power) and mutes its tap. Ended/paused cues, sources/streams and cues with grade or effects keep the frozen hold. On ASIO each engine has its own source in the mix (`makeAsioSink`), so the tail fades there too. Tested by `check_transitions.py --live-outgoing` (part of `--playout`)
- **ASIO mixes one source per engine** (`platform/asio_audio.cpp`): `openSource()` gives each engine its own ring and rate converter, summed in the driver callback; the last handle withdraws it and it is freed 500 ms later. The ring is a second deep ON PURPOSE: the decoders wait only once ~120 ms (5760 frames) is queued, and a ring shallower than that never makes them wait -- eight 512-frame buffers did not, so every cue went silent half a second in. The engine drives the sink as it does an SDL stream: `queued` (plus its own `pendingSinkAudio_`), `clear` in `clearAudio`, `pause` through `setOutputPaused` -- a pause works by backpressure, so a sink that kept draining kept a paused cue sounding. ASIO closes in `shutdown()` before `SDL_Quit`, because its converters are SDL streams. Tested by `tools/check_asio.py` (needs an installed ASIO driver, ASIO4ALL will do; `--rate 44100` puts the converter in the path), which reads the WAV of exactly what the driver was given (`DECKBOY_ASIO_CAPTURE`). The sink goes through the matrix gains when a cue has a matrix or the playlist is in the patch; `tools/check_asio_patch.py` checks both through the driver. Both checks play out loud (MASTERVOL 20): run them with `DECKBOY_HIDE_WINDOWS=1`, and only when James says the PC may make sound
- **A playlist in the PATCH** (Settings > Audio; `Deck::audioPatch` has a point) is opened by `reopenDeckAudioOutput` on every interface any named output (`Project::namedAudioOutputs`) is on, as the main stream plus extras, each at the device's OWN width: SDL converts between widths by speaker layout, so a narrower stream would land on the wrong outs. `MediaEngine::setPatchRouting` says where each name lands; `publishPatchGains` turns that and the cue's matrix (points carrying an `output` name) into per-destination gains on each sync, and `queuePatched` writes each destination at its width (the monitor gets stereo; generated sound folds to its first pair and goes through it too). A playlist with no point routes exactly as before. `servicePatchRouting` reopens when a plan's signature changes. Tested by `tools/check_audio_patch.py`, from an engine-side capture (`DECKBOY_PATCH_CAPTURE`), because SDL's dummy device stays at the width of whoever opened it first
- **Playlists can move under their engines** (0.99.422): removing playlist 2 of 4, or undoing that,
  keeps the others playing. `reconcileDeckRuntimes` matches engines to playlists by the in-memory
  `Deck::runtimeKey`, and `permuteDeckIndexedState` moves everything kept by playlist NUMBER (the
  audio ring and its readers, outputs, fades, effect state, presenter notes...). **Any new member
  keyed by deck index must be added there**, or a playlist that moves up reads its neighbour's state.
  The engine's audio tap writes through `DeckRuntime::slot`, read inside the ring's lock. Tested by
  `tools/check_deck_remove.py`
- **The engine OWNS its cue** (v0.76.19): `activeCue_` points at `activeCueSnapshot_`, never into `Deck::cues`. App edits reach the engine via `markProjectDirty()` → `syncEngineCueSnapshots()` next tick. The audio thread reads fades only through atomic mirrors (`syncAudioFadeParams`/`audioFadeGainAt`). Video position slaves to the audio device clock when audio is present (see DEVNOTES `Audio-Master A/V Clock`).
- Frame pipeline: ffmpeg stdout → `readExact` → `frameQueue_` → `uploadFrame()` → SDL_Texture; audio thread queues PCM via `SDL_PutAudioStreamData` on the deck's `SDL_AudioStream` (SDL3)
- `DecodedFrame::format` (`FramePixelFormat`) is the canonical flag: every upload site reads it to pick `SDL_UpdateTexture` (RGBA32) vs `SDL_UpdateNVTexture` (NV12), and to recreate the cached texture when the format changes. Helper: `syncFrameTexture()` in `render/texture_helpers.hpp`. See DEVNOTES `GPU Hardware Decode + NV12 Upload Path` for the full architecture.

---

## UI Patterns

- **Text placement is a contract (v0.81.0)** — panels paint the rect they are
  given (`drawUIPanel` no longer grid-snaps) and *all three* label helpers
  (`drawTextSafe`, `drawCenteredTextSafe`, `drawCenteredText`) centre on that
  same rect, ellipsizing and clipping identically. `drawCenteredText` is now a
  thin forward to the Safe variant; `drawCenteredTextUnclipped` is the escape
  hatch if raw overflow is ever needed. Before this, boxes and labels used two
  different coordinate spaces and neighbouring controls disagreed by up to a
  grid unit. **Do not reintroduce per-call-site snapping or hand-computed text
  y-offsets** — pass the container rect and let the helper centre it.
- **Settings headers**: `drawSettingsPlate` / `settingsPlateRect` /
  `settingsHeaderHeight` in `app_render_settings.ipp` are the single source for
  every titled box (System-tab cards and Video-tab sections). Size sections from
  `settingsHeaderHeight(font)`, never a hardcoded 32.
- **Chrome fill role**: structural panels (bottom-bar groups, playlist body, deck
  list, timeline lanes) fill with `pal.tile` and ink with `pal.fg`/`pal.fgSoft`,
  NOT `pal.light`/`pal.deep`. `screen_light` is also the bright ink, so filling
  chrome with it made every theme a wall of colour and dark themes impossible.
  Both roles fall back (`tile`→`screen_light`, `fg`→`screen_deep`), so themes
  without them are unchanged. When adding a large structural panel, use the
  tile/fg pair; use light/deep only for small raised controls.
- **The window can hold the scale below the chosen one** (`windowFitUiScale`,
  main.cpp). The layout is designed down to 1366x768 at 1x; a smaller window
  draws at a smaller scale, stepped in twentieths, floor 0.6, re-applied 300ms
  after a resize or a move to a screen with different desktop scaling
  (`serviceWindowFitScale`). `effectiveUiScale()` is the APPLIED scale -- what
  the fonts were loaded at -- and `chosenUiScale()` the operator's. So a
  layout constant written as raw pixels is now wrong in BOTH directions: it no
  longer only fails at 2x, it overflows a small window drawn at 0.75x. That is
  how the timeline's transport row ended up under the bottom bar.
- **Known gap**: `Project::uiScale` scales fonts and the `kLayout*` metrics, but
  the settings modal's per-control geometry is still authored at 1×, so large
  scales (Pocket 3 / 2.0×) still overlap. Deferred deliberately.
- **Inspector helpers**: `insp*()` member functions in `main.cpp` (~line 34529), use `InspectorCtx`
- **Inline text editing**: always `openInlineTextEditor(token, ...)` — never modal dialogs
- **Dropdown**: `drawUIDropdown()` + `openDropdown()` — share with existing selectors
- **Panels**: `drawOperationalPanel()` chrome; panel visibility in `UiWorkspaceState`
- **Toast**: `triggerToast("message")` confirms something the operator did;
  `triggerToast(msg, ToastKind::Warning, kToastReadableMs)` tells them
  something they must act on. A toast has a KIND, never a colour: the look
  comes from the theme (`paletteNotice`). Warnings use the theme's danger
  colour (`delete_bezel`) and pulse briefly.
- **Label contrast is enforced at draw time.** `Primitives::fillRect` records
  what it paints on the control window each frame; `drawTextRaw` checks every
  label's ink against the surface actually behind it and swaps an unreadable
  one for the nearest theme ink that reads (`paletteReadableInk`, 3:1 floor).
  Pick a sensible ink anyway: `--contrast-check [dir]` renders every bundled
  theme and lists the labels it had to correct, and each is a call site worth
  fixing.
- **Layout**: `VerticalLayout`, `HorizontalLayout`, `GridLayout`, `UITable`; grid unit = `kLayoutSpacingUnit`

---

## Integration Backend Pattern

New protocol integrations (tally, NDI recv, etc.) follow this pattern:
1. Add `IntegrationBackendKind` enum value in `integration_backend.hpp`
2. Add catalog entry in `integration_backend.cpp` (platform guards)
3. Add `enabled` field to `IntegrationBackendRouteRequest` / `Project` struct
4. Add toggle in settings modal (Network tab)
5. Implement runtime in `main.cpp` (thread + loop) using sockets or dynamic-library API
6. Add serialization in save/load

---

## NDI API Pattern

Dynamic library, loaded at runtime. `ndi_api.hpp` = send; `ndi_trigger_api.hpp` = recv + find. Both use `deckboy::platform::DynamicLibrary`. Windows DLL names differ from Linux `.so` — always add `#ifdef _WIN32` candidates.

Windows NDI lib: `Processing.NDI.Lib.x64.dll` (from NDI SDK, typically at `%NDI_SDK_DIR%\Bin\x64\`)

---

## Output Backend Pattern

Output destinations (window, stream, NDI, DeckLink, Spout) follow a catalog + route-planning architecture:

1. `OutputBackendCatalog` in `output_backend.cpp` — lists all backends with platform availability (`DECKBOY_HAS_NDI_SDK`, `DECKBOY_HAS_DECKLINK`, `DECKBOY_HAS_SPOUT`)
2. `OutputBackendRouteRequest` in `output_backend.hpp` — built from `OutputTarget` fields (per-output enable flags)
3. `planOutputBackendRoute()` — converts request → `OutputBackendRoutePlan` with ordered steps annotated with support status
4. `OutputBackendRuntimeRoute` in `app_output_mgmt.ipp` — resolved at runtime, drives `*RouteActive` bools in the render loop
5. Send/shutdown functions in `app_output_network.ipp` — `sendOutputNdiFrame()`, `sendOutputDeckLinkFrame()`, `sendOutputSpoutFrame()`, etc.
6. Render loop in `app_render_output.ipp` — checks `*RouteActive`, calls send functions, manages egress capture
7. Settings UI in `app_render_settings.ipp` — toggle + config per backend in the Video Outputs tab
8. Serialization in `main.cpp` — fields appended to OutputTarget record

Spout uses `SpoutLibrary` DLL (vcpkg `spout2:x64-windows`). `SendImage()` accepts raw CPU pixel buffers — no OpenGL context needed from the caller. DeckLink uses the Blackmagic DeckLink SDK 16.0.

### handleSettingsClick split

The settings click handler is split across three functions to stay under MSVC's C1061 block-nesting limit: `handleSettingsClick` → `handleSettingsClickPart2` → `handleSettingsClickPart3`. When adding new handlers, add to Part3 (or create Part4 if needed). The split point is a trailing `else { handleSettingsClickPartN(sb); }`. `tools/audit_nesting.py` (a CI source check) counts the nesting the way MSVC does and fails before a chain reaches the limit.

---

## Cue Kinds (CueKind enum)

`Video`, `Image`, `Pattern`, `Browser`, `WindowSource`, `Camera`, `Syphon`,
`SrtStream`, `NdiSource`, `DeckLinkSource`, `Pip`, `LowerThird`, `Composite`,
`Audio`, `Timer`, `Tone`, `VideoSynth`, `Master`, `Text`, `MidiFile`, `Dmx`,
`Script`, `Timecode`, `Network`, `Midi`, `Fade`, `Target` — 27 in all. The enum
in `core/types.hpp` is the list; this paragraph has now been out of date twice,
first by four kinds and then by ten, so **count the enum rather than trusting
this line**. (When the ten were found, `cueKindToken` and `cueKindLabel` were
both complete at 27/27 — the drift was only here. Check anyway.) Four places have
to know about every kind, and each fails differently when one is missed:

| Place | What a missed kind does |
|-------|-------------------------|
| `cueKindToken` (`core/utils.cpp`) | Saved as `"video"`, comes back a video cue pointed at a `timer://` path, racks and never plays |
| `cueKindLabel` (`core/utils.cpp`) | The cue calls itself a Video everywhere in the UI |
| The inspector's per-kind chain (`app_render_inspector.ipp`) | "no per-cue settings for this type" |
| `isSourceCueKind` / friends (`core/cue_helpers.hpp`) | Routed into the wrong capture backend, or out of one it needs |

**There must be exactly one definition of each of those functions.** Both have
been defined twice — once in `core/utils.cpp` and once in `main.cpp`'s anonymous
namespace, with different sets of cases. That is not an ODR violation and
nothing warns; the UI is compiled into main.cpp, so the UI silently got the
copy that had never heard of the newest kind. See DEVNOTES, "Two definitions of
one function", for the sweep that finds the next one.

- **SrtStream**: live stream input — `cue.path` = full URL (`srt://`, `rtmp://`, `rtsp://`, `udp://`). Skips ffprobe and `-ss`. Added via SOURCE menu → "Stream Cue".
- **NdiSource**: NDI receive input — `cue.path` = `ndi://SOURCE_NAME`. Skips ffprobe; uses `-f libndi_newtek -i NAME`. Added via SOURCE menu → "NDI Source Cue".
- Both use kind checks in `startDecoderThreads` (`isLiveStream`, `isNdiSource`); URL prefix detection no longer used.
- **DeckLinkSource**: Blackmagic capture — `cue.path` = `decklink://DEVICE_INDEX`.
  Native SDK capture, NOT an ffmpeg pipe and NOT the `source://` capture backend,
  so it is deliberately absent from `isSourceCueKind`. The inspector asks
  `cueUsesLivePictureInspector` instead, which is about what a cue looks like
  rather than where its pixels come from.
- Sections that belong to EVERY kind (EFFECTS, TEXT MODE) are drawn **after**
  the per-kind chain, continuing from `inspectorSectionBottomMax_`. Putting one
  inside a branch is how both of them ended up invisible on most cue kinds.

---

## SDL3 (v0.77.0+)

The app runs on SDL3 (migrated from SDL2 in v0.77.0). Rules that keep it working:
- Include `"core/sdl_compat.hpp"`, never `<SDL3/SDL.h>` directly.
- Create textures with `deckboyCreateTexture` / `deckboyCreateTextureFromSurface`
  (applies the mandatory nearest-neighbour scale mode) — raw `SDL_CreateTexture`
  silently gives linear filtering.
- Display selection uses SDL2-style indices via `deckboy*Display*` helpers.
- Audio handles are `SDL_AudioStream*` (device-bound logical devices), paused
  via `deckboySetAudioPaused`. Streams open paused.
- SDL3 functions return `bool` (true = success) — never check `== 0`.
- `SDL_HINT_VIDEO_MINIMIZE_ON_FOCUS_LOSS = "0"` at init is load-bearing; never remove.
- `SDL_HINT_RENDER_DIRECT3D_THREADSAFE = "1"` at init is load-bearing (v0.78.0):
  without it SDL's D3D11 devices are single-threaded and the in-process
  decoder cannot share them (random crash/deadlock); never remove.
- Full migration notes: DEVNOTES "SDL2 → SDL3 Migration".

## File Dialogs (native, async)

All file/folder pickers use SDL3's native dialogs — `showOpenFileDialog` /
`showSaveFileDialog` / `showFolderDialog` in `app_cue_mgmt.ipp`. Do NOT reintroduce
the old `osascript`/`powershell`/`zenity` subprocess pickers: import ran one on a
`std::async` thread, and macOS cannot fork a GUI subprocess off the main thread —
it failed silently. Rules:
- The result callback (`sdlDialogTrampoline`) may fire on **any thread** (SDL's
  contract), so it only marshals a closure into `sdlDialogActions_` under a mutex;
  the real work runs on the main thread via `drainSdlDialogActions()` in the
  update loop. `sdlDialogOpen_` is atomic for the same reason.
- Filters passed to the helpers MUST have static/long lifetime — SDL requires the
  filter array stay valid until the callback fires. Every caller uses a
  `static const` list; never pass a temporary.

## Read-only Resources vs Writable State (v0.83.2)

`Paths::dataDir()` is **read-only**: bundled themes, fonts, sounds, UI packs.
`Paths::stateDir()` is the **only** place the app may write — the show, the
last-opened pointer, crash and soak logs, `_converted` media with no project
open. Inside a macOS `.app` the data dir is `Contents/Resources/data`, sealed by
the code signature, so writing there fails `codesign --verify --deep --strict`
after the very first run and breaks read-only / non-admin installs outright.

stateDir resolves to `DECKBOY_STATE_DIR` → the data dir when it is writable and
we are not in a bundle (portable installs unchanged, and what the isolated-test
`DECKBOY_ROOT` recipe selects) → per-user application data. **When adding
anything the app writes, use `stateDir()`.**

## Remote Protocol: every command answers (v0.83.2)

Companion/TCP commands are queued to the main thread with the client socket
attached (`PendingRemoteCommand`), and `processRemoteCommands` replies with
`OK <VERB>`, `ERR unknown command: <VERB>`, or `ERR <VERB>: <reason>`.

- Unknown verbs are detected by *falling off the end* of `handleRemoteCommand`,
  which clears `remoteCommandRecognized_`. Every recognized branch must
  `return` — a branch that falls through would report a false ERR.
- A verb that was understood but can't act calls `failRemoteCommand(reason)`
  instead of `triggerToast(reason)`: the operator gets the same toast and the
  caller gets the reason. Prefer it for every argument-validation failure.
- `HELP` over the socket lists the protocol. Keep it honest — it advertised
  SAVE/LOAD/RELOAD/FADE for a long time, none of which exist.
- Do NOT silently clamp a remote value into range. `MASTERVOL` clamped a percent
  into a 0–2 multiplier for years and nobody could see it; units are percent,
  out-of-range is an error.

## Media Formats

- Image cues: `isImagePath()` (main.cpp) lists the still extensions, incl.
  `.heic`/`.heif`. HEIC/HEIF are HEIF-container stills reconstructed via ffmpeg's
  INTERNAL complex filtergraph, so `loadStillFrame` scales them with
  `-filter_complex`, not `-vf` (which errors "simple and complex filtering cannot
  be used together" and yields zero bytes). Needs ffmpeg ≥ 7.1 for HEIF demux
  (macOS Homebrew has it; Ubuntu 24.04's 6.1 does NOT).
- A still that decodes to no frame latches `consumeStillDecodeFailure()` so the
  operator is told, instead of a blank cue.
- libltc is dlopen'd at runtime and BUNDLED by the packagers (Frameworks on mac,
  lib/ on Linux); `ltc_api.hpp` looks for it relative to the exe first.

## Translations (`native/core/i18n.cpp`, `data/lang/*.tsv`)

Every drawn string goes through `i18n::translate()`. Three rules keep the 34
full languages complete:

- **New text is translated as it is committed.** `tools/hooks/pre-commit` runs
  `tools/i18n_translate.py --staged`, which translates the strings a commit adds
  with `claude -p` and stages the catalogues it wrote. Install once per clone:
  `git config core.hooksPath tools/hooks`. CI's `audit_i18n.py --gate` fails on
  any drawn string that skipped the hook. A string that must stay English (a
  trade word, a name) goes on `tools/i18n_keep_english.txt`, never into a
  catalogue as an identical line.
- **Build a sentence with `i18n::format`, not `+`.** `format("New media joins {1}
  by itself", {name})` translates the template, then puts the name in.
  `"New media joins " + name + " by itself"` can never be translated.
- **Labels and numbers need no code.** When a string has no line of its own,
  `translate()` takes it apart: `Deck 2` looks up `Deck {n}`, `Bitrate: 6000
  kbps` translates `Bitrate`, columns split on two spaces, and `Name (qualifier)`
  is looked up half by half. `tools/i18n_pieces.py` lists the pieces a run's
  misses (`DECKBOY_I18N_MISSES=<file>`) still need. CTest `i18n` tests the rules.

## Key Conventions

- No new files unless strictly necessary — extend existing `.ipp`/`.cpp` instead
- AOI, warp, edge blend: per-output, in `OutputTarget`
- Cue geometry (scale/offset/crop/rotation): per-cue, in `Cue`
- All color/geometry values normalized (0–1 for fractions, degrees for rotation)
- **Operators see pixels, storage keeps fractions**: cue geometry (v0.76.21), AOI rect + edge blend in settings (v0.80.0). Convert at the UI edge only (`focusedOutputAoiRectPx`/`applyFocusedOutputAoiRectPx` pattern)
- **Hardware first**: `--devices` prints the audio devices with their real rates
  and channel counts, the displays with their real refresh and content scale,
  the MIDI ports **in the order the app would pick from**, and the render
  drivers. Run it before believing any report of "no sound", "wrong controller"
  or "looks soft" — it separates a Deckboy fault from a machine that cannot see
  the hardware, and it spells device names the way a show file has to.
- **A device is named, not numbered, and the name is the REQUEST.**
  `Deck::audioOutputDeviceName` and `Project::midiDeviceName` are what the
  operator asked for and are persisted; what actually opened lives in the
  runtime (`DeckRuntime::audioDeviceInUse`). Never write the effective device
  back over the request — that is how powering the rack on after the PC used to
  erase the routing. A named device that is absent is reported, never silently
  swapped: audio falls back to the system default and says so,
  MIDI refuses outright rather than binding to whatever port enumerates first.
  `reconcileDeckAudioDevices()` (debounced on the SDL device events, with a 2s
  backstop poll) moves a deck off a device that disappears and back when it
  returns. It also checks decks ON the system output: SDL can miss a change
  of default (a Mac headphone plug announces the new default before the new
  device), so each stream's device is compared with the OS's answer
  (CoreAudio on the Mac, `platform/mac_audio_default`; SDL's elsewhere) and
  anything SDL left behind is reopened. `tools/check_audio_follow.py` fakes
  the miss on any machine with two outputs (`DECKBOY_TEST_SYSTEM_OUTPUT_FILE`).
- Dev/test CLI: `--import <file>` (import at launch, skip splash/startup menu), `--settings [tab[.subtab]]` (open settings modal at boot), `--pattern-dump <id> <out.ppm> [WxH] [t]`, `--effect-dump <token[:amt[:a[:b]]]> <in.ppm> <out.ppm> [frame]` (one effect on one picture, headless), `--inspector-scroll <px>` (reach the inspector below the fold) — all scriptable for verification. **A bare `show.deckboy` argument opens it AND skips the splash**, which is how a scripted run gets past the boot screen: scripted input does not reach SDL3, neither PostMessage clicks/keys NOR synthesised mouse wheel.
- **Every change must work on Windows, macOS AND Linux** — same quality, not
  necessarily the same solution. Windows is where the work usually gets done, but
  a feature is not finished until the `#ifdef` structure has been checked and the
  other two either share the path or have a fallback that is *measured*, not
  assumed. Build the DISABLED configurations too (`-DENABLE_ASIO=OFF`,
  `-DDECKBOY_INPROC_DECODE=OFF`): the default local build hides link errors that
  only the other platforms hit. Push before tagging so CI rules on all three.
- SDL 3.4 is the floor (the recording readback needs the SDL_GPU texture
  property, absent in 3.2).
- `#ifndef _WIN32` / `#ifdef _WIN32` guards for platform-specific code
- Copyright year: 2026; license: GPL-3.0-or-later

## Rendered skins (`style_kit`, `data/desk-kits/`)

A theme with `style_kit <name>` draws its chrome from pictures rendered in
Blender, not from the drawn painter: `Primitives::drawChrome` hands it to
`drawKitChrome` (render/primitives.cpp). Panels and recesses are 9-sliced
(corners kept, edges stretched along their length) with a seamless material
TILED under the middle; the piece's edge fades into the tile (a hard join drew
a box on brushed metal). Controls are ALWAYS caps: a white-lit cap multiplied
by the control's own colour, its reflections added (`SDL_BLENDMODE_ADD`); the
drawn painter's raised/sunken guess put lit keys down a black hole. Pictures
are halved (alpha-weighted) to the density the UI scale needs, per renderer.
The kits are made OUTSIDE this repo, beside Pocket's shells:
`~/pocket-skins/desk_kit.py` (Blender 5.2, `blender --background
--factory-startup --python desk_kit.py -- [slug]`, about 30 s a skin) then
`py -3 desk_kit_post.py` (seamless tiles, fades, die-cut stickers, colours read
off the renders into `data/themes/rendered-<slug>/theme.txt`, contrast-checked).
Never hand-edit a rendered theme's colours: rerun the post step.

## Mini follows a desk

`native/mini/mini_main.cpp`: `--follow <IPv4[:port]>` or `SYNC FOLLOW`,
`SYNC STOP`, `SYNC STATUS` use the desk's FOLLOW/TIME/SYNC protocol. The
non-blocking outbound socket is serviced on Mini's loop. Clock offset uses
the lowest RTT of eight samples; drift over two frames triggers a seek with
learned lead and a 600 ms settling interval. Missing cues go dark; loss of
heartbeat keeps the current cue and retries. Local takes/GO/BACK are locked
until SYNC STOP, including keyboard paths. Mini accepts `pattern://<type>`
entries to match local generators.

## Mini's phone control

`native/mini/mini_phone.hpp` is the whole gate, with no sockets or SDL so
`tools/mini_phone_check.cpp` (ctest `mini-phone`) tests it: request parsing,
the same-origin rule (Host must be the address the request arrived on, the
box's `.local` name, or localhost on loopback), the exact list of commands a
phone may send, the pairing code (one try per code, a wrong one burns it) and
the keys file (`mini-paired-phones.txt` in the state dir, 0600). `mini_main.cpp`
"Phone control" does the sockets, the card and the badge on Mini's own loop;
`tools/check_mini_phone.py` drives it end to end (Windows and the arm64 job).
Rules that are easy to break: phone control is off until asked (Shift+I,
remembered in `mini-phone-control.txt`; `--phone`; `--no-phone` wins), so a
check that talks to the phone port passes `--phone`; turning it off closes
only the listener, never the show; the card never shows while the engine is
Playing and closes when it starts; the boot card is opt-in (`--pair-card`,
default never) and "first" is fullscreen only, so app checks in a window are
not held 30 s; every command the page sends must be in `commandAllowed`
(mini_phone_check reads the page for them); new strings in it are
plain English through `hud_.log` (the card is drawn in SDL's 8x8 debug font,
ASCII only). The desk's phone control (app_network.ipp) is separate code with
the same rules; change both if a rule changes.
