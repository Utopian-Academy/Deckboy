#!/bin/bash
# The real packaging steps for the disk image, around a stand-in app.
set -ex; V=$(cat VERSION); APP=stage/Deckboy.app; R=$APP/Contents/Resources; mkdir -p $R $APP/Contents/MacOS out
cp /usr/bin/true $APP/Contents/MacOS/Deckboy
bash tools/build_macos_icons.sh $R; mv $R/DeckboyDisk.icns stage/
N=""; [ -f $R/Assets.car ] && N="<key>CFBundleIconName</key><string>Deckboy</string>"
cat > $APP/Contents/Info.plist <<P
<?xml version="1.0" encoding="UTF-8"?><!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd"><plist version="1.0"><dict>
<key>CFBundleName</key><string>Deckboy</string><key>CFBundleIdentifier</key><string>org.deckboy.standin</string><key>CFBundleExecutable</key><string>Deckboy</string>
<key>CFBundlePackageType</key><string>APPL</string><key>CFBundleShortVersionString</key><string>$V</string><key>CFBundleIconFile</key><string>Deckboy</string>$N</dict></plist>
P
codesign -s - -f $APP; echo "Read me" > stage/README-macOS.txt
python3 -m venv /tmp/v && /tmp/v/bin/pip install -q dmgbuild==1.6.7
mkdir art-out; tiffutil -cathidpicheck art/macos/dmg-background.png art/macos/dmg-background@2x.png -out art-out/dmg-background.tiff
/tmp/v/bin/dmgbuild -s tools/dmg_settings.py -D app=$APP -D art=art-out -D readme=stage/README-macOS.txt -D disk_icon=stage/DeckboyDisk.icns "Deckboy $V" new.dmg
set +e; bash shots/mac_shot.sh new.dmg out/after
