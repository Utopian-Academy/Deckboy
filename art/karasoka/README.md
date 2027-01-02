# Karasoka artwork

The runtime loads the nine transparent PNG tiles in `data/karasoka/table`.
They are renders of `table.blend`, built by `tools/build_karasoka_table_blender.py`
with Blender 4.5 Cycles. The tile manifest records the scene-script, atlas and
tile hashes. Blender is not needed to play.

`prism-finch.blend` and `rat-dad.blend` are editable scenes for the two
centered character figurines. Regenerate them with the corresponding
`tools/render_karasoka_*.py` script, passing the repository root after `--`.
The other portrait PNGs are crops of the existing Deckboy cast-study card art;
their manifest records source and output hashes. The app draws its own localized
labels and current edge values over the artwork, then projects the card and
animated foil through SDL. These are not live Blender scenes.

Run `python tools/check_karasoka_table.py` and
`python tools/check_karasoka_portraits.py` to verify the bundled assets.
