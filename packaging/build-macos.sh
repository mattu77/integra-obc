#!/usr/bin/env bash
# packaging/build-macos.sh <source-dir> <out-dir>: builds the macOS disk image
# (integra-obc-<version>-macos-<arch>.dmg) on a Mac, from a source tree of the
# public configuration (OBC_ENGINE_DATA off).
#
# Needs Xcode's command line tools and the libraries from
#   Apple silicon (arm64): Homebrew: cmake ninja pkgconf qt ffmpeg harfbuzz
#   Intel (x86_64): MacPorts (Homebrew has no Intel bottles any more): cmake ninja
#     pkgconfig qt6-qtbase qt6-qtsvg qt6-qtshadertools qt6-sqlite-plugin ffmpeg8 harfbuzz
# (harfbuzz: the shaping of V4 text, found with pkg-config; without it the build goes on and V4 text
# has no GPOS kerning and no ligatures — the configure output says which).
# QT_PREFIX and FFMPEG_PREFIX override where they are looked for.
#
# OBC Editor.app holds the whole installation: the editor, obc-renderer,
# obc-db and obc-db-tray in Contents/MacOS (the editor starts the renderer
# next to it), the OBC plugin bundles in Contents/Resources/plugins (in
# Contents/PlugIns codesign would take them for malformed macOS bundles), Qt
# and FFmpeg in Contents/Frameworks. OBC Control.app is a second, self-contained bundle
# (its own Qt in Contents/Frameworks, no FFmpeg): an operator machine may get only that
# one, and a program inside OBC Editor.app would run under the editor's name and icon.
# Both are signed ad hoc (no Developer ID): the first start has to be allowed in
# System Settings → Privacy & Security → Open Anyway.
set -euo pipefail
src=$(cd "$1" && pwd)
mkdir -p "$2"; out=$(cd "$2" && pwd)
arch=$(uname -m)
if [ "$arch" = arm64 ]; then
    pkgs=/opt/homebrew; QT=${QT_PREFIX:-$pkgs}; FF=${FFMPEG_PREFIX:-$pkgs}
else
    pkgs=/opt/local; QT=${QT_PREFIX:-$pkgs/libexec/qt6}; FF=${FFMPEG_PREFIX:-$pkgs/libexec/ffmpeg8}
fi
export PATH="$QT/bin:$pkgs/bin:$PATH"
qtplugins=$( (qtpaths6 --query QT_INSTALL_PLUGINS || qtpaths --query QT_INSTALL_PLUGINS) 2>/dev/null || true)
[ -d "$qtplugins" ] || { echo "no Qt plugin folder (qtpaths)"; exit 1; }
version=$(sed -n 's/^ *VERSION \([0-9][0-9.]*\)$/\1/p' "$src/CMakeLists.txt" | head -1)
[ -n "$version" ] || { echo "no version in $src/CMakeLists.txt"; exit 1; }
# obc-db keeps its catalogue in SQLite: without Qt's driver the image would have no database.
[ -e "$qtplugins/sqldrivers/libqsqlite.dylib" ] \
    || { echo "Qt's SQLite driver is missing (MacPorts: port install qt6-sqlite-plugin)"; exit 1; }

work=$(mktemp -d "${TMPDIR:-/tmp}/obc-macos.XXXXXX")
trap 'rm -rf "$work"' EXIT
# The HTML user manual needs pandoc (MacPorts: port install pandoc; Homebrew: brew install
# pandoc); OBC_MANUAL_PDF=<file> (tools/manual/build-pdf.sh) adds the PDF manual.
# OBC_MANUAL_DIR=<dir> uses pages already made elsewhere (<build>/manual of another build, with
# the PDF as integra-obc-manual.pdf) instead of pandoc.
manual_mode=ON
[ -n "${OBC_MANUAL_DIR:-}" ] && { [ -f "$OBC_MANUAL_DIR/index.html" ] || { echo "OBC_MANUAL_DIR has no index.html"; exit 1; }; manual_mode=OFF; }
cmake -S "$src" -B "$work/build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DOBC_ENGINE_DATA=OFF -DOBC_BUILD_TESTS=OFF \
    -DOBC_BUILD_MANUAL=$manual_mode ${OBC_MANUAL_PDF:+-DOBC_MANUAL_PDF="$OBC_MANUAL_PDF"} \
    -DCMAKE_PREFIX_PATH="$QT;$FF" -DCMAKE_INSTALL_PREFIX="$work/stage"
cmake --build "$work/build"
for c in obc-editor obc-renderer obc-db obc-control plugins; do
    cmake --install "$work/build" --component "$c" --strip
done
if [ -n "${OBC_MANUAL_DIR:-}" ]; then
    rm -rf "$work/stage/share/obc/manual"
    mkdir -p "$work/stage/share/obc"
    cp -R "$OBC_MANUAL_DIR" "$work/stage/share/obc/manual"
fi

