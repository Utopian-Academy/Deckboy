#!/bin/bash
# The release copy's real Deckboy.app with the new icons, through package_macos.sh's own disk image steps.
set -ex; VERSION=$(cat VERSION); REPO_ROOT=$PWD; OUTPUT_DIR=$PWD/dist; mkdir -p dist/staging out
Z=$(find package -name "Deckboy-$VERSION-macos-arm64.zip" | head -1); ditto -x -k "$Z" dist/staging; rm "$Z"
APP=$(find dist/staging -maxdepth 2 -name Deckboy.app | head -1); STAGE_DIR=$(dirname "$APP"); STAGE_NAME=$(basename "$STAGE_DIR")
RESOURCES_DIR="$APP/Contents/Resources"; ls "$STAGE_DIR"; codesign --verify --deep --strict "$APP"
export DECKBOY_MACOS_ASSETS_CAR=$(find icons -name Assets.car | head -1) DECKBOY_REQUIRE_MODERN_ICON=1
P=tools/package_macos.sh
sed -n '/^# --- App and show-file icons/,/^# --- Info.plist/p' $P > /tmp/icons.sh
sed -n '/^# --- Disk image/,/^# --- Notarisation/p' $P > /tmp/dmg.sh
python3 -m venv /tmp/v && /tmp/v/bin/pip install -q dmgbuild==1.6.7; export PATH="/tmp/v/bin:$PATH"
. /tmp/icons.sh; ls -la "$RESOURCES_DIR" | grep -iE 'icns|car'; ls -la "$DISK_ICON"; [ ! -e "$RESOURCES_DIR/DeckboyDisk.icns" ]
codesign -s - -f "$APP"; codesign --verify --deep --strict "$APP"
rm -rf package; . /tmp/dmg.sh; ls -la dist/*.dmg
M=$(mktemp -d); hdiutil attach "$DMG_PATH" -mountpoint "$M" -nobrowse -quiet
{ test -d "$M/Deckboy.app"; test -L "$M/Applications"; ls -la "$M"; codesign --verify --deep --strict "$M/Deckboy.app"; echo "signature ok"
"$M/Deckboy.app/Contents/MacOS/Deckboy" --self-check | head -12; cmp "$M/.VolumeIcon.icns" "$DISK_ICON"; echo "disk icon ok"; } 2>&1 | tee out/check.txt
hdiutil detach "$M" -force -quiet; set +e; bash shots/mac_shot.sh "$DMG_PATH" out/real
