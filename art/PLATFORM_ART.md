# Platform art

`python3 tools/generate_platform_art.py` draws everything here (Pillow and
numpy; any computer). Commit what it writes: packaging uses the files as they
are. It draws only from art Deckboy already had, and changes none of it:

- the painted cartridge, `art/windows/icons/deckboy_app_master.png`
- Dr. Pixel, Deckboy and Prof. Video, `art/zine/cover.png` and `back.png` (the originals; the site shows them with his moustache, painted by `tools/paint_moustache.py`)
- the Press Start 2P lettering, `data/PressStart2P.ttf`

One look: the three of them on a dark dot-matrix screen, the name in the site's
yellow, the motto under it, and rows of the music tracker behind.

| Where | What | Sizes |
|---|---|---|
| Windows setup, every page | Deckboy's tile, top right | `small-*`, 58 to 159 |
| Windows setup, while downloading and installing | the banner, under the progress bar | `scene-*`, 596 to 1630 wide, clear outside the banner |
| Windows setup, last page | the three of them waving | `wizard-*`, 202 to 534 wide |
| Mac disk image | the window: banner, arrows, the README's line | 640 x 524 points, and twice that |
| Mac disk image | the mounted disk's icon: the bare cartridge | `disk-*`, 16 to 1024 |
| App and show-file icons | cartridge; folded page with it | Windows ICO 16 to 256, Linux 16 to 512, Mac 16 to 1024 |
| App icon, macOS 26 | the cartridge as a clear foreground; the system does the rest | `Deckboy.icon` |
| Linux software centres | icon, screenshots, tile colour, version | `tools/flatpak/*.metainfo.xml` |
| Pocket on Android | icon, and its one-colour version for themed home screens | five densities |

The Windows sizes are Inno Setup 6.6's own, one for each scale from 100 to 250
percent. From 32 pixels up an icon is the painted cartridge, scaled smoothly;
16 and 24 are drawn on their own grid. There is no SVG: the cartridge is a
painting, and a desktop that found an SVG would show that instead of it.

**Light and dark.** Windows setup follows the system's setting; its pictures
have clear edges and suit both. The Finder writes icon names in black in both,
so the Mac window puts them on the lit part of the screen.

The cartridge's greens: ink #091B0C, body #7E9741, highlight #DAE370, mid
#496821, screen #274B17, play #B8EB1E, tally #FFB418. The site's yellow is
#FCFE1F. These are artwork colours, not UI theme tokens.

Packaging commands and what they need: `docs/PACKAGING.md`.
