#!/usr/bin/env bash
# packaging/build-macos.sh <source-dir> <out-dir>: builds the macOS disk image
# (integra-obc-<version>-macos-<arch>.dmg) on a Mac, from a source tree of the
# public configuration (OBC_ENGINE_DATA off).
#
# Needs Xcode's command line tools and, from MacPorts (Homebrew has no Intel
# bottles any more): cmake ninja pkgconfig qt6-qtbase qt6-qtsvg
# qt6-qtshadertools qt6-sqlite-plugin ffmpeg8. QT_PREFIX and FFMPEG_PREFIX override where they
# are looked for.
#
# OBC Editor.app holds the whole installation: the editor, obc-renderer,
# obc-db and obc-db-tray in Contents/MacOS (the editor starts the renderer
# next to it), the OBC plugin bundles in Contents/Resources/plugins (in
# Contents/PlugIns codesign would take them for malformed macOS bundles), Qt
# and FFmpeg in Contents/Frameworks. It is signed ad hoc (no Developer ID): the first start
# has to be allowed in System Settings → Privacy & Security → Open Anyway.
set -euo pipefail
src=$(cd "$1" && pwd)
mkdir -p "$2"; out=$(cd "$2" && pwd)
QT=${QT_PREFIX:-/opt/local/libexec/qt6}
FF=${FFMPEG_PREFIX:-/opt/local/libexec/ffmpeg8}
export PATH="$QT/bin:/opt/local/bin:$PATH"
version=$(sed -n 's/^ *VERSION \([0-9][0-9.]*\)$/\1/p' "$src/CMakeLists.txt" | head -1)
[ -n "$version" ] || { echo "no version in $src/CMakeLists.txt"; exit 1; }
arch=$(uname -m)
# obc-db keeps its catalogue in SQLite: without Qt's driver the image would have no database.
[ -e "$QT/plugins/sqldrivers/libqsqlite.dylib" ] \
    || { echo "Qt's SQLite driver is missing (port install qt6-sqlite-plugin)"; exit 1; }

work=$(mktemp -d "${TMPDIR:-/tmp}/obc-macos.XXXXXX")
trap 'rm -rf "$work"' EXIT
cmake -S "$src" -B "$work/build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DOBC_ENGINE_DATA=OFF -DOBC_BUILD_TESTS=OFF \
    -DCMAKE_PREFIX_PATH="$QT;$FF" -DCMAKE_INSTALL_PREFIX="$work/stage"
cmake --build "$work/build"
for c in obc-editor obc-renderer obc-db plugins; do
    cmake --install "$work/build" --component "$c" --strip
done

dmgroot="$work/dmg"
app="$dmgroot/OBC Editor.app"
mkdir -p "$dmgroot"
mv "$work/stage/obc-editor.app" "$app"
cp "$work/stage/bin/obc-renderer" "$work/stage/bin/obc-db" "$work/stage/bin/obc-db-tray" "$app/Contents/MacOS/"
mkdir -p "$app/Contents/Resources/plugins"
cp -R "$work/stage/lib/obc/plugins/"*.obcplugin "$app/Contents/Resources/plugins/"

# The offscreen platform too (obc-renderer --headless, as the editor may start it); macdeployqt
# deploys cocoa only, but rewrites the links of what it is given with -executable.
mkdir -p "$app/Contents/PlugIns/platforms"
cp "$QT/plugins/platforms/libqoffscreen.dylib" "$app/Contents/PlugIns/platforms/"
macdeployqt "$app" -always-overwrite \
    -executable="$app/Contents/PlugIns/platforms/libqoffscreen.dylib" \
    -executable="$app/Contents/MacOS/obc-renderer" \
    -executable="$app/Contents/MacOS/obc-db" \
    -executable="$app/Contents/MacOS/obc-db-tray" \
    -libpath="$FF/lib" -libpath=/opt/local/lib

# Nothing may still point into MacPorts or the build tree.
leaks=$(find "$app" -type f \( -perm +111 -o -name '*.dylib' \) -exec otool -L {} + 2>/dev/null \
    | grep -E '^\s+(/opt/local|/usr/local|'"$work"')' || true)
if [ -n "$leaks" ]; then
    echo "libraries outside the bundle:"; echo "$leaks"; exit 1
fi

# Ad hoc signatures: every plugin module, then the bundle (its frameworks and helpers).
find "$app/Contents/Resources/plugins" -name '*.dylib' -exec codesign --force --sign - {} +
codesign --force --deep --sign - "$app"
codesign --verify --deep --strict "$app"

cp "$src/LICENSE" "$dmgroot/LICENSE.txt"
cp "$src/README.md" "$dmgroot/README.md"
ln -s /Applications "$dmgroot/Applications"
dmg="$out/integra-obc-$version-macos-$arch.dmg"
rm -f "$dmg"
hdiutil create -volname "Integra OBC $version" -srcfolder "$dmgroot" -fs HFS+ -format UDZO -ov "$dmg"
echo "$dmg"
