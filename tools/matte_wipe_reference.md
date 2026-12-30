# Source-coordinate luminance matte wipe: verified prototype and integration plan

Source reviewed: exact combined Deckboy commit
`9e9454505f448de45a8c3397f89bda9ad634f701`, tree
`3685f3cdeb17250f9860f5388e3fd7a57a744750`.
This is an original prototype only: no transition style/persistence, GUI,
command or production compositor changes. It borrows no competitor code.

## The distinct effect

The operator chooses an independent image matte or an ISF/generated field.
Dark pixels reveal the incoming cue first, light pixels last; invert swaps
the polarity. The feather spans **luminance**, not physical pixel distance.
An animated generated field can evolve across the wipe (therefore its per-pixel
coverage need not be monotonic in time); for a fixed field, coverage advances
monotonically. No fixed wipe shape is introduced.

Initially this is explicitly **outgoing source-coordinate** masking: stretch
the chosen field over the outgoing source raster, not over the composed
output. The existing held outgoing cue's transform/crop/warp then applies to
the masked picture. It does NOT claim a screen-space stencil that remains
fixed while the outgoing picture rotates or moves. Screen-space matte and
its correct letterbox-bar coverage require a later output-space layer pass.

### Defined pixel semantics

- Straight RGBA8 matte: display-code Rec.709 weighted luma in 16-bit fixed
  point; alpha composites the matte against black; invert is exact complement.
  This is a creative scalar, not measured scene-linear luminance or HDR
  colorimetry. Preflight normalizes a matte to straight RGBA8; no hidden
  HDR/YCbCr assumptions. Incoming/outgoing color conversion remains Deckboy's.
- Nearest sample at the outgoing pixel centre, stretched to matte dimensions,
  top-left origin, higher texel wins an exact tie. This is deliberately
  deterministic and permits odd / 1x1 matte rasters. Bound each dimension
  1..16384 for integer arithmetic; actual renderer budget is smaller.
- 16-bit cutoff and half-width, computed once by CPU for the frame:
  cutoff sweeps from -feather to 65535+feather. At progress 0 keep original old
  alpha; at 1 old alpha is zero, even for flat black/white and widest feather.
  Hard edge reveals keys strictly below cutoff; linear feather uses integer
  rounded old-alpha multiplication. Intermediate arithmetic fits 32 bits.
- Preserve all old RGB bytes. Multiply the original alpha once by coverage.
  The existing compositor applies outgoing gain once; do not premultiply RGB
  or apply deck/layer opacity in both the shader and draw. At a partially
  transparent old pixel the underlying incoming image keeps its expected share.

## Exact existing call path and next implementation

1. `native/app/app_render_output.ipp`:
   `renderDeckWithTransitionIntoOutput` draws incoming normally then calls
   `renderDeckTransitionIntoOutput` / `renderDeckTransition`.
   `outputTransitionView` chooses playlist vs per-output override and uses that
   output's own progress. `drawGpuTransitionLayer` already picks the held
   GPU look, same-device decoded NV12/P010 via video processor, or CPU RGBA
   upload once keyed by source stamp; it composites processed outgoing using
   captured outgoing geometry. **Matte must not enter the current CPU
   transition builder fallback**: `cpuFrameForTransition` and
   `heldGpuLookPixels` can download card frames. Introduce a GPU-only
   acquisition/eligibility path for matte before those fallbacks; no additional
   CPU download of either source. An unsupported outgoing source (e.g.
   incompatible GPU device or unsupported HDR decoder path) cannot promise
   a GPU matte. Choose an existing ordinary dissolve for that entire
   activation with a reason instead of forcing a matte or reading it back.
2. `native/engine/gpu_effects.hpp`: current `TransitionPlan` styles 1..4 use
   width/height, i/f uniforms and small per-frame `aux` float tables;
   `TransitionSource` represents held RGBA. Add a *distinct* typed optional
   matte field/resource with nonzero generation/moment/checked raster and
   same-device ownership. Never pass matte pixels in `plan.aux`. Existing
   `runGpuTransition` rejects empty aux, so branch matte validation away from
   the existing table path. No change to any existing style's resource
   allocation or dispatch.
3. `native/engine/gpu_effects.cpp`:
   `d3d11Transition` and `sdlTransition` already bind source + aux at
   slots 0 and 1 and write ALT, then copy to SDL display texture. For matte,
   bind a validated sampled RGBA8 texture/SRV as the second resource, skip
   float-table creation/upload, use integer uniforms for cutoff/feather/phase/
   polarity and matte raster. `gpu_effects.hlsl:transMain` and
   `gpu_effects.metal:transMain` need the matching integer-only branch; use
   existing `tools/build_effects_shaders.py` for checked SPIR-V/DXIL assets
   (and actual MSL compile on Metal). Keep existing 8x8 bounds checks and
   source/target texture alias prohibition. One compute dispatch at the
   outgoing picture's raster; no CPU readback. Static matte uploaded once on
   its identity change, not per frame. Use same-device internal source slot
   SRV/texture, not a raw SDL pointer captured across devices or retirement.
