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

- `tracker-collage.poop`: *Deckboy Collage*, the Deckboy theme note for note
  at 145 BPM, played by real footage with its own recorded sound: a ship's
  horn carries the tune and, slowed down, the bass; a farm bell doubles it; a
  smith's hammer, a bucket of water, a typewriter key and a pool break are the
  beat, with rain at the start and an RS-25 engine test at the top. Open it
  with OPEN in MUSIC mode. Its clips are public domain, CC0, CC BY 3.0 and
  CC BY 4.0, credited in `collage-colour/CREDITS.txt` (and inside the song);
  `cuts.txt` there says where each was cut.

Rebuild with (the cut clips are on the branch `claude/collage-footage`):

```bash
python tools/build_tracker_collage.py --media <folder of the cut clips>
```
