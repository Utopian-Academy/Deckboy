# Experimental shot / effect-group bake cache (RAM-only)

Private prototype against Deckboy commit `988f212f638e1e9db6d25af6618b10e62ccdca20`. It is not linked into the application, does not serialize a project, does not alter cue order or cue kinds, has no GPU handoff, and is not a release feature. Its only integration is an isolated native test target.

## Inspiration and deliberate differences

RSMPS at commit `06db7beb39cfdf6ba681ab3812fd95abf3711032` describes a Cache/Bake node that can replace upstream image evaluation with a stored sequence, bypass the bake for live comparison, report stale inputs, and optionally follow edits. It distinguishes approximate/compressed previews from lossless export. Its shot action explicitly rewires the graph, preserves consumer order, and schedules prerequisites before baking.

- [RSMPS Cache/Bake handbook](https://github.com/GustafMos/rsmps/blob/06db7beb39cfdf6ba681ab3812fd95abf3711032/docs/handbook/nodes/cache.md)
- [RSMPS shot action](https://github.com/GustafMos/rsmps/blob/06db7beb39cfdf6ba681ab3812fd95abf3711032/src/engine/lib/cache-shot.ts)
- [MIT license (RSMPS contributors, 2026)](https://github.com/GustafMos/rsmps/blob/06db7beb39cfdf6ba681ab3812fd95abf3711032/LICENSE)

This is independent C++ implementation of the ideas, not a port of the RSMPS graph code. In particular Deckboy is a live cue-deck, not a node editor. An existing `Cue::id` is an internal UUID; `Cue::cueId` is an operator-facing short ID and is not a suitable cache identity. `CueKind::Group` and `Cue::groupId` implement the existing GO/sequence/multi-output/layer/timeline workflow in `native/app/app_groups.ipp`. A proposed effect-group bake scope is an independent, stable *staged* identity, not a new show group or a cue list rewrite. No RSMPS code is copied.

## Prototype API and invariants

`native/core/shot_bake_cache.hpp` defines a RAM-only RGBA8 frame-cache control primitive.

- Explicit project and cue UUID, optional effect-group UUID, source-content digest, ordered effect graph, canonical parameter/automation, masks/assets, external input sequence, renderer/shader/backend/color-pipeline fingerprint, frame window, rational frame rate, geometry and pixel schema. Key equality compares every field. The caller must eventually supply nonzero canonical digests over actual content/semantic state; the prototype does not compute or authenticate them. Stable UUID lengths, dimensions, frame count, rational clock and byte arithmetic are checked. Live external inputs are rejected; only explicitly deterministic or frozen-input jobs can bake.
- `desire(currentKey)` changes expected identity on an edit; invalid/live key makes cached output unavailable. A valid explicit `begin` supersedes the previous generation, retains the last published immutable clip for comparison, checks capacity, and creates a single-worker staging handle. Duplicate/out-of-range/wrong-size frames cannot be accepted. Cancellation/edit/another begin supersedes the generation. A complete current-owner/current-key/current-token stage publishes once, atomically, without copying the entire frame buffer. Partial, late, foreign-owner and cancelled workers cannot replace pixels.
- The desired key and published clip are one immutable atomic shared state: a caller supplying an old key after a desired change cannot select old program pixels. `AlwaysLive` bypasses without deleting the bake; `PreferFresh` serves exact matching cache when allowed. `HoldStalePreview` is an explicit Preview-only option, and only within the same owner, domain, geometry and frame range. Fresh preview-quality bytes can be useful for private comparison; program and export require a fresh `ExactPixels` capture. Unavailable/invalid/budget-exhausted state falls back to Live, never a partial clip or a neighboring cue.
- One controller stores one currently published clip, but callers can pin older immutable clip handles. The logical resident budget charges the pixel payload, a frame-completion flag per frame and a conservative fixed metadata allowance to each stage/clip until the last lease goes away. Cap is at most 256 MiB, 3600 frames, 8192 per dimension with a separate byte calculation. A budget smaller than the next complete stage refuses it, never evicts an in-use snapshot. The budget is not a process-wide memory meter or a promise about allocator bookkeeping; external caller buffers, renderer/GPU resources and OS allocations are outside it.
- `Clip::frame(index)` is a const span tied to the retained clip handle. `read` does not take the explicit writer control mutex, but standard-library atomic shared pointers are not guaranteed lock-free. Final lease destruction can free memory on the caller's thread. No real-time scanout claim follows from this prototype.

## Integration gates before real show use

1. Specify canonical cross-platform key serialization/digests, source media bytes or verified content IDs, ordered group/effect inputs, masks, parameter/keyframe/time mapping, shader/pixel format/color metadata and renderer generation. Dynamic camera/network/FFT/timecode/remote inputs remain live unless a separately captured immutable input sequence is explicitly frozen. HDR/float frames and color conversion need a new versioned schema; this v1 intentionally supports tightly packed RGBA8 only.
2. Use an explicit offline bake request, bounded staging worker and cancellation on every project, cue, asset, group/effect or renderer-generation change. Maintain a separate effect-group ID and graph/order fingerprint; do not overload `Cue::groupId`, insert cues, clear GO state, or reorder running cues. Provide reversible preview/compare, stale readout and explicit discard as UI actions only after the existing show transport and permissions are understood.
3. Render and compare on the actual backend. Ensure cache reads return a prepared GPU upload/resource or safe fallback without new allocation, disk I/O, blocking fences, or last-reference destruction on the live render thread. Add a non-real-time retirement queue and global CPU/GPU budget before linking. No background auto-bake while a show runs; no disk/project writes without explicit user-authorized save/export.
4. Integrate only with preview first. Verify deterministic frame equivalence, output parity, source/hardware changes, concurrent edits/cancel/close, memory pressure, timecode/pause/scrub/seek/loop and multi-deck/cue/group transitions. Preserve original output-cache lifecycle regression and all show gates. Windows, macOS, Vulkan/D3D/Metal, NDI, HDR, actual GPU, display and live rehearsal remain untested. No tag/release/public push.

## Native test

```sh
g++ -std=c++20 -O2 -Wall -Wextra -Wshadow -Werror -pthread -I native \
  tools/shot_bake_cache_check.cpp -o /tmp/deckboy-shot-bake-cache-check
/tmp/deckboy-shot-bake-cache-check
```

The isolated test covers key differences, bounds and overflow, exact stage size, duplicate and partial writes, same-key supersession, edit/change, cancel and foreign-cache token rejection, stale expected identity after edit, strict fresh exact program/export, explicit same-scope stale preview, pinned-reader accounting, budget refusal and reclamation, concurrent same- and differing-key publishes, discard, and clip lifetime past controller destruction. The targeted source archive is not a complete application checkout, so use the standalone command here; the CMake registration allows full upstream CTest only when integrated into an actual checkout.