4. Matte production: start with explicitly chosen file-local PNG/JPEG decoded
   and validated before TAKE (borrow existing bounded still decode/ISF asset
   rules, not remote URLs). Generated matte: dedicated immutable `SourcePlan`
   and independent `isf::FrameClock` for the take, original generator's logical
   moment (same across output/preview redraws); `d3d11Isf` / `sdlIsf` already
   write ALT with straight RGBA8. Drive a reserved non-deck slot, **deskW/H=0**
   to disable staging/readback. Reuse its internal sampled result, direct on
   device; the existing display copy can be removed in a subsequent field-only
   render path. No dependency on another deck's composited output in v1:
   prevents recursive self-sampling, device mismatches and output-order
   dependence. Pin the shader revision, image assets, date, time and any
   audioFFT snapshot once per logical moment; advancing multiple outputs must
   not advance the field more than once.
5. Ownership: a live transition generation (not just `progress < lastProgress`)
   tags the selected matte, held source and latest completed texture. Reuse a
   last valid matte only within the same generation, raster, program revision
   and device. Bound dedicated texture memory (e.g. <=2048^2 RGBA8 field,
   <=16 MiB per field before any display copy, separate measured device-wide
   budget, no unbounded map or outstanding fence queue). Use existing
   completed-fence lifecycle conventions from shader/optical paths; never wait
   for a matte readback. Preflight resource/device/program availability before
   TAKE, no shader compilation on the show render tick. If unavailable choose
   whole-activation dissolve; if a later submission is busy keep the last
   completed same-generation matte, never a previous cue. On hard device
   failure choose one sticky ordinary dissolve with visible diagnostic rather
   than oscillating between matte and fallback. This is a policy proposal,
   not a tested failure behavior.
6. Each output has its own progress/dimensions; respect
   `syncOutputTransitionFloors` and `outputTransitionView` when retiring the
   matte/held slot, not solely the playlist progress. The control preview
   currently lacks its own GPU effects runtime, so v1 should show an explicitly
   labeled ordinary dissolve there when no capable output exists, not invoke
   GPU downloads. Preview parity requires a separate device-local GPU path.
   Pocket/Mini use `MediaEngine::transitionLayerHook` and have their own
   render loop; no support claim until their path is tested.

## Tests required before production registration

- CPU/pixel-reference and actual GPU entrypoint compare exact per-pixel alpha
  (allow no changed RGB) across sizes, source alpha, matte alpha, black/white
  endpoints, hard/feather, invert, mismatch, odd pixel-centre ties; then actual
  composed output with two source colors and geometry/crop/letterbox/deck gain.
- Existing portal/shatter/clouds/ghastly native regression suite unchanged;
  multi-output independent lengths, desk redraw, pause/T-bar/retake/seek,
  source replacement, old generation never leaks, missing/corrupt matte,
  texture/command/fence failure, memory-budget pressure, device reset, source
  slot removal during wipe. Preflight chooses sticky dissolve, no black.
- Device/GPU instrumentation must prove zero extra CPU readbacks, no per-frame
  static matte upload, bounded in-flight work and no missed show presents in
  representative physical D3D11/Vulkan/Metal modes at 1080p/4K. No physical FPS
  or zero-copy performance claim from the current diagnostic.
- Only then add an appended style enum and versioned opt-in per-cue/deck/
  output settings to project codec, operator selector and remote commands;
  all older shows and existing styles remain byte-compatible/default.
  Reuse project-relative shader asset reader and future transactional export
  for portable matte assets, not ad hoc external paths.

## Future per-pixel modulation

Expose the same immutable, bounded device-local field contract (device,
texture/raster/orientation/format, activation/moment, validity and lifetime)
to a GPU effects pass with a scalar channel mapping (luma, alpha, RGB, range,
invert, gain). One field may drive displacement, hue or mask per pixel without
converting the existing CPU scalar LFO parameter model into a per-pixel
loop. Explicit dependency graph/cycle detection is required before live
video or multiple deck fields. Passing an output texture through this
contract does not by itself imply supported live-video ISF inputs.

## Current proof

`native/core/matte_wipe.hpp` is the pure reference, tested through
`tools/matte_wipe_check.cpp`. `tools/matte_wipe_gpu_ref.cpp` writes exact
CPU expected diagnostic pixels. `tools/check_matte_wipe_gpu.py` compiles an
original ISF diagnostic through an existing verified Deckboy executable and
executes the mask math on actual software Vulkan. It uses two independently
created imported PNGs, and a generated mathematical field for distinct and
repeated moments. It encodes retained alpha and both bytes of the 16-bit
key in opaque RGB for exact PPM verification; a separate case verifies
unaltered RGB. This does **not** exercise the existing production transition
entrypoint, a separate live source texture, output compositor or physical GPU.
The GPU dump's readback is for verification only, not a proposed live path.

```sh
g++ -std=c++20 -O2 -Inative tools/matte_wipe_check.cpp -o /tmp/matte-check
/tmp/matte-check
g++ -std=c++20 -O2 -Inative tools/matte_wipe_gpu_ref.cpp -o /tmp/matte-ref
python tools/check_matte_wipe_gpu.py --exe /path/to/Deckboy \
  --reference /tmp/matte-ref --work /tmp/matte-gpu-proof-new
```