dmgroot="$work/dmg"
app="$dmgroot/OBC Editor.app"
mkdir -p "$dmgroot"
mv "$work/stage/obc-editor.app" "$app"
# The Finder/Dock/Launchpad entry runs the editor as `--engine spawn` (its own renderer); an
# app opened by Launch Services gets no arguments, so the same choice comes through OBC_ENGINE.
chmod u+w "$app/Contents/Info.plist"   # read-only from some Qt/CMake installs (Homebrew)
plutil -insert LSEnvironment -json '{"OBC_ENGINE":"spawn"}' "$app/Contents/Info.plist"
ctl="$dmgroot/OBC Control.app"
mv "$work/stage/obc-control.app" "$ctl"
cp "$work/stage/bin/obc-renderer" "$work/stage/bin/obc-db" "$work/stage/bin/obc-db-tray" "$app/Contents/MacOS/"
mkdir -p "$app/Contents/Resources/plugins"
cp -R "$work/stage/lib/obc/plugins/"*.obcplugin "$app/Contents/Resources/plugins/"
# The user manual (F1, Help menus; src/help/ManualLocator finds Contents/Resources/manual).
cp -R "$work/stage/share/obc/manual" "$app/Contents/Resources/manual"
cp -R "$work/stage/share/obc/manual" "$ctl/Contents/Resources/manual"

# The offscreen platform too (obc-renderer --headless, as the editor may start it); macdeployqt
# deploys cocoa only, but rewrites the links of what it is given with -executable.
mkdir -p "$app/Contents/PlugIns/platforms"
cp "$qtplugins/platforms/libqoffscreen.dylib" "$app/Contents/PlugIns/platforms/"
macdeployqt "$app" -always-overwrite \
    -executable="$app/Contents/PlugIns/platforms/libqoffscreen.dylib" \
    -executable="$app/Contents/MacOS/obc-renderer" \
    -executable="$app/Contents/MacOS/obc-db" \
    -executable="$app/Contents/MacOS/obc-db-tray" \
    -libpath="$FF/lib" -libpath="$pkgs/lib"
macdeployqt "$ctl" -always-overwrite -libpath="$pkgs/lib"

# What macdeployqt left pointing into the package manager (a library it reached through
# another path, such as Homebrew's opt/ links): copied into Frameworks once and relinked,
# until nothing is left. Per bundle: each has its own Frameworks.
external='^(/opt/local|/opt/homebrew|/usr/local)/'
relink_bundle() { # <bundle>
# No `< <(…)` here: macOS's bash 3.2 leaks the descriptors of process substitutions in
# loops ("cannot duplicate fd: Too many open files" with a 256 limit).
local app=$1 fw="$1/Contents/Frameworks" pass fixed f own dep name files deps
for pass in 1 2 3 4 5; do
    fixed=0
    files=$(find "$app" -type f \( -perm +111 -o -name '*.dylib' \))
    while IFS= read -r f; do
        [ -n "$f" ] || continue
        # A library's own install name (its first otool -L line) too.
        own=$(otool -D "$f" 2>/dev/null | tail -n +2 | head -1)
        if [[ "$own" =~ $external ]]; then
            install_name_tool -id "@executable_path/../Frameworks/$(basename "$own")" "$f" 2>/dev/null
            fixed=1
        fi
        deps=$(otool -L "$f" 2>/dev/null | tail -n +2 | awk '{print $1}' | grep -E "$external" || true)
        [ -n "$deps" ] || continue
        while IFS= read -r dep; do
            [ -n "$dep" ] || continue
            name=$(basename "$dep")
            if [ ! -e "$fw/$name" ]; then
                cp -L "$dep" "$fw/$name"
                chmod u+w "$fw/$name"
                install_name_tool -id "@executable_path/../Frameworks/$name" "$fw/$name" 2>/dev/null
            fi
            install_name_tool -change "$dep" "@executable_path/../Frameworks/$name" "$f" 2>/dev/null
            fixed=1
        done <<< "$deps"
    done <<< "$files"
    [ "$fixed" = 1 ] || break
done
}
relink_bundle "$app"
relink_bundle "$ctl"

# Nothing may still point into MacPorts, Homebrew or the build tree.
leaks=$(find "$app" "$ctl" -type f \( -perm +111 -o -name '*.dylib' \) -exec otool -L {} + 2>/dev/null \
    | awk -v pat="^(/opt/local|/opt/homebrew|/usr/local|$work)" '/:$/ {file=$0; next} $1 ~ pat {print file " " $1}' || true)
if [ -n "$leaks" ]; then
    echo "libraries outside the bundle:"; echo "$leaks"; exit 1
fi

# Ad hoc signatures: every plugin module, then the bundle (its frameworks and helpers).
find "$app/Contents/Resources/plugins" -name '*.dylib' -exec codesign --force --sign - {} +
codesign --force --deep --sign - "$app"
codesign --verify --deep --strict "$app"
codesign --force --deep --sign - "$ctl"
codesign --verify --deep --strict "$ctl"

cp "$src/LICENSE" "$dmgroot/LICENSE.txt"
cp "$src/README.md" "$dmgroot/README.md"
ln -s /Applications "$dmgroot/Applications"
dmg="$out/integra-obc-$version-macos-$arch.dmg"
rm -f "$dmg"
hdiutil create -volname "Integra OBC $version" -srcfolder "$dmgroot" -fs HFS+ -format UDZO -ov "$dmg"
echo "$dmg"
