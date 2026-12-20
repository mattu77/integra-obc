#!/usr/bin/env bash
# tools/manual/shots.sh [<build-dir>]: makes the pictures of the user manual again
# (docs/manual/images/*.png) from a build tree (default: build/).
#
# Everything runs offscreen (QT_QPA_PLATFORM=offscreen), with private XDG folders in a
# temporary directory, one window size and one font: a new OBC Database with the demo
# content only (obc-db init --demo) on private ports of 127.0.0.1, and OBC Editor with a
# renderer of its own (--engine spawn) that opens /Demo/simple_vs and saves its window, top
# bar, menus and docks (--doc-shots, src/app/MainWindowDocShots.cpp), then a renderer of its
# own that saves its console window (obc-renderer --doc-shots); the database's tray saves
# its menu, icons and dialogs (obc-db-tray --doc-shots), and the database's web interface
# is rendered page by page by Qt WebEngine (tools/manual/web-shots.py, PyQt6; without it
# those pictures are kept as they are). OBC Control saves its window, menus, Action editor
# pages and dialogs with a neutral sample project and a renderer stand-in of its own
# (obc-control --doc-shots), and its web panel is rendered by Qt WebEngine
# (tools/manual/control-web-shots.py). No desktop capture, no other software. Nothing
# outside the temporary directory and docs/manual/images is touched.
#
#   OBC_SHOTS_PORT  the database's first port (default 47396; it uses this one and the next
#                   two, the web interface on +2; the renderer of the console pictures the
#                   three ports from +10; OBC Control's renderer stand-in +20, its REST API
#                   and web panel +21)
#   OBC_SHOTS_ONLY  a comma list of editor, renderer, database, control: only these
#                   pictures (default all)
#   OBC_SHOTS_KEEP  1: keep the temporary directory (its logs)
set -euo pipefail

here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
build=$(cd "${1:-$root/build}" && pwd)
images=$root/docs/manual/images
editor=$build/obc-editor
db=$build/src/db/obc-db
for f in "$editor" "$db" "$build/obc-renderer" "$build/src/db/obc-db-tray" "$build/obc-control"; do
    [ -x "$f" ] || { echo "shots: $f is missing (build the tree first)" >&2; exit 1; }
done

work=$(mktemp -d "${TMPDIR:-/tmp}/obc-shots.XXXXXX")
dbpid=
cleanup() {
    if [ -n "$dbpid" ]; then kill "$dbpid" 2>/dev/null || true; wait "$dbpid" 2>/dev/null || true; fi
    if [ "${OBC_SHOTS_KEEP:-0}" = 1 ]; then echo "shots: kept $work"; else rm -rf "$work"; fi
}
trap cleanup EXIT

export XDG_CONFIG_HOME=$work/config XDG_DATA_HOME=$work/data XDG_STATE_HOME=$work/state
export XDG_CACHE_HOME=$work/cache XDG_RUNTIME_DIR=$work/run
mkdir -p "$XDG_CONFIG_HOME/Integra" "$XDG_DATA_HOME" "$XDG_STATE_HOME" "$XDG_CACHE_HOME" "$XDG_RUNTIME_DIR"
chmod 700 "$XDG_RUNTIME_DIR"
export QT_QPA_PLATFORM=offscreen QT_SCALE_FACTOR=1 OBC_NO_UPDATE_CHECK=1 LC_ALL=C.UTF-8

naming=${OBC_SHOTS_PORT:-47396}
server=$((naming + 1))
http=$((naming + 2))
password=docshots-$$-$RANDOM
only=",${OBC_SHOTS_ONLY:-editor,renderer,database,control},"
want() { case "$only" in *",$1,"*) return 0 ;; esac; return 1; }

# The database: the demo content only.
OBC_DB_ADMIN_PASSWORD=$password "$db" init --demo --data-dir "$work/db" >"$work/db-init.log" 2>&1 \
    || { cat "$work/db-init.log" >&2; exit 1; }
"$db" serve --foreground --data-dir "$work/db" --listen 127.0.0.1 \
    --naming-port "$naming" --server-port "$server" --http-port "$http" --http-listen 127.0.0.1 >"$work/db.log" 2>&1 &
dbpid=$!
for _ in $(seq 1 100); do
    if (exec 3<>"/dev/tcp/127.0.0.1/$naming") 2>/dev/null; then break; fi
    kill -0 "$dbpid" 2>/dev/null || { cat "$work/db.log" >&2; exit 1; }
    sleep 0.1
done

out=$work/shots
mkdir -p "$out"
if want editor; then
    # The editor logs in to it (the password from the environment, never stored).
    cat >"$XDG_CONFIG_HOME/Integra/OBC Editor.conf" <<EOF
[assetServer]
namingHost=127.0.0.1
namingPort=$naming
serverName=VizDbServer
user=Admin
EOF
    # Sample files for the Import window and Font Management: an image, an OBJ and a font.
    samples=$work/files/Samples
    mkdir -p "$samples"
    cp "$images/editor-dock-scene-overview.png" "$samples/sample_image.png" 2>/dev/null || true
    printf 'v 0 0 0\nv 100 0 0\nv 0 100 0\nf 1 2 3\n' >"$samples/triangle.obj"
    font=$(fc-match -f '%{file}' 'DejaVu Sans' 2>/dev/null || true)
    case "$font" in *.ttf|*.TTF) cp "$font" "$samples/" ;; esac
    export OBC_DOC_SHOTS_FILES=$samples
    OBC_GH_PASSWORD=$password timeout 420 "$editor" --engine spawn --reset-layout \
        --gh-folder /Demo --open-scene /Demo/simple_vs --doc-shots "$out" --screenshot-delay 3000 --quit-after 500 \
        >"$work/editor.log" 2>&1 || true
    if [ ! -s "$out/editor-main-window.png" ] || [ ! -s "$out/editor-dock-stage.png" ]; then
        echo "shots: the editor did not save its pictures; its output:" >&2
        tail -40 "$work/editor.log" >&2
        exit 1
    fi
