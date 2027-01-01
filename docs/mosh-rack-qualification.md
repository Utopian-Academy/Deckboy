# Mosh Rack qualification (private candidate)

Comparison source: [ISOSCELES ISO DataMosh public description](https://www.patreon.com/isoscelesVJ/posts/plugin-iso-179267718), checked 2027-01-01. This is a feature-level comparison, not a claim of identical algorithms, presets, performance, or host compatibility. The public description does not disclose the individual implementations.

| Advertised capability | Deckboy source and disposition |
| --- | --- |
| Three serial motion-vector bays | `native/core/mosh_rack.hpp` and the Flow Mosh GPU kernels: three serial transforms with individual mix controls. Motion is estimated from source pictures, not extracted codec motion vectors. |
| 143 mods | 13 independently implemented transform families, 11 shape settings per family, 143 selectable variations. Not 143 independently designed algorithms; ISO's private implementations are unknown. |
| Five live refresh techniques | Uniform blend, checker, scanline, luma and motion policies in the CPU and GPU kernels. These are independent designs, not verified copies of ISO's five techniques. |
| Cut detection | Live rack: 4x4 luma probes with off/hold/refresh policies. Prepared codec copies: existing `findHardCuts` forces keyframes, which the existing decoder withholds after the first. A flash can trigger the live detector. |
| MPEG-4 Part 2 / MPEG-2 | Existing classic/extreme MPEG-4 AVI preparation plus new MPEG-2 in MKV. Both use the existing datamosh decode path. MPEG-2 audio uses MP2 stereo, or PCM for multichannel. These are not codec controls for the separate live rack. |
| 30 presets | 30 original Deckboy rack configurations, exposed in the inspector and via `FX MOSHRACK`. Not Resolume preset files. |
| GPU and CPU fallback | Rack uses the native GPU dispatcher where admitted and the processor reference otherwise; legacy GPU-only effects may still prevent an entire mixed stack from falling back equivalently. CPU performance is not a real-time guarantee. |
| Resolume FFGL host/plugin | Not implemented or claimed. Deckboy is a standalone cue application; Spout/Syphon can route pictures to or from other applications but do not load FFGL plugins. |

## Qualification

- `deckboy-mosh-rack-check`: 1,766 checks for operator signatures, presets, state, cuts and extended values.
- `deckboy-flow-mosh-fm1-check`: 34 legacy state checks.
- `deckboy-flow-mosh-device-check`: native GPU dispatch and ownership tests plus 715 operator/refresh CPU/GPU comparisons on Windy's D3D12 backend. Worst mean error 0.105 of an 8-bit level on the synthetic test; peak constrained to 8 levels. This is not a full multi-frame HDR qualification.
- `tools/check_encode_formats.py --only datamosh_mpeg2`: 12 real FFmpeg encode/readback cases passed, including odd sizes, HDR input, alpha input and multichannel audio.
- Opt-in `deckboy-flow-mosh-device-check --hdr`: real D3D11 half-float output versus the deep processor reference for all five refresh modes across three frames; worst mean linear error 0.00271, peak light 3.56 times SDR white. This is synthetic texture testing, not physical HDR output qualification.
- Opt-in `deckboy-flow-mosh-device-check --bench`: synthetic upload + GPU dispatch + readback averaged 3.7 ms at 1080p and 14.0 ms at 4K; CPU copy + apply averaged 65.4 ms and 271.8 ms respectively on Windy. Short isolated measurements, not full-app frame cadence or a sustained benchmark.
- Metal, Linux, physical HDR, sustained frame cadence and the full release CI remain unqualified for this change. Do not publish on the strength of this local result alone.
