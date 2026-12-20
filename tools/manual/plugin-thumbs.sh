#!/usr/bin/env bash
# tools/manual/plugin-thumbs.sh [<build-dir>]: the geometry plugin pictures of the plugin
# reference (docs/manual/images/plugins-geometry-<category>.png) from a build tree (default:
# build-own/): every geometry plugin with its default parameters, rendered offscreen by
# `obcrender doc-thumbs` (tools/obcrender/DocThumbs.cpp), in a grid per category. Private
# XDG folders in a temporary directory; nothing else is touched. Then run
# tools/manual/plugin-reference.py, which puts the pictures into the chapter.
set -euo pipefail

here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
build=$(cd "${1:-$root/build-own}" && pwd)
obcrender=$build/tools/obcrender/obcrender
[ -x "$obcrender" ] || { echo "plugin-thumbs: $obcrender is missing (build the tree first)" >&2; exit 1; }

work=$(mktemp -d "${TMPDIR:-/tmp}/obc-thumbs.XXXXXX")
trap 'rm -rf "$work"' EXIT
export XDG_CONFIG_HOME=$work/config XDG_DATA_HOME=$work/data XDG_STATE_HOME=$work/state XDG_CACHE_HOME=$work/cache
export QT_QPA_PLATFORM=offscreen QT_SCALE_FACTOR=1 LC_ALL=C.UTF-8
"$obcrender" --plugin-path "$build/plugins" doc-thumbs "$work/out" 130 >/dev/null 2>"$work/log" || { cat "$work/log" >&2; exit 1; }
grep -v "drew nothing" "$work/log" >&2 || true
images=$root/docs/manual/images
rm -f "$images"/plugins-geometry-*.png
cp "$work"/out/plugins-geometry-*.png "$images/"
if command -v optipng >/dev/null; then
    optipng -quiet -o2 "$images"/plugins-geometry-*.png || true
fi
ls "$images"/plugins-geometry-*.png