fi

# OBC Renderer's console window (--doc-shots, src/renderer/RendererDocShots.cpp): a renderer
# of its own in edit mode, offline, without outputs, on private ports next to the database's
# (the MUX, preview, GFX and feedback ports closed), its window grabbed by Qt offscreen.
if want renderer; then
    rport=$((naming + 10))
    timeout 120 "$build/obc-renderer" --mode edit --offline --no-outputs --no-console-stdin \
        --port "$rport" --gui-port $((rport + 1)) --gui-binary-port $((rport + 2)) --no-mux --feedback-port none \
        --set view.enabled=false --set log.file=off --set log.stats=1 --set "console.font=DejaVu Sans Mono,10" \
        --doc-shots "$out" >"$work/renderer.log" 2>&1 || true
    if [ ! -s "$out/renderer-console.png" ]; then
        echo "shots: the renderer did not save its pictures; its output:" >&2
        tail -40 "$work/renderer.log" >&2
        exit 1
    fi
fi

# OBC Database: the tray's menu, icons and dialogs (obc-db-tray --doc-shots,
# src/db/tray/TrayDocShots.cpp), then the web interface on this database with a little
# sample content (a group, two users without passwords, a restore point; keywords, a project
# and a file in the trash come from web-shots.py). The data folder, the host name and the
# private ports are shown as on a default installation.
if want database; then
    OBC_DB_DATA=$work/db timeout 60 "$build/src/db/obc-db-tray" --doc-shots "$out" >"$work/tray.log" 2>&1 || true
    if [ ! -s "$out/database-tray-menu.png" ]; then
        echo "shots: the tray did not save its pictures; its output:" >&2
        tail -40 "$work/tray.log" >&2
        exit 1
    fi
    if python3 -c 'import PyQt6.QtWebEngineWidgets' 2>/dev/null; then
        {
            "$db" group add Graphics --rights 0x0133 --data-dir "$work/db"
            "$db" user add operator --group Graphics --full-name "Graphics Operator" --no-password --data-dir "$work/db"
            "$db" user add designer --group Graphics --full-name "Scene Designer" --no-password --data-dir "$work/db"
            "$db" backup --data-dir "$work/db"
        } >"$work/db-sample.log" 2>&1 || { cat "$work/db-sample.log" >&2; exit 1; }
        host=$(hostname 2>/dev/null || true)
        replace=(--replace "$work/db=~/.local/share/obc-db" --replace "$naming=19396" --replace "$server=19397" --replace "$http=19399")
        if [ "${#host}" -ge 3 ]; then replace+=(--replace "$host=db-host"); fi
        timeout 300 python3 -I "$here/web-shots.py" --obc-db "$db" --data-dir "$work/db" --url "http://127.0.0.1:$http" \
            --out "$out" "${replace[@]}" >"$work/web.log" 2>&1 || { tail -40 "$work/web.log" >&2; exit 1; }
    else
        echo "shots: no PyQt6 WebEngine (python3-pyqt6-webengine): the web interface pictures are kept" >&2
    fi
fi

# OBC Control (obc-control --doc-shots, src/controlapp/ControlDocShots.cpp): a neutral sample
# project in memory, its renderers a stand-in of the program itself on a private port, its
# REST API and web panel on the next one (the status bar shows the default 9200). With
# PyQt6 WebEngine the web panel keeps running after the pictures until
# tools/manual/control-web-shots.py has rendered its page.
if want control; then
    cport=$((naming + 20))
    webdone=
    if python3 -c 'import PyQt6.QtWebEngineWidgets' 2>/dev/null; then
        webdone=$work/control-web.done
    else
        echo "shots: no PyQt6 WebEngine (python3-pyqt6-webengine): the web panel picture is kept" >&2
    fi
    env -u OBC_GH_PASSWORD OBC_DOC_SHOTS_RENDERER_PORT="$cport" OBC_DOC_SHOTS_WEB_PORT=$((cport + 1)) \
        OBC_DOC_SHOTS_WEB_DONE="$webdone" timeout 400 "$build/obc-control" --doc-shots "$out" >"$work/control.log" 2>&1 &
    cpid=$!
    if [ -n "$webdone" ]; then
        for _ in $(seq 1 1500); do
            [ -s "$out/control-web.ready" ] && break
            kill -0 "$cpid" 2>/dev/null || break
            sleep 0.2
        done
        if [ -s "$out/control-web.ready" ]; then
            timeout 120 python3 -I "$here/control-web-shots.py" --url "$(head -n 1 "$out/control-web.ready")" --out "$out" \
                --done "$webdone" >"$work/control-web.log" 2>&1 || tail -20 "$work/control-web.log" >&2
        fi
        touch "$webdone"
    fi
    wait "$cpid" || true
    rm -f "$out/control-web.ready"
    if [ ! -s "$out/control-window.png" ] || [ ! -s "$out/control-renderers.png" ]; then
        echo "shots: OBC Control did not save its pictures; its output:" >&2
        tail -40 "$work/control.log" >&2
        exit 1
    fi
fi

mkdir -p "$images"
n=0
made=()
for f in "$out"/*.png; do
    cp "$f" "$images/"
    made+=("$images/$(basename "$f")")
    n=$((n + 1))
done
if command -v optipng >/dev/null && [ "$n" -gt 0 ]; then
    optipng -quiet -o2 "${made[@]}" || true
fi
echo "shots: $n pictures in $images"
