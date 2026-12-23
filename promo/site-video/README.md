# The tracker's mixer with real VST3s (for the site video, #70)

Filmed on Windy, 2026-12-23: only that PC has the VST3s. Not for merging.

- `tracker-mixer-vst.mp4`: 7.0 s, 1920x1080, 60 fps, no sound (the video keeps its own mix). Deckboy's window only
  (captured by its window handle, cursor hidden), ui scale 1.5, the music tracker's MIX view, Deckboy Collage with
  the VST mix playing from pattern 04 row 00 (aligned to Deckboy's own position report, within a frame or two).
- `tracker-mixer-vst-still.png`: a frame from the middle of the clip, the same view.

What the slots show: each strip's effect slots, with names cut short by the column width:
1 Tune `PSPaudi...` (PSP VintageWarmer2), 3 Bass `Low pass` + `FabFilte...` (Saturn 2), 4 Kick `Compressor` +
`FabFilte...` (Pro-C 2), S1 Room `Valhalla...` (ValhallaRoom), S2 Echo `Delay` + `Low pass`, MASTER `FabFilte...`
(Pro-L 2). Below them the selected strip's chain shows its plugin in full: **PSP VintageWarmer2**, with its
controls (AMOUNT 100, Process 100, Mode 0, Mono Stereo 100, Link 100). On the right, the six players' clips.

Built from #80 (c965bcd6) with the mix in theme-mix/VST-MIX.md (branch claude/theme-vst-mix).
