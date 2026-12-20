#!/usr/bin/env bash
# Assemble the Windows installer payload, in an MSYS2 UCRT64 shell on the machine that built OBC:
#     packaging/windows/make-payload.sh [build-dir] [payload-dir]
# The programs link MSYS2's Qt, FFmpeg, HarfBuzz (obc-renderer: the shaping of V4 text) and GCC runtime,
# none of which the target has.
# ldd runs on the ORIGINAL binaries: on a copy, DLLs resolve next to it and the walk stops early.
set -euo pipefail
BUILD=${1:-build}
OUT=${2:-payload}
rm -rf "$OUT"
for c in obc-renderer obc-editor obc-db obc-control plugins; do
    cmake --install "$BUILD" --prefix "$OUT" --component "$c" --strip
done
cp packaging/windows/*.ico "$OUT/"
rm -rf "$OUT/share/applications" "$OUT/share/icons" "$OUT/share/obc/systemd"
# share/obc/manual stays: the user manual (configure the build with -DOBC_BUILD_MANUAL=ON, pandoc
# from MSYS2: pacman -S mingw-w64-ucrt-x86_64-pandoc, or any pandoc on PATH; the programs find it
# as <bin>/../share/obc/manual).
[ -f "$OUT/share/obc/manual/index.html" ] || echo "make-payload: warning: no user manual in the payload (pandoc missing?)" >&2
bin=$OUT/bin
for e in obc-editor obc-renderer obc-db obc-db-tray obc-control; do
    windeployqt6 --release --no-translations --dir "$bin" "$bin/$e.exe" >/dev/null
done
# Plugin modules resolve the C++-free runtime next to the host, and Qt's own plugins have dependencies too.
list=$(mktemp)
{ find "$BUILD" -name 'obc-editor.exe' -o -name 'obc-renderer.exe' -o -name 'obc-db.exe' -o -name 'obc-db-tray.exe' -o -name 'obc-control.exe'
  find "$OUT/lib/obc/plugins" -name '*.dll'
  find "$bin" -mindepth 2 -name '*.dll'; } > "$list.in"
QT_P=$(qmake6 -query QT_INSTALL_PLUGINS)
while read -r pat; do
    for f in $pat; do
        # a plugin copied by windeployqt: walk the original in the MSYS2 tree
        o=$QT_P/${f#"$bin/"}
        [ -f "$o" ] && f=$o
        ldd "$f" | awk '$3 ~ /^\/ucrt64\// { print $3 }' >> "$list"
    done
done < "$list.in"
sort -u "$list" | while read -r d; do
    [ -f "$bin/$(basename "$d")" ] || cp "$d" "$bin/"
done
rm -f "$list" "$list.in"
# The Vulkan loader. FFmpeg's libplacebo imports vulkan-1.dll, so without it Windows does not
# start the renderer at all ("vulkan-1.dll was not found"). The walk above never copies it: on
# the build machine it resolves to the graphics driver's copy in System32, which a PC without
# a Vulkan driver does not have. With the loader shipped, such a PC starts, finds no Vulkan
# device and the renderer draws with OpenGL; one with a driver finds its devices as before.
if ls "$bin"/libplacebo-*.dll >/dev/null 2>&1 && [ ! -f "$bin/vulkan-1.dll" ]; then
    cp /ucrt64/bin/vulkan-1.dll "$bin/"
fi
# GPL and LGPL: the installer carries the licence of OBC and of every library it bundles.
cp LICENSE "$OUT/LICENSE.txt"
pkgs=$(cd "$bin" && for d in *.dll; do [ -f "/ucrt64/bin/$d" ] && echo "/ucrt64/bin/$d"; done | xargs pacman -Qoq 2>/dev/null | sort -u)
mkdir -p "$OUT/share/licenses"
# Not every MSYS2 package ships licence files (FFmpeg, x264 and x265 do not), so the manifest names them all.
{
    echo "Third-party components bundled with the Windows build of Integra OBC, from MSYS2 UCRT64."
    echo "Sources of each package: https://packages.msys2.org (search by name; the page links its source package)."
    echo
    for pkg in $pkgs; do
        pacman -Qi "$pkg" | awk -F' *: ' -v p="$pkg" '
            $1 == "Version" { v = $2 } $1 == "Licenses" { l = $2 } $1 == "URL" { u = $2 }
            END { sub(/^mingw-w64-ucrt-x86_64-/, "", p); print p " " v "\n  license: " l "\n  home:    " u }'
    done
} > "$OUT/share/licenses/THIRD-PARTY.txt"
for pkg in $pkgs; do
    n=${pkg#mingw-w64-ucrt-x86_64-}
    [ -d "/ucrt64/share/licenses/$n" ] && cp -r "/ucrt64/share/licenses/$n" "$OUT/share/licenses/"
done
echo "payload: $(find "$OUT" -type f | wc -l) files, $(du -sh "$OUT" | cut -f1)"
