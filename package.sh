#!/bin/bash
# Assembles package/ (what goes on the card: "Gormless Bubbling.sh" + gormlessbubbling/). Needs build_sf3500.sh output.
set -e
cd "$(dirname "$0")"
BIN=build-sf3500/gormless.stripped.mipsel
[ -f "$BIN" ] || { echo "build first: ./build_sf3500.sh"; exit 1; }
if grep -q GB_HEADLESS "$BIN"; then echo "refusing to package a test build"; exit 1; fi
P=package/gormlessbubbling
mkdir -p "$P/gamedata" "$P/licenses"
cp "package-src/Gormless Bubbling.sh" package/
cp package-src/run.sh package-src/config.txt package-src/README.txt package-src/NOTICE.md package-src/boxart.png "$P/"
cp package-src/licenses/* "$P/licenses/"
cp soundfont/TimGM6mb.sf2 "$P/soundfont.sf2"
cp "$BIN" "$P/gormless.mipsel"
cat > "$P/gamedata/PUT-GORMLESS-BUBBLING-HERE.txt" <<'EOT'
Copy the original download (gormlessbubbling.zip, or the "Gormless Bubbling.exe" inside it) into this folder,
then start the port.
Download: https://www.caiman.us/scripts/fw/f1343.html
EOT
chmod +x "package/Gormless Bubbling.sh" "$P/run.sh" "$P/gormless.mipsel"
# nothing of the game may be in the package
if find package -iname '*.mid' -o -iname '*.wav' -o -iname '*.zip' -o -iname '*.exe' -o -iname '*.gmd' | grep -q .; then echo "game files found in package/"; exit 1; fi
md5sum "$P/gormless.mipsel"
echo "package ready: package/"
