#!/usr/bin/env bash
# tools/manual/build-pdf.sh [<out-dir>]: the PDF user manual of Integra OBC,
# <out-dir>/integra-obc-manual-<version>.pdf (default <out-dir>: build/manual), from the
# chapters of docs/manual/chapters.txt: title page, contents, numbered chapters, pictures.
#
# Needs pandoc and XeLaTeX (TeX Live: xelatex with the fontspec, unicode-math, geometry and
# hyperref packages) and the DejaVu or Noto fonts (fontconfig's fc-list finds them). Made at release time and attached to the GitHub
# release; give it to the packages with -DOBC_MANUAL_PDF=<file> (cmake/Manual.cmake).
set -euo pipefail

here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
src=$root/docs/manual
out=${1:-$root/build/manual}
version=$(sed -n 's/^ *VERSION \([0-9][0-9.]*\)$/\1/p' "$root/CMakeLists.txt" | head -1)
[ -n "$version" ] || { echo "build-pdf: no version in CMakeLists.txt" >&2; exit 1; }
for tool in pandoc xelatex; do
    command -v "$tool" >/dev/null || { echo "build-pdf: $tool is missing" >&2; exit 1; }
done

# The first of these families that fontconfig knows (DejaVu or Noto: on every Linux desktop).
pick_font() {
    local f
    for f in "$@"; do
        if fc-list ":family=$f" family | grep -q .; then echo "$f"; return; fi
    done
    echo "build-pdf: none of these fonts is installed: $*" >&2
    exit 1
}
mainfont=$(pick_font "DejaVu Sans" "Noto Sans")
monofont=$(pick_font "DejaVu Sans Mono" "Liberation Mono" "Noto Sans Mono")

chapters=()
while read -r c; do
    chapters+=("$src/$c")
done < <(grep -vE '^[[:space:]]*(#|$)' "$src/chapters.txt")

mkdir -p "$out"
pdf=$out/integra-obc-manual-$version.pdf
pandoc "${chapters[@]}" \
    --from=markdown \
    --metadata-file="$src/metadata.yaml" \
    -M date="Version $version, $(date +%Y-%m-%d)" \
    -M version="$version" \
    -V mainfont="$mainfont" -V sansfont="$mainfont" -V monofont="$monofont" \
    --lua-filter="$here/manual.lua" -M manual-dir="$src" -M manual-mode=pdf \
    --resource-path="$src" \
    --pdf-engine=xelatex \
    --toc --number-sections --top-level-division=chapter \
    -o "$pdf"
echo "$pdf"
