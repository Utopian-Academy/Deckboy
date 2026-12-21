# Demo Shows

Generated demo `.deckboy` files for quick layout testing:

- `demo_70_30_4pip_bg_5deck.deckboy`
  - 5 decks
  - full background + 4 right-column PiPs (70/30 style)
  - includes master cues: `Open`, `BG Only`, `PiP Motion Sweep`
- `demo_quad_2x2_4pip_bg_5deck.deckboy`
  - 5 decks
  - full background + 2x2 PiP quad
  - includes master cues: `Quad Open`, `Quad Motion`
- `demo_program_preview_clean_3deck.deckboy`
  - 3 decks
  - program background + preview PiP + corner bug
  - includes master cues: `Program+Preview+Bug`, `Program+Bug`, `Program Clean`

Regenerate with:

```bash
./scripts/generate_demo_shows.sh
```

## The music tracker's demo song

- `tracker-demo.poop`: *Steel Circuit*, the song DEMO opens in the tracker's
  MUSIC mode (a PoopTracker song file). Its kick, bass and lead clips and its
  sounds are made for Deckboy; `street.mp4` and `workshop.mp4` are moments of
  Tears of Steel (CC BY 3.0, Blender Foundation; see `CREDITS.txt` inside it).

Rebuild with:

```bash
python tools/build_tracker_demo.py
```
