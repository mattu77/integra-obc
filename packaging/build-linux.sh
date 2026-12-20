#!/usr/bin/env bash
# packaging/build-linux.sh fedora[NN]|ubuntu <git-ref> <out-dir>: builds the packages from `git archive` in a container.
# fedora alone is Fedora 44; fedora45 (and so on) picks that release.
# The HTML user manual is built (pandoc); OBC_MANUAL_PDF=<file> (tools/manual/build-pdf.sh)
# also puts the PDF manual into the packages.
set -euo pipefail
dist=$1; ref=$2; out=$3
root=$(git -C "$(dirname "$0")/.." rev-parse --show-toplevel)
mkdir -p "$out"; out=$(cd "$out" && pwd)
work=$(mktemp -d "${TMPDIR:-$HOME/.cache}/obc-pkg.XXXXXX")
trap 'podman unshare rm -rf "$work"' EXIT
git -C "$root" archive --format=tar "$ref" | tar -xf - -C "$work"
pdfarg=
if [ -n "${OBC_MANUAL_PDF:-}" ]; then
    cp "$OBC_MANUAL_PDF" "$work/integra-obc-manual.pdf"; pdfarg=-DOBC_MANUAL_PDF=/src/integra-obc-manual.pdf
fi
case $dist in
fedora|fedora[0-9][0-9])
    release=${dist#fedora}; release=${release:-44}
    image=registry.fedoraproject.org/fedora:$release; gen=RPM
    deps='dnf -y -q install gcc-c++ cmake ninja-build git rpm-build mingw64-gcc pkgconf-pkg-config zlib-devel freetype-devel fontconfig-devel harfbuzz-devel
          qt6-qtbase-devel qt6-qtbase-private-devel qt6-qtsvg-devel qt6-qtshadertools-devel
          vulkan-headers vulkan-loader-devel ffmpeg-free-devel libavcodec-free-devel libavformat-free-devel libswscale-free-devel libavutil-free-devel libswresample-free-devel libavdevice-free-devel
          wayland-devel libdrm-devel mesa-libgbm-devel pandoc' ;;
ubuntu)
    image=docker.io/library/ubuntu:26.04; gen=DEB
    deps='apt-get update -qq && apt-get install -y -qq --no-install-recommends g++ cmake ninja-build git dpkg-dev file ca-certificates gcc-mingw-w64-x86-64 pkgconf zlib1g-dev libfreetype-dev libfontconfig-dev libharfbuzz-dev
          qt6-base-dev qt6-base-private-dev qt6-svg-dev qt6-shadertools-dev libvulkan-dev
          libavcodec-dev libavformat-dev libavutil-dev libswscale-dev libswresample-dev libavdevice-dev
          libwayland-dev libwayland-bin libdrm-dev libgbm-dev pandoc' ;;
*) echo "fedora, fedoraNN or ubuntu"; exit 1 ;;
esac
deps=$(echo "$deps" | tr -s " \n" " ")
podman run --rm --network=host --security-opt label=disable -v "$work:/src" -v "$out:/out" "$image" bash -ec "
$deps
cd /src
cmake -S . -B /b -G Ninja -DCMAKE_BUILD_TYPE=Release -DOBC_BUILD_TESTS=OFF -DCMAKE_INSTALL_PREFIX=/usr -DCPACK_GENERATOR=$gen -DOBC_BUILD_MANUAL=ON $pdfarg
cmake --build /b -j\${JOBS:-${JOBS:-12}}
cd /b && cpack -G $gen
cp /b/*.$(echo $gen | tr A-Z a-z) /out/"
