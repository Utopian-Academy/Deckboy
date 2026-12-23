# The Deckboy theme, mixed with VST3s (Windy, 2026-12-23)

`deckboy-theme-vst-mix.mp4`: 42 s, 1080x1920, rendered by `MUSIC RENDER` from a desk built from this branch
(#80 + `deckboy-theme-mixed.poop`). Tune, players, notes and ending unchanged; the picture is
frame-for-frame the same as the render without plugins. Deckboy's own effects stay where they were.

| Strip | What plays there | Deckboy's own (kept) | VST3 added |
|---|---|---|---|
| 1 | marimbas and bombarde: the tune | sends to room and echo | **PSP VintageWarmer2**, its Mix at 40% (warmth, strikes kept) |
| 3 | ophicleide: the bass | low pass (letter J) | **FabFilter Saturn 2** after it, band 1 drive 25 |
| 4 | taiko: the kick | compressor | **FabFilter Pro-C 2** after it, its default parallel mix (50%) |
| S1 | the room | (Deckboy reverb replaced) | **ValhallaRoom**, fully wet |
| MASTER | everything | - | **FabFilter Pro-L 2**: true-peak limiting on, gain about +3 dB, output 95 |

Channels 2, 5, 6 and the echo send S2 are as they were.

Measured: -15.0 LUFS integrated, -1.2 dBFS true peak (the mix without plugins: -16.7 LUFS, -1.0 dBFS).
Pro-L 2 reports 2880 samples (60 ms) of latency; the render makes up for it, and the attacks land
5 ms later than without it (under a frame). No dropouts, no demo noise in the spectrogram.

The commands, after `MUSIC IMPORT deckboy-theme-mixed.poop`:

```
MUSIC FX S1 1 PLUGIN ValhallaRoom
MUSIC FX S1 1 PARAM mix 100
MUSIC FX 1 ADD plugin 100
MUSIC FX 1 1 PLUGIN PSP VintageWarmer2
MUSIC FX 1 1 PARAM 13 40
MUSIC FX 3 ADD plugin 100
MUSIC FX 3 2 PLUGIN FabFilter Saturn 2
MUSIC FX 3 2 PARAM 12 25
MUSIC FX 4 ADD plugin 100
MUSIC FX 4 2 PLUGIN FabFilter Pro-C 2
MUSIC FX MASTER ADD plugin 100
MUSIC FX MASTER 1 PLUGIN FabFilter Pro-L 2
MUSIC FX MASTER 1 PARAM 11 100
MUSIC FX MASTER 1 PARAM 19 95
MUSIC FX MASTER 1 PARAM 1 10
MUSIC RENDER <out.mp4> 42 1080x1920
```

Not for merging.
