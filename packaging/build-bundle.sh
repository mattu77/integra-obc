#!/usr/bin/env bash
# packaging/build-bundle.sh <git-ref> <out-dir>: builds the packages that carry their own Qt, from
# `git archive` in an Ubuntu 24.04 container (its Qt 6.4 is older than OBC needs):
#   IntegraOBC-<version>-x86_64.AppImage         runs on Ubuntu 24.04 (glibc 2.39) and anything newer
#   integra-obc_<version>-1ubuntu24.04_amd64.deb the same files under /opt/integra-obc, with the menu
#                                                entries, the programs in /usr/bin and the renderer's unit
#
# Bundled: Qt (the official binaries, fetched with aqtinstall), FFmpeg and what they need. Left to the
# host: glibc, libstdc++, OpenGL / Vulkan / DRM, X11 and Wayland client libraries, fontconfig, freetype,
# harfbuzz (OBC Renderer links libharfbuzz.so.0 for the shaping of V4 text; it stays the host's because the
# host's freetype may be built against the host's harfbuzz, and a second, older copy in the process breaks
# that pair — the AppImage project's exclude list keeps it out for the same reason. The .deb names the
# package that owns it among its Depends; an AppImage host needs libharfbuzz.so.0, which every desktop has).
# Fetched from the network besides the distribution's packages: aqtinstall (PyPI), Qt (download.qt.io),
# the AppImage type-2 runtime (github.com/AppImage/type2-runtime); their checksums go to <out>/bundle-inputs.txt.
#
# One image holds the five programs. It starts OBC Editor; another program is named first:
#     IntegraOBC.AppImage                      the editor
#     IntegraOBC.AppImage obc-renderer [...]   also obc-db, obc-db-tray, obc-control, obc-editor
# or through a symbolic link of that name to the image.
set -euo pipefail
ref=$1; out=$2
# OBC_SRC_REPO: another repository to take <git-ref> from (default: the one this script is in).
root=${OBC_SRC_REPO:-$(git -C "$(dirname "$0")/.." rev-parse --show-toplevel)}
mkdir -p "$out"; out=$(cd "$out" && pwd)
work=$(mktemp -d "${TMPDIR:-$HOME/.cache}/obc-bundle.XXXXXX")
trap 'podman unshare rm -rf "$work"' EXIT
git -C "$root" archive --format=tar "$ref" | tar -xf - -C "$work"
QT=${OBC_APPIMAGE_QT:-6.10.1}
# The HTML user manual is built (pandoc); OBC_MANUAL_PDF=<file> (tools/manual/build-pdf.sh) adds the PDF.
PDFARG=
if [ -n "${OBC_MANUAL_PDF:-}" ]; then
    cp "$OBC_MANUAL_PDF" "$work/integra-obc-manual.pdf"; PDFARG=-DOBC_MANUAL_PDF=/src/integra-obc-manual.pdf
fi
# OBC_QT_MIRROR: a Qt mirror to fetch from instead of download.qt.io's redirect (e.g.
# https://qt.mirror.constant.com/ when the mirror chosen for this network serves a broken archive;
# aqtinstall still checks every archive against download.qt.io's checksums).
QT_MIRROR=${OBC_QT_MIRROR:-}

cat > "$work/bundle-inner.sh" <<'INNER'
set -euo pipefail
export DEBIAN_FRONTEND=noninteractive
apt-get update -qq
apt-get install -y -qq --no-install-recommends g++ cmake ninja-build git file ca-certificates curl pkgconf patchelf squashfs-tools \
    python3 python3-venv gcc-mingw-w64-x86-64 zlib1g-dev libfreetype-dev libfontconfig-dev libharfbuzz-dev libvulkan-dev libgl-dev libegl-dev \
    libxkbcommon-dev libxkbcommon-x11-0 libxcb1-dev libxcb-cursor0 libxcb-icccm4 libxcb-image0 libxcb-keysyms1 libxcb-randr0 \
    libxcb-render-util0 libxcb-shape0 libxcb-xinerama0 libxcb-xkb1 libxcb-xfixes0 libxcb-sync1 libxcb-shm0 libxcb-glx0 libx11-xcb1 \
    libdbus-1-3 libcups2 \
    libavcodec-dev libavformat-dev libavutil-dev libswscale-dev libswresample-dev libavdevice-dev \
    libwayland-dev libwayland-bin libdrm-dev libgbm-dev pandoc >/dev/null

