#!/bin/bash
# SV§7 / SA15: the Scene Editor view measurements, in process (the baseline,
# bench/view-inproc.json) and over the view channel (bench/view-split-*.json),
# for NB-1, NB-2, NB-3 at the dock size 1920x1080 and full screen 2560x1440.
#
#   bench/view-latency.sh <build dir> [--display] [--seconds 60] [--modes "inproc split"]
#                         [--transports "auto"] [--out <dir>]
#
# By default every run happens inside a private virtual KWin (2600 x 1500,
# 60 Hz; tests/run-in-virtual-kwin.sh) so nothing touches the real monitors;
# --display runs on the current session instead (the reference machine's
# 59.95 Hz monitors: the SA15 numbers). NB-2 / NB-3 are generated once with
# obcnativegen into $OBC_BENCH_SCENES (default <build dir>/bench-scenes).
set -euo pipefail
BUILD=$(realpath "$1"); shift
SRC=$(cd "$(dirname "$0")/.." && pwd)
DISPLAY_RUN=0; SECONDS_=60; MODES="inproc split"; TRANSPORTS="auto"; OUT="$SRC/bench"
while [ $# -gt 0 ]; do
    case "$1" in
        --display) DISPLAY_RUN=1 ;;
        --seconds) SECONDS_=$2; shift ;;
        --modes) MODES=$2; shift ;;
        --transports) TRANSPORTS=$2; shift ;;
        --out) OUT=$2; shift ;;
        *) echo "unknown option $1" >&2; exit 2 ;;
    esac
    shift
done
TOOL="$BUILD/tools/obcviewbench/obc-view-latency"
SCENES="${OBC_BENCH_SCENES:-$BUILD/bench-scenes}"
mkdir -p "$SCENES"
for nb in nb2 nb3; do
    [ -f "$SCENES/$nb.vdb" ] || "$BUILD/tools/obcnativegen/obcnativegen" "$nb" "$SCENES"
done
declare -A SCENE=([NB-1]="$SRC/specs/native/vectors/blobs/parts_v4.vdb" [NB-2]="$SCENES/nb2.vdb" [NB-3]="$SCENES/nb3.vdb")
declare -A ASSETS=([NB-1]="$SRC/specs/native/vectors/blobs" [NB-2]="$SCENES/nb2" [NB-3]="$SCENES/nb3")
run() {
    if [ "$DISPLAY_RUN" = 1 ]; then
        OBC_PLUGIN_PATH="$BUILD/plugins" "$@"
    else
        OBC_KWIN_WIDTH=2600 OBC_KWIN_HEIGHT=1500 OBC_PLUGIN_PATH="$BUILD/plugins" "$SRC/tests/run-in-virtual-kwin.sh" "$@"
    fi
}
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT
for mode in $MODES; do
    for nb in NB-1 NB-2 NB-3; do
        for size in 1920x1080 2560x1440; do
            for t in $TRANSPORTS; do
                [ "$mode" = inproc ] && [ "$t" != "${TRANSPORTS%% *}" ] && continue
                f="$TMP/$mode-$nb-$size-$t.json"
                extra=()
                [ "$mode" = split ] && [ -f "$OUT/view-inproc.json" ] && extra=(--baseline "$OUT/view-inproc.json")
                echo "== $mode $nb $size ${t}" >&2
                run "$TOOL" --mode "$mode" --scene "${SCENE[$nb]}" --assets "${ASSETS[$nb]}" --size "$size" --seconds "$SECONDS_" \
                    --transport "$t" --renderer "$BUILD/obc-renderer" --out "$f" "${extra[@]}" >/dev/null 2>"$TMP/log" || { tail -20 "$TMP/log" >&2; continue; }
                python3 - "$f" "$nb" "$size" "$t" <<'PY'
import json, sys
d = json.load(open(sys.argv[1])); d["bench"] = sys.argv[2]; d["transportAsked"] = sys.argv[4]
json.dump(d, open(sys.argv[1], "w"), indent=1)
PY
            done
        done
    done
    # One file per mode, runs keyed "<scene> <size>[ <transport>]" (the in-process key is what --baseline looks up).
    python3 - "$TMP" "$mode" "$OUT" "$DISPLAY_RUN" <<'PY'
import json, sys, glob, os, datetime
tmp, mode, out, display = sys.argv[1:5]
runs = {}
for f in sorted(glob.glob(os.path.join(tmp, mode + "-*.json"))):
    d = json.load(open(f))
    key = d["scene"] + " " + d["size"] + ("" if mode == "inproc" else " " + d.get("transport", ""))
    runs[key] = d
runs["_note"] = {"recorded": datetime.datetime.now().isoformat(timespec="seconds"),
                 "where": "current display" if display == "1" else "private virtual KWin (60 Hz, no real monitor)",
                 "by": "bench/view-latency.sh (tools/obcviewbench, SV§7)"}
name = "view-inproc.json" if mode == "inproc" else "view-split-%s.json" % ("display" if display == "1" else "virtual")
json.dump(runs, open(os.path.join(out, name), "w"), indent=1, sort_keys=True)
print("wrote", os.path.join(out, name))
PY
done
