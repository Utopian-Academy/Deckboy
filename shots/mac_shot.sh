#!/bin/bash
# mac_shot.sh image.dmg outdir : open the disk image in the real Finder, light then dark
set -x; DMG="$1"; OUT="$2"; mkdir -p "$OUT"
# A Finder window restores what the .DS_Store says; nothing is scripted but opening it.
MNT=$(hdiutil attach -readonly -noautoopen "$DMG" | awk -F'\t' '/\/Volumes\//{print $NF}' | tail -1)
ls -la "$MNT"
for m in light dark; do
  if [ $m = dark ]; then osascript -e 'tell application "System Events" to tell appearance preferences to set dark mode to true' || defaults write -g AppleInterfaceStyle Dark
  else osascript -e 'tell application "System Events" to tell appearance preferences to set dark mode to false' || defaults delete -g AppleInterfaceStyle; fi
  sleep 2; osascript -e 'tell application "Finder" to close every window'; open "$MNT"; sleep 5
  osascript -e 'tell application "Finder" to activate'; sleep 1
  B=$(osascript -e 'tell application "Finder" to get bounds of front window'); echo "bounds $B"
  screencapture -x "$OUT/$m-screen.png"
  ID=$(python3 - <<'P' || true
import subprocess
P
)
  R=$(echo "$B" | awk -F', ' '{print $1","$2","$3-$1","$4-$2}'); screencapture -x -R"$R" "$OUT/$m-window.png"
done
system_profiler SPDisplaysDataType | grep -i resol
hdiutil detach "$MNT" -force