python3 -m venv /opt/aqt && /opt/aqt/bin/pip -q install aqtinstall
/opt/aqt/bin/aqt install-qt linux desktop "$QT" linux_gcc_64 -m qtshadertools -O /opt/qt ${QT_MIRROR:+-b "$QT_MIRROR"} >/dev/null
QTDIR=/opt/qt/$QT/gcc_64
test -x "$QTDIR/bin/qmake"

cd /src
cmake -S . -B /b -G Ninja -DCMAKE_BUILD_TYPE=Release -DOBC_BUILD_TESTS=OFF -DCMAKE_INSTALL_PREFIX=/usr -DCMAKE_PREFIX_PATH="$QTDIR" -DOBC_BUILD_MANUAL=ON $PDFARG >/b.cfg 2>&1 || { tail -30 /b.cfg; exit 1; }
cmake --build /b -j"$JOBS" >/b.log 2>&1 || { grep -iE -A8 'error|FAILED' /b.log | head -60; exit 1; }
version=$(sed -n 's/^CMAKE_PROJECT_VERSION:STATIC=//p' /b/CMakeCache.txt)

A=/AppDir
for c in obc-renderer obc-editor obc-db obc-control plugins; do
    DESTDIR=$A cmake --install /b --component "$c" --strip >/dev/null
done

# Qt's plugins the programs load at run time.
mkdir -p "$A/usr/plugins" "$A/usr/lib"
for d in platforms xcbglintegrations wayland-shell-integration wayland-graphics-integration-client wayland-decoration-client \
         platforminputcontexts imageformats iconengines tls networkinformation egldeviceintegrations; do
    if [ -d "$QTDIR/plugins/$d" ]; then cp -a "$QTDIR/plugins/$d" "$A/usr/plugins/"; fi
done
# OBC Database keeps its data in SQLite (the other SQL drivers need client libraries nobody has).
mkdir -p "$A/usr/plugins/sqldrivers" && cp "$QTDIR/plugins/sqldrivers/libqsqlite.so" "$A/usr/plugins/sqldrivers/"
rm -f "$A"/usr/plugins/*/*.debug
printf '[Paths]\nPrefix = ..\nPlugins = plugins\n' > "$A/usr/bin/qt.conf"

# Libraries left to the host (the AppImage project's exclude list, shortened to what appears here).
host='^(ld-linux|libc|libm|libdl|libpthread|librt|libutil|libresolv|libnss_[a-z]+|libanl|libBrokenLocale|libstdc\+\+|libgcc_s|libGL|libEGL|libGLX|libGLdispatch|libOpenGL|libGLESv2|libvulkan|libdrm|libgbm|libX11|libX11-xcb|libxcb|libxcb-dri[23]|libXext|libXau|libXdmcp|libwayland-(client|cursor|egl|server)|libfontconfig|libfreetype|libharfbuzz|libexpat|libz|libuuid|libasound|libpipewire-[0-9.]+|libcom_err|libgpg-error|libp11-kit|libICE|libSM|libgmp)\.so'
bundle() { # copies the non-host libraries of the ELF files given, until nothing new comes
    local queue=("$@") f lib name
    while [ ${#queue[@]} -gt 0 ]; do
        f=${queue[0]}; queue=("${queue[@]:1}")
        while read -r lib; do
            name=$(basename "$lib")
            if [[ $name =~ $host ]]; then echo "$name" >> /host-libs.txt; continue; fi
            if [ -e "$A/usr/lib/$name" ]; then continue; fi
            cp -L "$lib" "$A/usr/lib/$name"
            queue+=("$A/usr/lib/$name")
        done < <(LD_LIBRARY_PATH="$QTDIR/lib" ldd "$f" 2>/dev/null | awk '$3 ~ /^\// { print $3 }')
    done
}
mapfile -t elfs < <(find "$A/usr/bin" "$A/usr/libexec" "$A/usr/plugins" "$A/usr/lib/obc" -type f \( -perm -u+x -o -name '*.so' \) -exec sh -c 'file -b "$1" | grep -q "^ELF" && echo "$1"' _ {} \;)
bundle "${elfs[@]}"
strip --strip-unneeded "$A"/usr/lib/*.so* 2>/dev/null || true

# Everything finds the bundled libraries by its own location (no LD_LIBRARY_PATH: it would leak into
# the programs OBC starts, such as Wine).
for f in "$A"/usr/bin/obc-*; do patchelf --set-rpath '$ORIGIN/../lib' "$f"; done
find "$A/usr/libexec" -type f -exec sh -c 'file -b "$1" | grep -q "^ELF" && patchelf --set-rpath "\$ORIGIN/../lib:\$ORIGIN/../../lib" "$1"' _ {} \;
for f in "$A"/usr/lib/*.so*; do patchelf --set-rpath '$ORIGIN' "$f"; done
for f in "$A"/usr/plugins/*/*.so; do patchelf --set-rpath '$ORIGIN/../../lib' "$f"; done

