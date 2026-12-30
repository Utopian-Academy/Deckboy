#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Install the common desktop resources into a package's share directory.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
SHARE="${1:?destination share directory required}"
mkdir -p "$SHARE/applications" "$SHARE/metainfo" "$SHARE/icons" "$SHARE/mime/packages"
cp "$ROOT/tools/flatpak/io.github.utopian_academy.Deckboy.desktop" "$SHARE/applications/"
cp "$ROOT/tools/flatpak/io.github.utopian_academy.Deckboy.Mini.desktop" "$SHARE/applications/"
cp "$ROOT/tools/flatpak/io.github.utopian_academy.Deckboy.metainfo.xml" "$SHARE/metainfo/"
# A software centre shows the version it reads here, and the file in the tree
# stood at 0.99.357 for eighty releases. So the package's own version goes in,
# with the date its CHANGES.md heading carries.
VERSION="$(tr -d '[:space:]' < "$ROOT/VERSION")"
DATE="$(sed -n "s/^## \([0-9-]\{10\}\) - v$VERSION\( .*\)\{0,1\}$/\1/p" "$ROOT/CHANGES.md" | head -1)"
sed -i.bak "s|<release version=\"[^\"]*\" date=\"[^\"]*\"/>|<release version=\"$VERSION\" date=\"${DATE:-$(date +%F)}\"/>|" \
  "$SHARE/metainfo/io.github.utopian_academy.Deckboy.metainfo.xml"
rm "$SHARE/metainfo/io.github.utopian_academy.Deckboy.metainfo.xml.bak"
grep -q "<release version=\"$VERSION\"" "$SHARE/metainfo/io.github.utopian_academy.Deckboy.metainfo.xml"
cp -R "$ROOT/art/linux/hicolor" "$SHARE/icons/"
cp "$ROOT/art/linux/io.github.utopian_academy.Deckboy.xml" "$SHARE/mime/packages/"
