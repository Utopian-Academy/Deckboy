# SPDX-License-Identifier: GPL-3.0-or-later
# Evaluated by dmgbuild; no Finder or AppleScript session is used.
from pathlib import Path

app = Path(defines["app"]).resolve()
art = Path(defines["art"]).resolve()
files = [str(app), (defines["readme"], "README.txt")]
symlinks = {"Applications": "/Applications"}
format = "UDZO"
filesystem = "HFS+"
background = str(art / "dmg-background.tiff")
icon = str(Path(defines["disk_icon"]).resolve())
# The height counts the title bar (28 points, 32 from macOS 26), so the window
# is that much taller than the 524-point picture. At 480 it was shorter: both
# scroll bars showed and the README's name was cut off. The places are the
# picture's own: DMG_APP and the rest in tools/generate_platform_art.py.
window_rect = ((160, 120), (640, 552))
icon_locations = {"Deckboy.app": (170, 278), "Applications": (470, 278), "README.txt": (540, 440)}
icon_size = 96
text_size = 12
show_status_bar = False
show_tab_view = False
show_toolbar = False
show_pathbar = False
show_sidebar = False
default_view = "icon-view"
include_icon_view_settings = True
include_list_view_settings = False
arrange_by = None