# --- the .deb: the bundle under /opt/integra-obc -------------------------------------------------
D=/deb
mkdir -p "$D/opt/integra-obc" "$D/usr/bin" "$D/DEBIAN"
cp -a "$A/usr/bin" "$A/usr/lib" "$A/usr/plugins" "$D/opt/integra-obc/"
if [ -d "$A/usr/libexec" ]; then cp -a "$A/usr/libexec" "$D/opt/integra-obc/"; fi
cp -a "$A/usr/share" "$D/usr/share"
for p in obc-editor obc-renderer obc-db obc-db-tray obc-control; do ln -s "/opt/integra-obc/bin/$p" "$D/usr/bin/$p"; done
# The host libraries the bundle uses, as the packages that own them here.
depends=$(sort -u /host-libs.txt | while read -r n; do dpkg -S "*/$n" 2>/dev/null | head -1 | cut -d: -f1; done | sort -u | paste -sd, | sed 's/,/, /g')
cat > "$D/DEBIAN/control" <<CONTROL
Package: integra-obc
Version: $version-1
Architecture: amd64
Maintainer: INTEGRA Mateusz Ryczko <noreply@integra.fun>
Installed-Size: $(du -sk "$D" | cut -f1)
Depends: $depends
Section: video
Priority: optional
Homepage: https://github.com/mattu77/integra-obc
Description: OBC Editor, OBC Renderer, OBC Database and OBC Control
 Scene editor, renderer and asset database for broadcast graphics.
 This package carries its own Qt and FFmpeg under /opt/integra-obc.
CONTROL
dpkg-deb --root-owner-group --build "$D" "/out/integra-obc_$version-1ubuntu24.04_amd64.deb" >/dev/null
echo "Depends: $depends" > /out/bundle-deb-depends.txt

# --- the AppImage ------------------------------------------------------------------------------
rm -rf "$A/usr/share/obc/systemd"
cat > "$A/AppRun" <<'RUN'
#!/bin/sh
# Starts one of the programs: by the name the image was called with, by the first argument, else the editor.
here=$(dirname "$(readlink -f "$0")")
prog=
case "$(basename "${ARGV0:-$0}")" in
    obc-editor|obc-renderer|obc-db|obc-db-tray|obc-control) prog=$(basename "${ARGV0:-$0}") ;;
esac
if [ -z "$prog" ]; then
    case "${1:-}" in
        obc-editor|obc-renderer|obc-db|obc-db-tray|obc-control) prog=$1; shift ;;
        *) prog=obc-editor ;;
    esac
fi
exec "$here/usr/bin/$prog" "$@"
RUN
chmod +x "$A/AppRun"
cp "$A/usr/share/applications/fun.integra.obc-editor.desktop" "$A/"
cp "$A/usr/share/icons/hicolor/scalable/apps/fun.integra.obc-editor.svg" "$A/"
ln -s fun.integra.obc-editor.svg "$A/.DirIcon"

curl -fsSL -o /runtime https://github.com/AppImage/type2-runtime/releases/download/continuous/runtime-x86_64
mksquashfs "$A" /obc.squashfs -root-owned -noappend -comp zstd -Xcompression-level 19 -quiet >/dev/null
name=IntegraOBC-$version-x86_64.AppImage
cat /runtime /obc.squashfs > "/out/$name"
chmod +x "/out/$name"
{
    echo "Qt $QT (aqtinstall $(/opt/aqt/bin/pip show aqtinstall | sed -n 's/^Version: //p'))"
    echo "runtime-x86_64 sha256 $(sha256sum /runtime | cut -d' ' -f1)"
    echo "bundled libraries: $(ls "$A/usr/lib" | grep -c '\.so')"
    du -sh "$A" | sed 's/\t.*/ AppDir/'
} > /out/bundle-inputs.txt
ls "$A/usr/lib" | grep '\.so' > /out/bundle-libs.txt
echo "built /out/$name and the .deb"
INNER

podman run --rm --network=host --security-opt label=disable -e QT="$QT" -e QT_MIRROR="$QT_MIRROR" -e JOBS="${JOBS:-12}" -e PDFARG="$PDFARG" \
    -v "$work:/src" -v "$out:/out" docker.io/library/ubuntu:24.04 bash /src/bundle-inner.sh
