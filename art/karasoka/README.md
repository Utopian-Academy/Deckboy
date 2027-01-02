# Karasoka artwork

The runtime loads the nine transparent PNG tiles in `data/karasoka/table`.
They are renders of `table.blend`, built by `tools/build_karasoka_table_blender.py`
with Blender 4.5 Cycles. The tile manifest records the scene-script, atlas and
tile hashes. Blender is not needed to play.

`prism-finch.blend` is the editable scene for the Prism Finch figurine.
Regenerate it with `tools/render_karasoka_prism.py`, passing the repository root
after `--`. Rat Dad uses the archived Deckboy pixel illustration, not the old
experimental `rat-dad.blend` sculpture. Rebuild the portrait with
`python tools/render_karasoka_rat_dad_pixel.py` (Pillow, numpy and OpenCV).
The other portrait PNGs are crops of the existing Deckboy cast-study card art;
their manifest records source and output hashes. The app draws its own localized
labels and current edge values over the artwork, then projects the card and
animated foil through SDL. These are not live Blender scenes.

Run `python tools/check_karasoka_table.py` and
`python tools/check_karasoka_portraits.py` to verify the bundled assets.
