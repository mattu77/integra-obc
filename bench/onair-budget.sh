#!/bin/bash
# SA23 (specs/native/split/README.md): the program budget with an editor on air —
# 1080p60, internal clock, NS-1 playing on MAIN_LAYER, one obc-editor connected
# and on air (its views throttled per SV§2.4, the On Air panel polling, the
# program monitor on EDITOR*1), for --seconds (default 600 = O§5 A7's 10 min).
# It runs tst_onair_split::programBudgetWithEditor of <build>, which spawns its own
# renderer and editor on free ports (offscreen, or the private virtual KWin with
# --virtual). Never touches 6999/6100 of a running engine.
#
#   bench/onair-budget.sh <build-dir> [--seconds N] [--virtual]
set -euo pipefail
build=${1:?usage: onair-budget.sh <build-dir> [--seconds N] [--virtual]}
shift
seconds=600
virtual=0
while [ $# -gt 0 ]; do
    case "$1" in
    --seconds) seconds=$2; shift 2 ;;
    --virtual) virtual=1; shift ;;
    *) echo "unknown option $1" >&2; exit 2 ;;
    esac
done
here=$(cd "$(dirname "$0")/.." && pwd)
test="$build/tests/tst_onair_split"
export OBC_PLUGIN_PATH="$build/plugins" OBC_SA23_SECONDS="$seconds" QTEST_FUNCTION_TIMEOUT=$(( (seconds + 300) * 1000 ))
if [ "$virtual" = 1 ]; then
    exec "$here/tests/run-in-virtual-kwin.sh" "$test" programBudgetWithEditor
fi
QT_QPA_PLATFORM=offscreen exec "$test" programBudgetWithEditor
