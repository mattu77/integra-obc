#!/usr/bin/env bash
# packaging/build-arch.sh <git-ref> <out-dir>: builds the Arch packages (.pkg.tar.zst) of
# packaging/arch/PKGBUILD in an Arch Linux container. The PKGBUILD fetches the release tag from
# GitHub; here its source is this repository at <git-ref>, so a ref can be built before it is
# tagged and pushed.
set -euo pipefail
ref=$1; out=$2
root=$(git -C "$(dirname "$0")/.." rev-parse --show-toplevel)
commit=$(git -C "$root" rev-parse "$ref^{commit}")
mkdir -p "$out"; out=$(cd "$out" && pwd)
work=$(mktemp -d "${TMPDIR:-$HOME/.cache}/obc-arch.XXXXXX")
trap 'podman unshare rm -rf "$work"' EXIT
git -C "$root" show "$commit:packaging/arch/PKGBUILD" \
    | sed "s|\"\$pkgbase::git+\$url.git#tag=v\$pkgver\"|\"\$pkgbase::git+file:///repo#commit=$commit\"|" > "$work/PKGBUILD"
grep -q "file:///repo#commit=$commit" "$work/PKGBUILD" || { echo "PKGBUILD source line not found"; exit 1; }
# OBC_MANUAL_PDF=<file>: the PDF manual goes into the package (as in the .rpm and .deb).
pdf=
if [ -n "${OBC_MANUAL_PDF:-}" ]; then
    cp "$OBC_MANUAL_PDF" "$work/integra-obc-manual.pdf"
    pdf=/pkg/integra-obc-manual.pdf
fi
podman run --rm --network=host --security-opt label=disable -v "$root:/repo:ro" -v "$work:/pkg" -v "$out:/out" \
    docker.io/library/archlinux:latest bash -ec "
pacman -Syu --noconfirm --needed base-devel git >/dev/null
useradd -m builder
echo 'builder ALL=(ALL) NOPASSWD: ALL' > /etc/sudoers.d/builder
git config --system --add safe.directory '*'
chown -R builder /pkg
cd /pkg
sudo -u builder env CMAKE_BUILD_PARALLEL_LEVEL=${JOBS:-12} OBC_MANUAL_PDF=$pdf PKGDEST=/pkg makepkg -s --noconfirm
cp /pkg/*.pkg.tar.zst /out/"
