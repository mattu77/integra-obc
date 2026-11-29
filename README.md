# Integra OBC

![OBC Editor with a demo scene](docs/images/obc-editor.png)

Integra OBC is an independent, interoperable implementation of the functions of Vizrt's Viz Artist, Viz Engine and
Viz Graphic Hub. It has three
parts: **OBC Editor**, **OBC Renderer** and **OBC Database**. The aim is to stay compatible with Viz and to recreate
most of the Viz Artist functionality.

> **Not production ready.** The project is roughly 25–30% complete. A lot of features are missing or do not work as
> intended.

Integra OBC is an independent project, not affiliated with or endorsed by Vizrt. Viz Artist, Viz Engine and Viz
Graphic Hub are products of Vizrt.

**OBC Editor** is a scene editor written from scratch in Qt 6 / C++20. It drives a running
engine over that engine's command link and embeds the engine's render view in a dockable
workspace. Linux is the first platform; the Windows port is in progress (see *Windows*
under Build), macOS comes later, and platform code is kept behind small helpers such as
`src/platform/<os>/`.

The editor has two backends (see *Backends: the original engine or the native OBC backend* below). The **native** backend interprets the
editor's commands in-process and draws with our own renderer, the **OBC Renderer**
(`src/render/`, `src/nativeview/`). The **engine** backend drives the original Vizrt Viz
Engine 5.3 (licensed separately, run under Wine on Linux); it is kept as the reference for
differential testing.

Integra OBC contains no licensing of any kind: no licence keys, dongles, activation,
CodeMeter, watermarks or feature gating.

## Provenance

Integra OBC is an independent implementation written for interoperability. This repository
contains no Vizrt code, binaries, icons, images, fonts or documentation text. All icons are
our own flat SVG drawings. Plugin icons may be fetched from the user's own running engine at
run time (binary port 6998); they are only kept in memory.

What the implementation is based on:
- the vendor's public documentation (the guides and command, script and plugin references);
- observation of a licensed copy at work on our own test scenes: the traffic of its command
  and asset-server protocols, the files it saves and the frames it renders;
- in a few places where behaviour needed for interoperability could not be observed, a
  static reading of the original programs limited to that information (names, command
  strings, format tokens, one outline rule of a geometry plugin). No code was copied.

The findings were written down as specifications, and the code was written from those
specifications. The specifications and the recorded test vectors are kept outside this
repository; paths that begin with `specs/` in this file and in source comments refer to
them, and the tests that replay recorded vectors are built only where they are present.

### Engine data

A scene saved by OBC starts from a template of an empty scene, and the plugin list comes from
a catalogue. This repository has OBC's own: templates built by `src/native/OwnTemplates.cpp`
from the fields OBC understands, a catalogue made from OBC's own plugin modules, and a
generated sky as the default environment. Small V3 and V4 scenes saved from OBC's own
templates (geometry, materials, text, alpha, key) were loaded in Viz Engine 5.3, read back
with the same values and saved again by it; rendering there and larger scenes are untested.

A build can use data recorded from a licensed engine instead (the `OBC_ENGINE_DATA` CMake
option, on when `resources/native/tpl_v4.vdb` exists). That data is not part of this
repository.

## Build

Requirements:
- CMake ≥ 3.24 and Ninja
- a C++20 compiler
- Qt ≥ 6.5 (developed against 6.11): Core, Network, Gui, Widgets, Svg, Test, plus GuiPrivate on Linux (used by ADS
  and by the OBC Renderer's QRhi) and **Qt Shader Tools** (`qsb`, for `qt_add_shaders`)
- for the OBC Renderer at run time: a Vulkan driver or OpenGL ≥ 3.3 (the tests skip without either)
- libxcb
- zlib (the asset-format library `obccodec`; zlib-ng's compat package works)
- optional: `x86_64-w64-mingw32-gcc`, to build `obchost.exe`

[Qt-Advanced-Docking-System](https://github.com/githubuser0xFFFF/Qt-Advanced-Docking-System)
(LGPL-2.1) is fetched by CMake FetchContent, pinned to `v5.1.1`. To build offline, set
`-DOBC_ADS_SOURCE_DIR=<checkout>`.

```sh
cmake -B build -G Ninja
cmake --build build
ctest --test-dir build --output-on-failure
```

Outputs in `build/`:

| File | What it is |
|---|---|
| `obc-editor` | the application |
| `obchost.exe` | Win32 window-host helper, run under Wine |
| `tools/obcctl/obcctl` | command-line client for the engine |
| `tools/obcgh/obcgh` | command-line client for the asset server |
| `tools/obccodec/obccodec` | asset-format tool: inspect, verify, extract and pack `.vdb` / `.via` files |
| `tools/obcrender/obcrender` | OBC Renderer front end: render a scene to PNG, compare frames, run the probe set |
| `tools/obcplugincheck/obc-plugin-check` | validates plugin bundles (exports, dependencies, manifest, descriptors) |
| `plugins/*.obcplugin` | the 32 plugin modules (geometry, container functions, shaders) as bundles |

### Windows (MSYS2 UCRT64, port in progress)

MinGW, not MSVC. In a UCRT64 shell with GCC, CMake, Ninja, Qt 6, FFmpeg, Vulkan headers
(`mingw-w64-ucrt-x86_64-ffmpeg` carries libavdevice too: the DirectShow capture devices of the Live
channel sources, `specs/render/live-sources.md`):

```sh
cmake -B build -G Ninja
cmake --build build -j8        # with -g the big test binaries need RAM; -j14 ran out on the 16-core VM
ctest --test-dir build --output-on-failure
```

The whole tree builds: libraries, `obc-editor`, `obc-renderer`, `obc-db`, `obc-db-tray`, the plugins as `.dll`
bundles, SDK, tools, tests. Not built there: `obc-view-latency`. The GPU tests need a desktop
session and the real platform, so run their programs directly with `QT_QPA_PLATFORM=windows` and
`OBC_TEST_RENDERER_PLATFORM=windows` (`ctest` forces `offscreen`, which has no GPU on Windows).

**OBC Database is complete on Windows.** `obc-db service install` from an elevated prompt registers the "OBC
Database" service (LocalService, automatic delayed start, firewall rule, data under `%ProgramData%\OBC\db`);
run `obc-db init --data-dir …` as the same user. Details: `specs/db/daemon.md` D§7.3. `obc-db-tray` works with the
service and as a parent of a child-process server (`specs/db/tray.md` T§8).

**The editor starts its renderer and shows its view.** The view channel is a named pipe with handles duplicated into
the peer process. Frames are shared GPU images (`win32-nt`, no copy), or shared memory (`shm`, one CPU copy per frame)
when the two programs are on different GPUs, and an encoded stream over TCP from a remote renderer. Not available yet:
the window embedding (`EngineHost::create` returns null) and NUMA placement. `obc-renderer --console-stdin` reads console
commands from its terminal or a pipe, and `obc-renderer --reload <pid>` does what SIGHUP does on Linux. The render thread runs under MMCSS (Pro Audio)
and sleeps on a high-resolution waitable timer, which Windows 10 has from version 1803.

The plugin fault guard works: a vectored exception handler quarantines a plugin that faults
(`src/pluginhost/FaultGuard.*`).

## License

Integra OBC is released under the **GNU General Public License, version 3** (GPL-3.0-only); see [LICENSE](LICENSE).
Copyright (C) 2026 INTEGRA Mateusz Ryczko. It has no warranty. Third-party components keep their own licences: Qt (LGPL-3.0),
Qt Advanced Docking System (LGPL-2.1) and, in the Windows installer, FFmpeg (GPL-3.0-or-later) and the other
libraries listed under `share/licenses` of the installation.

## Packages

`packaging/build-linux.sh` builds the `.rpm` (Fedora 44) or `.deb` (Ubuntu 26.04) from a git tag in a container. All
packages are 64-bit (x86-64). One package, `integra-obc`, holds OBC Editor, OBC Renderer, OBC Database and the
plugins; the plugin SDK is `integra-obc-sdk`, separate and optional. On Windows, `packaging/windows/make-payload.sh`
and `packaging/windows/obc.nsi` make `IntegraOBC-<version>-setup.exe`, which also creates the database and registers
the service.

The menus get **OBC Editor** and **OBC Database** (and OBC Renderer, for on-air machines). OBC Database starts the
tray; on a new machine it offers to create the database, and once the tray runs it opens the web interface.

## Run

You need a Viz Engine 5.3 that is already running and listens on 127.0.0.1:6999 (text) and
6998 (binary). On Linux it runs in a Wine prefix that uses the X11 driver.

```sh
./build/obc-editor                                   # connect, create editor + new scene
./build/obc-editor --load-scene 302429AC-F7C9-D145-B1FE3218BECFA514
./build/obc-editor --reset-layout                    # ignore saved dock layout
```

**Fresh engine.** Until the engine has an on-air RENDERER editor it refuses (queues)
`EDITOR CREATE SCENE`. When no RENDER editor has a window, OBC Editor creates the
RENDERER first and opens it `ONAIR` on a hidden 100×30 window. That window lives in a
separate persistent helper (`obchost.exe --persist`, one per Wine prefix, state in
`~/.cache/Integra/OBC Editor/hidden-R.txt`) that **keeps running after OBC Editor quits**,
so the renderer never loses its parent window; later sessions reuse it. If the engine
reports `MAIN*STARTUP_MODE` = `CONFIG` (it cannot host editors), the
Scene Editor shows a banner and OBC Editor does not retry. OBC Editor never sends
`MAIN EXIT` or `POOLS CLEANUP` (the link refuses them).

The workspace menu (top left) has:
- **Load Scene by UUID…** (Ctrl+Alt+L), a debugging shortcut (normally scenes are opened from the Asset View);
- **New Scene**;
- **Log Engine Commands**;
- **Save Workspace As… / Manage / Restore / Revert**;
- **Docks**, to show or hide each dock.

The dock layout and the named workspaces are saved with QSettings (organisation "Integra",
application "OBC Editor").

### Backends: the original engine or the native OBC backend

The editor talks to a **command backend** (`specs/native/backend.md`): either the original
engine (`viz`, alias `engine`; TCP 6999 as above) or the in-process **native backend**
(`native`), which interprets the same command language on its own scene runtime, saves and
loads through the editor's own asset-server session and draws the Scene Editor with the OBC
Renderer. The UI, the docks and every interaction are the same on both.

```sh
./build/obc-editor --backend native                  # no engine needed
./build/obc-editor --backend engine                  # the original engine on 127.0.0.1:6999
OBC_BACKEND=native ./build/obc-editor                # the environment overrides flag and setting
```

Selection order: `OBC_BACKEND`, then `--backend`, then the setting `backend/kind` (QSettings
"Integra" / "OBC Editor"), then automatic (since S2: the engine if it answers `MAIN VERSION`
within 1 s, else a spawned `obc-renderer`; see below). Switching needs a restart. The top bar shows the active backend.

**The split (milestone S1, `specs/native/split/`).** `obc-renderer` serves the editor's GUI
ports itself (6999 text, 6998 icons), so the editor drives it through the same `EngineBackend`
code path as the original engine; the differences are read from `MAIN*OBC_CAPABILITIES GET`
(an error from the original = the empty set), never from a version string.

```sh
./build/obc-renderer --mode edit                      # a renderer in edit mode on 6999 / 6998 / 6100
./build/obc-editor --engine 127.0.0.1:6999            # connect to whatever engine answers there (also OBC_ENGINE)
./build/obc-editor --engine spawn                     # spawn a private obc-renderer on free ports, end it on quit
./build/obc-editor --engine spawn --tree-selftest --prop-selftest --anim-selftest --quit-after 1000
./build/tools/obcctl/obcctl --port 6999 "MAIN*OBC_CAPABILITIES GET" "MAIN*OBC_CLIENTS GET"
```

In S1 the renderer draws no editor view yet (the Scene Editor shows "No view surface yet";
S3 brings the shared surfaces), the view-dependent self-test steps skip, and `--engine spawn`
passes the asset-server login (`OBC_GH_PASSWORD` or the remembered password) to the renderer
through a pipe (`--hub-password-fd`), else the renderer runs `--offline`. Tests:
`tst_gui_channel` (framing, ordering, broadcasts, editors, ownership, 10 000 commands under
load), `tst_binary_channel` (6998), `tst_split_corpus` (the differential corpus over the wire,
blobs, `o01_reads` on 6100).

**Lifecycle and the renderer console (milestone S2).** Without `--backend` / `--engine`, the
editor probes `127.0.0.1:6999` before it creates its `QApplication`: an engine that answers is
used (the original under Wine makes the editor an X11 client for the embedding; an OBC renderer
lets Qt pick Wayland or X11), otherwise it spawns `obc-renderer --mode edit` next to its own
executable (else from `PATH`), owns it and ends it on quit with `MAIN EXIT`. Settings in
QSettings "Integra" / "OBC Editor", group `engine/`: `host`, `port`, `launch` (`auto` | `never` |
`always`, also `--launch`), `renderer`, `instance`, `args`, `autoRestart` (`ask` | `once` | `never`).

```sh
./build/obc-editor                                    # connect to what answers on 6999, else spawn a renderer
./build/obc-editor --launch never                     # only connect; "No renderer" with Retry / Start renderer
./build/obc-renderer --mode onair                     # a standalone renderer with its console window
./build/obc-renderer --with-editor                    # ... that starts an editor which owns it
./build/obc-renderer --mode edit --headless           # no window: console lines on stderr, commands from stdin
```

- An editor crash leaves the renderer running: an owned renderer waits `process.orphanTimeout`
  (60 s) for an editor to adopt the session (the next editor offers **Recover open scenes**, with
  their dirty state and undo history); otherwise it writes dirty scenes to
  `~/.local/state/obc/recovery/*.vdb`, closes everything, releases the locks and exits 0.
- A renderer crash shows "The renderer stopped" in the Scene Editor with **Restart renderer** and
  **Show crash log** (`~/.local/state/obc/renderer-<n>-crash-<time>.log`); after the restart the
  editor offers to reopen the saved scenes that were open.
- The hub password reaches a spawned renderer only through a pipe (`--hub-password-fd`).
- The **renderer console** (`OBC Renderer [<n>] — EDIT`): a dark terminal by default
  (`console.theme = original` for the original's silver cells), the start-up banner, connections,
  errors with their location, scene loads, hub and on-air lines; the editor's **Show Commands**
  (top bar console button, Alt+C = `MAIN SHOW_COMMANDS 1|0`) raises it and shows every command as
  `GUI: receive <…>` / `GUI:  answer <…>`. The input line (`# `) takes `send <command>`,
  `send -1 <command>`, `help`, `log <file>|off`, `clog [<path>]`, `clear`, `flush`,
  `show commands|internal|broadcasts|replies on|off`, `level …`, `clients`, `stats`, `quit`, with
  Tab completion and history. Log file: `~/.local/state/obc/logs/obc-renderer[-<n>].log`.
- Install: `cmake --install build` puts `bin/obc-editor`, `bin/obc-renderer`, their desktop
  entries and `share/obc/systemd/obc-renderer@.service` (a user unit per instance) in one prefix.

Tests: `tst_lifecycle` (spawn and READY, ownership and `MAIN EXIT`, orphan timeout with recovery
files, ADOPT, renderer crash seen by the editor and Restart, the crash log, the hub login through
the pipe, SIGTERM during the hub login, 100 spawn / quit / crash cycles), `tst_console_ring`,
`tst_console_format`. Choices and open points: `specs/QUESTIONS.md`, "Implementation notes S2".

With the native backend:
- scenes, the tree, properties, stage, playback, undo, archives (`.via`, written and read by
  OBC's own code, imports only after the checks of `specs/native/persistence.md` §5.3) and image
  import work without the engine; saves go to the asset server with the editor's login, with
  OBC's own `VERSION` records;
- the Scene Editor is OBC's own view (`src/nativeview`): render thread, overlays, picking,
  transform gizmo, navigation, drops (`specs/native/view.md`);
- VizScript runs in process (`src/script`, library `obcscript`; Status "phase 2, VizScript"):
  compile, run, stop, parameters, INVOKE, shared maps, per-field `OnExecPerField` for the scene
  shown in the view, script state saved and loaded; `Println` output appears in the status bar.
  Geometry/font import, merge/split and subscene ungroup are not available
  (`specs/native/command-coverage.md` class D rows); values whose file field is still unknown are kept in the session and the save
  reports them (`MESSAGE Not saved: …`);
- nothing licence-like exists: there is no key, expiry or dongle check of any kind.

With the engine backend the **OBC Renderer Preview** dock (hidden by default, Docks menu)
shows the same scene drawn by the native view next to the engine's view (`view.md` §7).

Native-backend tools and tests:

```sh
# the synthetic benchmark scenes NB-2 / NB-3 (performance.md §5.1), written as .vdb closures
./build/tools/obcnativegen/obcnativegen nb2 /tmp/bench [--seed N] [--scale F] [--small-images]
# the differential corpus (specs/native/vectors) against the native backend, no engine, no hub
ctest --test-dir build -R tst_native_corpus
# opt-in: the same scripts live against the engine (assets obc_i1_*, cleaned up) and natively
OBC_DIFF_LIVE=1 OBC_GH_PASSWORD=… ./build/tests/tst_native_corpus live
```

VizScript tests and benchmarks (`specs/script/testing.md`):

```sh
ctest --test-dir build -R tst_script              # unit tests, 422 probes, cases, census (no engine, no hub)
# A8: the census replay over the stored user scenes (skipped when missing); engine values from
# ~/.cache/Integra/OBC/census-engine.json (written by tests/script-live/vscensus.py)
OBC_SCRIPT_CENSUS=<folder with scenes> ./build/tests/tst_script_census
./build/tools/obcscriptbench/obcscriptbench [--runs 10] [--compile big.vs]   # A10: VR§8.5 table
./build/tools/obcnativegen/obcnativegen ns1 /tmp/ns1                         # the NS-1 scene (also tests/data/ns1_scripts.vdb)
./build/tools/obcscriptbench/obcscriptbench --ns1 tests/data/ns1_scripts.vdb --seconds 20 [--rate 60]  # A11 (+ phases;
#   OBC_SCRIPTBENCH_WORST=1: the slowest ticks; OBC_SCRIPTBENCH_BUSY=1: back-to-back ticks for a profiler)
./build/tools/obcscriptbench/obcscriptbench --load scene.vdb [--assets dir]  # A13: script share of a load
./build/tools/obcnativebench/obcnative-bench --backend --scene tests/data/ns1_scripts.vdb --assets <empty dir>  # A12
# live checks against the engine (own obc_vsi_* assets in /vizartist-qt-test, deleted by the scripts)
OBC_GH_PASSWORD=… python3 tests/script-live/vsirec.py tests/script-live/a7_engine_load.ncs /tmp/a7.json \
    --obcgh build/tools/obcgh/obcgh --var BLOB=$PWD/build/tests/script-blobs/s01_saveload/s01_saved.vdb
python3 tests/script-live/vsa7check.py /tmp/a7.json        # A7: the engine loads the native save alike
```

The self-tests (`--tree-selftest`, `--prop-selftest`, `--anim-selftest`, `--m6-selftest`) run on
either backend; checks of features a backend does not have are reported as `SKIP`.

### Asset server (Asset View)

The editor logs into the asset server that stores scenes, images and the other assets.
The original product calls it Graphic Hub; protocol: `specs/protocol/gh-corba.md`.

**Login.**
- The server address comes from the engine's `DATABASE STATUS`: naming-service host, port and server name. If no engine answers within 5 s, the saved values are used, or the defaults `127.0.0.1:19396` and `VizDbServer`.
- The login dialog asks for the user (default `Admin`, with a list fetched from the server) and the password. *Work Offline* skips the login.
- Click the database icon in the top bar to log in or out.

**Remember password.** Off by default. If you tick it, the password is stored in the QSettings file (`~/.config/Integra/OBC Editor.conf`, key `assetServer/password`). It is only obfuscated (XOR + base64), **not encrypted**, so anybody who can read that file can recover it. With a remembered password the editor logs in automatically at start. To delete it, untick the box, or use *Forget Saved Password* in the database menu. No password is stored in this repository.

**Asset View** (bottom dock):
- **Server tree.** Projects and folders, loaded lazily.
  - Context menu: create sub-folder or root folder, rename (F2), delete empty folder, bookmark, copy path or UUID, refresh.
  - Drop items onto a folder to copy them; hold Shift to move them.
- **Type tabs** S G M MA MD I F FF FL A SB SH TR FC.
  - Filtering happens on the client, as in the original.
  - A click shows only that type, Ctrl+click combines types, and clicking the active tab again shows everything.
  - Tabs whose type id is unknown, or that this server does not have, are greyed out (QUESTIONS.md Q14).
- **Sort menu**: name, modification date, creation date, size; ascending or descending.
- **Properties panel**: Ctrl+P.
- **Search**:
  - Type in the search field and press Enter to run a free-text search on the server.
  - Dropping an item on the field searches for its name.
  - The gear menu saves the current search into *Saved searches*.
- **Grid**:
  - Thumbnails, with the type badge and overlays for locked, checked out and linked items.
  - The size slider also reacts to Ctrl+wheel and Ctrl+/Ctrl−; Ctrl+Shift+1/2 switch between icon and list view.
  - The filter field matches the name or the UUID.
  - The footer shows "N items | M selected".
- **Item context menu**: open scene, rename (F2, or inline), duplicate, delete (Del), check out/in (Ctrl+O / Ctrl+I), copy UUID or path (Ctrl+U / Ctrl+Shift+U), properties.
- **Live refresh.** The view updates by itself from the server's change callbacks. Every write we make sends the notifications other clients rely on.
- **Stored locally.** Bookmarks, folder history and saved searches are kept in QSettings (QUESTIONS.md Q19).
- **Thumbnail cache.** In memory, plus on disk under `~/.cache/Integra/OBC Editor/thumbnails`. Entries are keyed by id and modification time.

**Scenes.**
- **Open.** Double-click a scene, or drag it onto the Scene Editor or the Scene Tree.
  - The editor first checks `SCENE INFO`. A scene that another client already has in memory is shown *shared*: we never lock, unlock or close it.
  - Any other scene is loaded with `SCENE LOAD "<uuid>" -1` and locked with `DATABASE LOCK`.
  - When you switch scenes or quit, scenes we created or loaded ourselves are closed (`SCENE CLOSE … DEFAULT`) and unlocked.
- **Save** (Ctrl+S, or the save button under the Scene Tree): `SCENE SAVE "#n"`. For a scene that was never saved, it opens Save As instead.
- **Save As** (Ctrl+Shift+S): a dialog that browses the server tree and checks whether the name exists. Then it runs `SCENE SAVE_AS "#n" "/folder/name"` and continues on the saved copy, like the original.
- Dropping images onto the Scene Tree is handled by M3 (below); other asset types are not specified yet.

`obcgh` exercises the same client library from the command line. It reads the password from `OBC_GH_PASSWORD`. Write commands refuse paths outside `--write-root`: the files they write, lock, link or delete, the folders involved, and every file a stored asset references (the hub rewrites the referenced-by list of those):

```sh
export OBC_GH_PASSWORD=…              # your hub password
build/tools/obcgh/obcgh info           # version, users, known type ids
build/tools/obcgh/obcgh tree / 2
build/tools/obcgh/obcgh ls /Library/refmaps
build/tools/obcgh/obcgh thumb /Library/refmaps/bleu1 /tmp/bleu1.jpg
build/tools/obcgh/obcgh search bleu
build/tools/obcgh/obcgh watch 60       # print Receiver callbacks
build/tools/obcgh/obcgh --write-root /my-test-folder mkdir /my-test-folder/sub
```

Whole assets (phase 2, `specs/protocol/gh-corba-write.md`):

```sh
G=build/tools/obcgh/obcgh
$G types                                    # object types of this hub
$G refs /obc-v4/vs2                         # folder links, references, referenced-by, checksum
$G get /obc-v4/vs2 /tmp/vs2.vdb             # one file as a .vdb blob, checked with obccodec
$G get --closure /obc-v4/vs2 /tmp/vs2       # the scene and everything it uses, <HEX>.vdb each
$G get --units /obc-v4/vs2 /tmp/vs2-units   # one file per unit (stored, framed bytes)
$G keywords [/path/file]                    # all keywords, or those of one file
W="$G --write-root /my-test-folder"; V=specs/format/vectors/vdb; T=/my-test-folder
# store obccodec-built assets (an image with a new 32×32 picture, a material with a new colour)
$W put $T/my_img $V/cvimg_red4_none.vdb --picture 32x32:FF8000FF
$W put $T/my_mat $V/cv_mat_red.vdb --material-color 0.1,0.6,0.2
# a scene whose references (link list 2, in order) point at files in the write root
$W put $T/my_scene $V/cv_rc_j1.vdb --ref 5FC2FFB2-68EE-034E-92A7C5CD6C778D10=$T/my_img --keyword my_kw
# plain Save of a stored file: own lock, OpenFileTruncate, VERSION record prepended
$W overwrite $T/my_scene $V/cv_rc_j1.vdb --ref 5FC2FFB2-68EE-034E-92A7C5CD6C778D10=$T/my_img
$W lock $T/my_scene --hold 10               # the lock lasts while obcgh runs (Logoff releases it)
$W unlock $T/my_scene                       # refused: a lock of another session is never released
$W link $T/my_img $T/sub [link_name]        # link into a second folder
$W rm --dry-run --all-links --references $T/my_scene   # print the delete plan with its pre-checks
$W rm --all-links --references $T/my_scene  # scene + the files only it used, inside the write root
$W keyword-add $T/my_img my_kw; $W keyword-rm $T/my_img my_kw
$W keyword-delete obc_my_kw                 # hub-wide; only keywords starting with obc_
```

`get`/`put`/`overwrite` read `.vdb` blobs and `.via` archive items (`--item`); `--rename OLD=NEW`
and `--move NAME=x,y,z` edit scene containers. A stored asset always gets a fresh client-generated
id and a new `VERSION` record (`app=obc_editor;ver=…`). `rm` refuses a file that other files use,
that another session locked or that is checked out; `--references` deletes a used file only when
every file using it goes too, it is not locked and all its links are inside the write root.

Scripted runs, used for automated end-to-end checks. The password comes from `OBC_GH_PASSWORD` and is never stored:

```sh
OBC_GH_PASSWORD=… ./build/obc-editor --gh-folder /my-test-folder --gh-types S \
    --open-scene /my-test-folder/some_scene --save-as /my-test-folder/copy \
    --screenshot /tmp/obc.png --quit-after 1000
```

Scene tree self-test (edits the scene, so only on a Save-As copy; it deletes what it
created at the end):

```sh
OBC_GH_PASSWORD=… ./build/obc-editor --gh-folder /obc-v4 --open-scene /obc-v4/vs2 \
    --save-as /my-test-folder/vs2_copy --tree-selftest --selftest-image /Library/refmaps/bleu1 \
    --selftest-hold 20000 --float-test --screenshot /tmp/obc.png --quit-after 1000
```

It logs one `selftest: OK|FAIL …` line per check (create, rename with UTF-8, sub-container,
move/reparent, plugins, property-icon copy and trash, image drops, hide/lock, undo/redo,
copy/paste, group/ungroup, merge/split, search, a plugin dropped on the render view) and
holds for `--selftest-hold` ms before the clean-up, so the scene can be inspected with
`obcctl "#<scene>*TREE GET_EX 1 1 0 1"`. `--float-test` floats and re-docks the Scene Editor
and logs the embedded view's X11 map state.

Property editor self-test (M4; also on a Save-As copy only). It creates test containers
(Rectangle + Phong + Alpha/Key/Expert + Coco function, PBR cube, classic material and texture,
V4 light, V4 and classic text, 2D line), edits at least one field of every editor through the
same panel, form and model paths the UI uses (in-process; no synthetic input), checks every edit
with an independent `GET`, checks one-step-per-gesture undo bracketing (typed value, drag,
colour preview, plugin drag, no step for a gesture without a change), undoes and redoes a drag,
exercises the generated plugin page on a geometry plugin (Rectangle; FLOAT, RADIO by index, drag)
and a function plugin (Coco; INT, BOOL, on/off), INVOKEs a push button (2D Line "New Line") and
edits the Camera, Light and Scene tabs. It holds for `--selftest-hold` ms, then deletes the test
containers:

```sh
OBC_GH_PASSWORD=… ./build/obc-editor --gh-folder /obc-v4 --open-scene /obc-v4/vs2 \
    --save-as /vizartist-qt-test/obc_m4_copy --prop-selftest --selftest-hold 20000 \
    --screenshot /tmp/m4.png --quit-after 1000
```

It logs `propselftest: OK|FAIL|SKIP …` per check. The image for the slot tests is
`--selftest-image` (default `/Library/refmaps/bleu1`). With `--screenshot x.png` it also saves a
PNG of the property dock for each editor (`x-transformation.png`, `x-phong.png`, …).
`--tree-selftest` and `--prop-selftest` can be combined (the hold then belongs to the property
test).

Stage / animation self-test (M5, only on a Save-As copy; it deletes what it created). It
creates a test container (Rectangle) and a director `obc_m5`, keys Position through the
Transformation editor's key button (channel created by the button) at 0 s and 1 s, keys the
Rectangle `width` parameter through the plugin page's key button (`CHANNEL_FORCED`), edits a key
value in the Stage object editor, applies an interpolation preset, drags a key in the dopesheet
(then undo / redo), adds a stop point, scrubs, plays all directors while polling `#d*STATUS`
(QUESTIONS.md M5-Q4) and logs engine-vs-OBC curve samples (M5-Q8):

```sh
OBC_KWINCAP=<path>/kwincap.sh OBC_GH_PASSWORD=… ./build/obc-editor --gh-folder /obc-v4 \
    --open-scene /obc-v4/vs2 --save-as /vizartist-qt-test/obc_m5_copy --anim-selftest \
    --selftest-hold 20000 --screenshot /tmp/m5.png --quit-after 1000
```

It logs `animselftest: OK|FAIL|INFO …`. Playback keeps running during the hold. With
`OBC_KWINCAP` (a script `<script> <xid> <out.png>` that captures one X window) it captures the
engine view twice during the hold (`/tmp/m5-q4-a.png`, `-q4-b.png`) and checks that they differ;
`--screenshot` also saves PNGs of the Stage dock (`/tmp/m5-stage-*.png`).

M6 self-test ("the rest of the editor", only on a Save-As copy: it edits **and saves** the copy). It
runs every core flow of `specs/ui/editor-m6.md` §0 through the editor's own paths: History dock jumps
(`@UNDOREDO*STACK GOTO`), the dirty flag with Save, a second scene kept in memory ("Ignore"), a
cross-scene paste into the empty scene (helper container), the revert of the background scene
(`RELOAD` + `MARK_UNCHANGED`, new handles, fresh history), switching back without a reload, Duplicate,
a subscene (assign, template, Scene Overview, ungroup / group, Save to Database without the lock
flags, opening its asset as a normal scene, remove), a container script (compile error, fix, run,
parameters, tracepoint, stop), an archive export, listing and import **of the archive it exported
itself** (refused unless every item lies under the `--save-as` top folder), a file import (image +
OBJ, with the conflict check) and configuration **reads**. It never sends a `CONFIGURATION*… SET`.
Scratch assets are created as `obc_m6_*_<stamp>` in the copy's top folder; delete them afterwards
with `obcgh --write-root <folder> rm …`. The archive and the generated import files go next to
`--screenshot` (or `OBC_M6_SCRATCH`):

```sh
OBC_EDITOR_REUSE_ONLY=1 OBC_GH_PASSWORD=… ./build/obc-editor --gh-folder /obc-v4 --open-scene /obc-v4/vs2 \
    --save-as /vizartist-qt-test/obc_m6_copy --m6-selftest --selftest-hold 10000 \
    --screenshot /tmp/m6/run.png --quit-after 1000
```

It logs `m6selftest: OK|FAIL …` per check and a result table at the end; `--screenshot` also saves
PNGs of the History, Scene Overview, Subscene and Script Editor docks (`run-history.png`, …).

`obcctl` sends commands to the engine and prints the replies, which helps with manual tests:

```sh
build/tools/obcctl/obcctl "MAIN VERSION" "EDITOR INFO"
build/tools/obcctl/obcctl --handshake              # then read commands from stdin
build/tools/obcctl/obcctl -- "-1 EDITOR*14 WINDOW_RESIZE 800 450"   # "-1 …" = fire-and-forget
build/tools/obcctl/obcctl --icon BUILT_IN*GEOM*QUAD 64 64 /tmp/quad.png
# close a scene left open by a crashed OBC Editor session, with the crash-safe
# SceneCloseSequence (ids on every step, no window commands):
build/tools/obcctl/obcctl --close-scene '#15238' --editor 'EDITOR*3' --unlock '<uuid>' --pop
```

### Asset formats (`obccodec`)

`src/codec/` is the library `obccodec` (Qt Core + zlib, no widgets, no network) for the files
in which the original stores its assets, following `specs/format/` (phase 2, codecs). The QImage
conversion of image assets is in the small companion library `obccodecgui` (Qt Gui).

| part | spec | what |
|---|---|---|
| `ElementStream` | `element-stream.md` | tagged element tree; payload/child interleaving, raw blobs (`0005`) and legacy unclosed elements are kept, so every unit re-serializes byte for byte |
| `BlockFraming` | `vdb-container.md` §5.1, §7 | unit block framing (stored / zlib), the two-CRC-32 check value |
| `VdbFile` | `vdb-container.md` | asset-server blob: header, unit attributes, directory, fragments, link lists, `VERSION` unit; re-assembly (byte-identical) and a fresh writer |
| `ViaArchive` | `via-archive.md` | `VIZ3ARCH` archive: header, file / link-name / unit / folder / user / comment records; rebuild from records with positions, sizes and checksums recomputed |
| `AssetPackage` | both | one asset with its units from a blob or an archive item; `buildArchive()` writes OBC's own archives |
| `SceneData` | `scene-data.md` | typed scene model: tree, containers (name, uuid, flags), transformation (both V4 copies), geometry plugins and parameters, V4 text, classic material and texture, alpha, functions, V4 material / light / subscene slots, scripts, channels / keys / handles / paths, cameras, lights, directors, scene settings; the renderer's additions (rotation order, classic texture wrap / quality / scaling / centre / rotation, Phong colour / LIT / UV keys and sampler, camera centre shift, spot cutoff / exponent, classic-text string and orientation; `0605` emission / `0608` specular per QUESTIONS R-F1); everything else stays in the element tree, so decode → encode is byte-identical and edits are made in place (S§15) |
| `AssetData`, `ImageConvert` | `asset-data.md` | images (pixels, mip levels, QImage both ways, Data writer), material assets, mesh arrays, icon units; fonts opaque |
| `Verify`, `Describe` | `format/README.md` | the acceptance checks of one file; JSON in the layout of `specs/format/vectors/` |

```sh
B=build/tools/obccodec/obccodec
$B info  specs/format/vectors/via/arc_scene_deps_i2.via        # items, paths, folders, checksums
$B dump  specs/format/vectors/vdb/cv_sh_s1.vdb                  # JSON: container fields + decoded model
$B dump  some.via --item 2 --unit Data --elements --depth 4     # element tree of one unit
$B verify --jobs 16 <dir-or-file>…                             # parse + round trips, summary at the end
$B extract some.via /tmp/out                                    # units (.unit framed, .es decoded), icons (.jpg), images (.png)
# write an archive from an edited scene (only for /vizartist-qt-test style tests; see below)
$B pack /tmp/x.via specs/format/vectors/vdb/cv_ct_c4.vdb --rename alpha=renamed \
    --move beta=11,22,33 --new-uuid --name my_copy --folder /vizartist-qt-test --folder-id '<folder uuid>'
```

`pack` decodes the scene, applies the edits (`--move` writes both transformation copies), re-frames
only the changed `Data` unit, gives the item the new uuid / name, recomputes the item and header
checksums and links the item into the given folder. `--folder-id` must be the asset server's id
of that folder (`obcgh ls /` prints it): the engine's `ARCHIVE IMPORT` restores items to the
stored folder and **silently overwrites** an item with the same uuid or path. Import only archives
you wrote yourself, after checking every path and uuid (see `specs/format/README.md`, test 5).

Tests: `tst_codec_elementstream`, `tst_codec_vdb`, `tst_codec_via`, `tst_codec_scene` and
`tst_codec_assets` use only `specs/format/vectors/`. `tst_codec_corpus` runs the same checks as
`obccodec verify` over private samples when `OBC_CODEC_CORPUS` names them (colon-separated
directories or files) and is skipped otherwise.

### OBC Renderer (`obcrender`)

`src/render/` is the library `obcrender` (Qt Gui + QRhi, no widgets) on top of `obccodec`: it
draws a decoded scene the way the original engine 5.3 does, following `specs/render/` (milestone
R1). Rendering is offscreen through QRhi — Vulkan or OpenGL on Linux, and the same code is meant
for D3D on Windows and Metal on macOS; the shaders are GLSL in `src/render/shaders/`, compiled by
`qsb` into SPIR-V, GLSL 120/150/330/300es, HLSL and MSL.

| part | spec | what |
|---|---|---|
| `RenderMath`, `Camera` | `camera.md`, `scene-graph.md` §1 | double-precision matrices; container matrix `T·R·S·T(centre)` with the six rotation orders; camera orientation, vertical-FOV perspective, centre shift, orthogonal frustum, near/far |
| `Animation` | `animation.md` | time-weighted Bézier segments, default handles, loops / counters / swings, bool steps, position paths by arc length with the 1.30 control-point factor, director offsets |
| `Geometry`, `TextGeometry` | `geometry-plugins.md`, `text.md` | Noggi, Rectangle, Circle, Ring, Fade_Rectangle, Cube, Cylinder, Cylinder3, Sphere, Cone, Torus, Star, Filecard, Arrow, Triangle, Pointer, the image quad, built-in RECT, mesh assets; classic / V4 text as a coverage-textured quad in a system font |
| `SceneEvaluator` | `README.md` §2, `scene-graph.md` §2 | GPU-free: animation at time t (or the stored values), visibility, inherited material / texture, alpha down the tree, classic lights, V4 lights, the draw list (opaque, then transparent, in tree order), "approximate" reasons |
| `Shading` + `shaders/` | `materials-lighting.md`, `textures.md` | classic per-vertex lighting, unlit, LINEAR / VERTEX mapping, MODULATE / DECAL / BLEND / ADD, wrap and filters; V4 unlit Phong exact, lit Phong / PBR approximate; V3 8-bit blending, V4 premultiplied linear with the 2.2 encoding |
| `Renderer` | | `OffscreenRenderer`: V3 into RGBA8 without MSAA, V4 into RGBA16F with MSAA (≤ 8), optional per-item id image for edge masks |
| `ImageDiff`, `ProbeSet` | `README.md` §4–§6 | overlay masks (watermarks, axis gizmo), 1/2-pixel edge bands from the id image, the flat and lit/textured metrics; manifest runner |
| `AssetLibrary` | `format/` | images and geometry assets by uuid from directories of `.vdb` blobs and `.via` archives; scene loading from a blob or an archive item |

```sh
R=build/tools/obcrender/obcrender
# render a scene (stored values) or at stage time 0.5 s; assets are looked up by uuid
$R render specs/render/vectors/scenes/obc_r1_x3_rot.vdb -o /tmp/x3_rot.png \
   --assets specs/render/vectors/images --info
$R render specs/render/vectors/scenes/obc_r1_anim_frames.vdb -o /tmp/t050.png --time 0.5 \
   --assets specs/render/vectors/images --frame v4half      # 1920 × 1080 boxed to 960 × 540
$R render some_archive.via --item my_scene -o /tmp/s.png --size 1280x720 --camera 2
# compare two frames with the README §4 masks and the §6 metrics
$R diff /tmp/x3_rot_ours.png specs/render/vectors/frames/x3_rot.png --class lit --out /tmp/diff.png
# all probe frames of specs/render/vectors (or another manifest) with ours / ref / diff images
$R probes --out /tmp/probes
$R probes --manifest ~/refs/manifest-all.json --scenes ~/refs/scenes --frames ~/refs/frames --assets ~/refs/scenes
```

`--frame v3window` renders the 1475 × 846 window layout of the classic references (the 16:9
frustum stretched over the window), `v4half` the 960 × 540 vector layout. Without `--time` the
scene is drawn with its stored property values ("as loaded"); with `--time` every director is
evaluated. Warnings name missing assets and unknown plugins; "approximate" lines name what the
OBC Renderer does not reproduce (`postfx.md` §3).

Tests: `tst_render_eval` (no GPU: camera, matrices, animation, geometry counts and bounding boxes,
shading, the evaluator on the probe scenes, the diff metrics), `tst_render_probes` (every frame
of `specs/render/vectors/manifest-probes.json` against its reference, OpenGL under the offscreen
platform) and `tst_render_probes_vulkan` (the same through Vulkan). Both probe tests skip when no
QRhi backend can be created. `OBC_RENDER_REFS=<dir>` adds the private reference set to
`tst_render_probes` (reported, not asserted).

#### Plugins (`specs/plugins/`, `specs/plugins/sdk/`)

Every plugin is a loadable module built against the **OBC Plugin SDK** (`sdk/`, see "Building
plugins" below); the renderer hosts them through the C ABI of `specs/plugins/sdk/api.md`:

| part | what |
|---|---|
| `src/pluginhost/` | `obcpluginhost`: module discovery (search path, manifests), loading with the ABI checks, class validation and duplicate resolution, the CORE and GPU interfaces, `InstanceRecord` (the parameter block a callback sees: one `OBCValue` per declared parameter, changed bits, revision), the fault guard (signal → quarantine, `~/.local/state/Integra/OBC/plugin-faults.jsonl`), the stage composer (a stage function into the renderer's fragment template, baked with Qt Shader Tools or loaded from the bundle's `.qsb`), the descriptor formatter |
| `src/render/HostServices.*` | the SCEN / PARM / GEOM / TEXT / ASST / ANIM / CMND tables over `LiveScene`: reads recorded into the gate signature, writes deferred to a queue, mesh builder, text measurement, image resolution |
| `src/render/LiveScene.*` | the plugin host of a scene: the mutable tree state, animation of containers and plugin parameters, the function pass in tree order, bounding boxes, CONTAINER paths, the property-command interpreter; pure geometry built on the worker pool and shared by value; per-instance suspension after repeated failures or slow frames |
| `plugins/` | the 32 repository modules: `geometry/` (Noggi, Rectangle, Circle, Ring, Fade_Rectangle, Cube, Cylinder, Cylinder3, Sphere, Cone, Torus, Star, Filecard, Arrow, Triangle, Pointer, POLYGON, 2DRibbon), `function/` (2DFollow, Advanced_Counter, HideOnEmpty, TextBG, Maxsize, Autofollow, Grid, CircleArrange, Justifier, Omo, BoundingActions), `shader/` (FilterColorBalance, SoftMask, ImageMask, each with its stage in `stages/<Name>.glsl`); `common/` helper libraries compiled into the modules; each module has its generated `<Name>Params.h` and its own SVG icon |
| `PluginProbes.h` | replays the probe sets of `specs/plugins/vectors` (or the private `cases.jsonl`) and renders the frames after their cases |

The modules are found in `OBC_PLUGIN_PATH`, `~/.local/share/Integra/OBC/plugins`, the install
directory `lib/obc/plugins` and, for development builds, `<build>/plugins`
(`OBC_PLUGIN_DEFAULT_DIRS=0` restricts the search to `OBC_PLUGIN_PATH`). `ctest` sets
`OBC_PLUGIN_PATH=<build>/plugins` for every test. A module that faults is quarantined for the
session and on later starts (`OBC_PLUGIN_FAULT_GUARD=0` turns the guard off: a fault then kills the
process); `obcctl plugin enable <id>` clears the quarantine.

Evaluation modes (`EvalOptions::plugins`, `--plugins`): **off** draws the stored values ("as
saved"; geometry and shader plugins are still drawn); **animated** (default) runs the function
pass but applies a plugin's writes only where its inputs differ from the scene as loaded (an
animated counter or index); **live** runs every function plugin every frame like the engine's
view. Classic shader plugins act only in V3 scenes, with the inferred maths of `shaders.md`
(`--classic-shaders guess`, the default; `off` draws them as no-ops); in V4 they are no-ops [V].

```sh
R=build/tools/obcrender/obcrender
$R render scene.vdb -o out.png --time 0.5 --plugins live          # counters, layouts at t = 0.5 s
$R render v3scene.vdb -o out.png --classic-shaders off             # shaders as no-ops
$R plugin-probes --frames --out /tmp/plprobes                      # all probe cases and frames
$R plugin-probes --refs ~/refs/plugins --frames                    # the private set (cases.jsonl)
$R plugin-report ~/scenes                                          # plugin-free scenes per mode
$R bench scene.vdb --size 1920x1080 --frames 600 --plugins live    # frame-time statistics
$R bench scene.vdb --replicate 200                                 # every root copied 200 × in memory
```

`bench` renders continuously offscreen with a persistent plugin host (one function pass per
frame, stage time at `--fps`) and prints mean / p95 / p99 / max of: evaluate (CPU: animation,
plugins, draw list), record (CPU: uniform writes, first uploads, command recording), frame
(evaluate + the GPU frame, which waits for completion; offscreen QRhi frames are synchronous) and
GPU time from timestamps. The renderer keeps its GPU resources across frames (buffers per mesh,
textures per image, pipelines per target, bindings per draw slot); per frame only uniforms are
written and nothing is read back unless asked (`RenderOptions::readback`).

Tests: `tst_render_plugins` (no GPU: declared parameters against `descriptors.json`, the stored
parameter kinds and shader slot of the probe scenes, every numeric probe set, counter formatting,
the spline, the modes, BoundingActions commands, the shader stage) and
`tst_render_plugin_frames` (the 47 vector frames after their cases with the plugins live, and the
saved scenes "as saved" and live; skips without a QRhi backend). `OBC_PLUGIN_REFS=<dir>` adds the
private set to both (reported, not asserted).

#### Building plugins (`sdk/`)

The SDK is `sdk/include/obc/plugin.h` (the C ABI, C99), `plugin_gpu.h` (stage shaders), the
header-only C++ layer `plugin.hpp` (+ `math.hpp`) and the CMake package `OBCPluginSDK` with
`obc_add_plugin()`, which builds a module and its bundle (`<Name>.obcplugin/`: `manifest.json`,
`bin/<platform>/<Name>.so|.dll|.dylib`, `icons/`, baked `stages/*.qsb`). A module links nothing of
OBC: it exports exactly `obc_plugin_abi`, `obc_plugin_init`, `obc_plugin_exit` and depends only on
the C library and the C++ runtime. The repository's modules use the package from the source tree;
`sdk/examples/` are built against the *installed* package by the `sdk_outoftree_build` test:

```sh
cmake --install build --component sdk --prefix /opt/obc-sdk        # headers, CMake package, examples
cmake -S /opt/obc-sdk/share/obc/sdk/examples/ObcExampleSpin -B /tmp/spin -DCMAKE_PREFIX_PATH=/opt/obc-sdk
cmake --build /tmp/spin && cmake --install /tmp/spin --component plugins --prefix ~/.local/share/Integra/OBC
build/tools/obcplugincheck/obc-plugin-check --load ~/.local/share/Integra/OBC/lib/obc/plugins/ObcExampleSpin.obcplugin
build/tools/obcrender/obcrender --plugin-path /tmp/spin/plugins --list-plugins   # what loads, what is refused and why
build/tools/obcctl/obcctl plugin list                                            # the registry of this machine
cmake -S sdk/examples/ObcExampleSpinC -B /tmp/spinc -DCMAKE_PREFIX_PATH=/opt/obc-sdk \
      -DCMAKE_TOOLCHAIN_FILE=/opt/obc-sdk/lib/cmake/OBCPluginSDK/toolchains/mingw-w64-x86_64.cmake   # a Windows DLL
```

A C++ module is a class with `spec()`, `params()` and the callbacks it implements (`execute`,
`build`, `shade`, `adjustMatrix`, …; `sdk/examples/ObcExampleSpin.cpp` is 30 lines), registered
with `OBC_PLUGIN_MODULE(...)`; `ObcExampleSpinC.c` is the same plugin in C. Stage shaders are a
GLSL function `vec4 obc_stage(ObcStageIn)` (`ObcExampleTint`), composed by the host into the
renderer's fragment template (one pipeline variant per stage class). `sdk/abi-layout.json` is the
pinned ABI layout (`tst_pluginabi`); `tools/obcplugingen/` generates the layout table and the
`<Name>Params.h` headers from the recorded catalogue.

### Environment

| Variable | Meaning |
|---|---|
| `OBC_BACKEND` | `native`, `viz` or `engine`: the command backend (overrides `--backend` and the setting) |
| `OBC_ENGINE_HOST` | engine host (default `127.0.0.1`) |
| `OBC_WINEPREFIX` | Wine prefix of the engine (default `~/.local/share/wineprefixes/vizartist`; also QSettings `engine/wineprefix`) |
| `OBC_WINE` | wine binary (default `wine`) |
| `OBC_OBCHOST` | path to `obchost.exe` (default: next to the executable) |
| `OBC_RENDERHOST` | `embed` (default) or `overlay` (the Wine window stays top-level and follows the dock) |
| `OBC_EDITOR_ID` | unique editor id for `EDITOR CREATE SCENE` (default `OBC_SCENE_EDITOR_0`) |
| `OBC_EDITOR_WINDOW_FLAG` | last argument of `WINDOW_OPEN_ON_PARENT` (default `MAIN`) |
| `OBC_LOG_COMMANDS=1` | log every request and reply (category `obc.engine`; `obc.native` on the native backend) |
| `QT_LOGGING_RULES=obc.tree.debug=true` | scene tree session details |
| `OBC_REGISTER_GUI_PID=1` | send `MAIN*GUI*PID SET` during the handshake (off by default, see `specs/QUESTIONS.md` Q5) |
| `OBC_DOC_DIR` | folder with the locally installed vendor script reference, opened from the script editor |
| `OBC_GH_PASSWORD` | asset-server password for scripted runs (`obcgh`, `obc-editor` auto-login); never stored |
| `OBC_GH_MODULE` | module name sent with the asset-server login (default `obc_editor`, see QUESTIONS.md Q13) |
| `OBC_GH_CLIENT_FLAGS` | client flags sent with the login (default `0x80000000`) |
| `OBC_GH_RECEIVER_PORT` | fixed TCP port for our callback (Receiver) listener (default: any free port) |
| `QT_LOGGING_RULES=obc.gh.debug=true` | log every asset-server request, reply and callback |
| `QT_FORCE_STDERR_LOGGING=1` | send Qt logs to stderr instead of journald |
| `OBC_KWINCAP` | window-capture script used by `--anim-selftest` for the M5-Q4 view captures |
| `QT_LOGGING_RULES=obc.stage.debug=true` | stage polling details |
| `OBC_EDITOR_REUSE_ONLY=1` | never create a second scene editor when `EDITOR CREATE SCENE` hands back one that is in use (test runs on a shared engine) |
| `OBC_M6_SCRATCH` | local directory for the M6 self-test's archive and import files |
| `OBC_CODEC_CORPUS` | colon-separated sample directories/files for the opt-in `tst_codec_corpus` |
| `OBC_RHI` | QRhi backend of the OBC Renderer: `vulkan` or `gl` (default: Vulkan, then OpenGL; the `offscreen` platform has no Vulkan) |
| `OBC_RENDER_REFS` | private reference directory (`manifest-all.json`, `scenes/`, `frames/`, `private/`) for the opt-in part of `tst_render_probes` |
| `OBC_RENDER_OUT` | directory where `tst_render_probes` writes ours / reference / diff images of every frame (also `tst_render_plugin_frames`) |
| `OBC_SHOW_PREVIEW=1` | show the OBC Renderer Preview dock in the default layout (with `--reset-layout`) |
| `OBC_DIFF_LIVE=1` | `tst_native_corpus live`: run the differential scripts against the engine too (needs `OBC_GH_PASSWORD`) |
| `OBC_SELFTEST_ASSET_PREFIX` | name prefix of the M6 self-test's asset-server files (default `obc_m6_`) |
| `OBC_GEN_PROFILE=1` | `obcnativegen`: print the time spent per command shape |
| `OBC_NS1_BURST_EVERY` | `obcnativegen ns1`: the per-field script's plugin write every N fields (default 50, VT§6.2; 1 for profiling) |
| `OBC_SCRIPT_TREE=1` | VizScript runs on the tree interpreter instead of the bytecode (the reference; for comparisons) |
| `OBC_SCRIPT_WATCHDOG_MS` | VizScript watchdog in ms (default 250, 0 disables; runtime.md VR§8.4, deviation D1) |
| `OBC_SCRIPT_CENSUS` | colon-separated scene sample directories for `tst_script_census` (A8; default the private samples folder, skipped when missing) |
| `OBC_SCRIPT_CENSUS_ENGINE` | the engine's census recording (default `~/.cache/Integra/OBC/census-engine.json`; holds user data, kept outside the repository) |
| `OBC_PLUGIN_REFS` | private plugin reference directory (`cases.jsonl`, `scenes/`, `frames/`) for the opt-in parts of `tst_render_plugins` and `tst_render_plugin_frames` |

`main()` forces `QT_QPA_PLATFORM=xcb` on Linux, because the engine view is a Wine X11 window.

## Architecture

```
src/gh/          obccore: asset-server client (Qt Core + Network only)
  Cdr, Giop      CDR reader/writer, GIOP 1.2 framing, IOR, BiDir/CodeSets contexts
  GhOperations   operation signatures (letters per spec §3.2) + generic encoder/decoder
  GhRecords      parsers for pool/unit/icon/search/HQL/session blobs
  GiopConnection one TCP connection, both directions (requests, replies, callbacks)
  AssetServerClient  naming bootstrap, login/logoff, Receiver servant + listener,
                 tree/files/thumbnails/search/HQL, writes with SendUpdateIn* notifications;
                 AssetServerFiles.cpp: whole-file reads (fragments, references, links,
                 closure), create / overwrite with rollback and retry, own-lock bookkeeping,
                 guarded deletes (plan + execute), folder links, keywords, object types,
                 auto-reconnect and liveness check (gh-corba-write.md)
  GhFiles, GhAsync  file/unit/plan types; sequential async helpers
  GhAsset        obcghasset (obccore + obccodec): hub files <-> codec items, .vdb export,
                 VERSION records, GhAssetStore (fetch, fetch closure, store, overwrite)
src/engine/      obccore: protocol (Qt Core + Network only)
  ReplyParser    Tcl-like tokenizer for reply payloads (braces, quotes, words) + ERROR parsing
  EngineLink     6999 text channel: NUL framing, request ids, pipelining, callbacks/futures,
                 fire-and-forget (-1), id-0 INFORMATION/COMMAND signals, reconnect, handshake
  BinaryLink     6998 binary channel: u32le id/len framing, GET_ICON_PNG
src/model/       SceneTreeModel (TREE GET_EX parser, path hierarchy, in-place updates),
                 TreeCommands (exact command texts), SceneSession (edit sequences with undo
                 brackets, notifications, selection both ways, undo/redo, search, drops),
                 PluginCatalog (*_GET_BUILT_IN_GROUPS + built-ins/materials from GET_MOCKED_PLUGINS)
                 Property editors (M4): PropertyValues (C-locale numbers, the three colour
                 conventions, enums, raw strings, expressions), PropertyModel (field tables →
                 pipelined GETs, merged/mixed values, exact SET forms, lazy REMEMBER brackets,
                 drag coalescing ≤ 30 Hz), PropertyEditors (the field tables of every editor,
                 scaling lock, cone order, DATA_EX classification, refresh triggers),
                 PluginParams + PluginEditorModel (escaped descriptor / DATA grammar, flags,
                 SET per type, INVOKE), PropertyRefresher (refresh policy and 500 ms poll)
                 Animation (M5): AnimTime (field rate, the engine's Timecode forms, wire form),
                 StageData (GET ALL / DATA / KEYN / HANDLE / EVENT / STATUS parsers, StageModel,
                 the spline mapping), AnimationIndex (field → channel, keyed state, the light
                 "Material" exception), AnimFields (FieldDef animation descriptors → fields),
                 StageFields (object-editor field tables), StageSession (pipelined stage read,
                 refresh policy, every stage edit in one REMEMBER bracket), Playback (START/STOP/
                 CONTINUE/SHOW, 50 ms STATUS polling, scrub coalescing)
                 M6: SceneLifecycle (SCENE INFO entries, dirty flag, revert, switch, scratch scene
                 assets, lock decision, recent list), ScriptSession (source / compile / status /
                 functions / callbacks / tracepoints / broadcasts), SubsceneSession (+ Scene Overview
                 parser), ArchiveSession (open / list / export / import plan with existence check and
                 root restriction), FileImport (importable files, names, per-kind IMPORT, sequential
                 importer with conflict resolver), EngineConfig (reads, whitelisted writes)
src/codec/       obccodec: asset formats (Qt Core + zlib): ElementStream, BlockFraming (+ CheckValue),
                 VdbFile (+ VersionUnit), ViaArchive, AssetPackage (items, buildArchive), SceneData,
                 AssetData, Describe, Verify; obccodecgui: ImageConvert (QImage)
src/render/      obcrender, the OBC Renderer (Qt Gui + QRhi): RenderMath, Camera, Animation, Geometry,
                 TextGeometry, AssetLibrary, SceneEvaluator (GPU-free), Shading, Renderer (offscreen
                 QRhi), ImageDiff, ProbeSet; shaders/ (GLSL → qsb)
src/script/      obcscript, the VizScript interpreter (Qt Core): Lexer, Compiler (parse + resolve +
                 check in one pass), Nodes (typed node tree, VM), Value, Format, Types / Builtins
                 (binding tables from data/builtins.sig), Host (holders, callbacks, parameters, maps)
src/platform/    EngineHost interface (one per OS)
  linux/         LinuxEngineHost: starts obchost.exe under wine and embeds its window
                 (XEmbed into a native child widget, or overlay mode)
src/app/         obc-editor: MainWindow (ADS docks + workspaces), EngineController (session:
                 editor, scene, tree, plugins, scene load/lock/save), TopBar, Theme, docks/*
  assets/        ServerTreeModel, AssetItemsModel + filter proxy + tile delegate
  dialogs/       LoginDialog, SaveSceneDialog
  m6/            HistoryDock, ScriptEditorDock (code editor, highlighter, side panel), SceneOverviewDock,
                 SubscenePage, M6Dialogs (Unsaved Scene prompt, Open Scene, Import, Archive, Configuration,
                 Post / On Air pages)
  props/         property widget kit (drag spin box with expressions, blue reset label, colour
                 well, segmented buttons, sections, asset slots), EditorForm (rows bound to a
                 PropertyModel), EditorPages (one page per editor kind + the generated plugin page);
                 docks/PropertyPanels hosts the Container, Camera, Light, Scene and Media tabs;
                 KeyButton (per-field key buttons)
  stage/         StageView (tree pane, dopesheet, ruler, spline editor, shared view state),
                 StageDock (bars, object editor, menus, shortcuts), StageController (active and
                 selected directors, seeking, Set Key), PlaybackBar (under the Scene Editor)
tools/obcctl      command-line client (engine)
tools/obcgh       command-line client (asset server; whole assets, writes, locks, deletes)
tools/obccodec    asset-format tool (info, dump, verify, extract, pack)
tools/obchost     Win32 helper (mingw-w64), stdin/stdout protocol from specs/arch/render-host.md
tools/obcscriptbench  VizScript benchmarks (VT§6: micro, NS-1 logic tick, load)
tests/           QtTest suites + FakeEngine, which replays tests/fixtures/engine-session1.log;
                 tst_scenesession compares every edit's command sequence with the spec;
                 tst_properties and tst_plugins replay specs/protocol/property-vectors (value
                 formats, every editor's GET/SET forms, undo bracketing, plugin descriptors);
                 tst_animation replays specs/protocol/animation-vectors (timecodes, parsers,
                 the animated-field index, full stage read, undo brackets, playback polling);
                 tst_models parses the spec vectors and specs/protocol/scene-tree-vectors/gui-tree-editing.log;
                 tst_m6 replays specs/protocol/m6-vectors (E§0 refusals, undo GOTO, instances,
                 cross-scene paste, scene management, subscenes, scripts, archives, imports, config);
                 tst_ghvectors replays every asset-server test vector in specs/protocol/gh-test-vectors
                 (decode, compare with the documented values, re-encode byte for byte ignoring
                 padding); tst_ghclient and tst_assetview run against FakeGhHub, a scripted hub;
                 tst_codec_* check the asset formats against specs/format/vectors
```

Session flow:
1. Connect and run the handshake. `CONFIG` startup mode: stop with a banner.
2. `EDITOR INFO`: if no RENDER editor has a window, create the RENDERER on the persistent hidden window (`ONAIR`) and wait until it reports a window.
3. `EDITOR CREATE SCENE <id>`. The app checks that the editor has no window yet, so it never takes over another client's editor.
4. Start `obchost` and wait for `VIEW … HWND= X11=`.
5. Embed the view, then send `WINDOW_OPEN_ON_PARENT` and `WINDOW_REPARENT`. A watchdog keeps the
   embedded X11 window mapped (it is re-checked after embedding, on dock show/float/unfloat,
   workspace switches, and every 2 s; a remap is logged as a warning).
6. `SCENE NEW` / `SCENE LOAD`, then set it on the editor's `MAIN_LAYER`; push an undo instance for
   scenes we own; `CURRENT_CAMERA GET` → `EDITED_OBJECTS SET #S*CAMERA<n>`; post-processing on.
7. Read `TREE GET_EX` into the Scene Tree.

On exit (and whenever a scene we own is closed or replaced, e.g. on open-scene or after the
Save-As reload) the app follows the crash-safe order of `engine-command-link.md`, "Closing a
scene and quitting": every step has a request id and waits for its reply —
`EDITOR*N*MAIN_LAYER SET_OBJECT "NULL"` (quit only) → `SCENE CLOSE "#n" DEFAULT` for the scenes
it created or loaded itself → `DATABASE UNLOCK` → `@UNDOREDO*INSTANCE POP` → `MAIN VERSION`
barrier → (quit only) `-1 EDITOR*N WINDOW_CLOSE` + `EDITOR*N GET_WINDOW_INFO` → then `obchost`
`QUIT`. If any reply takes longer than 8 s the rest is skipped and `obchost` is told `PERSIST`
(windows stay alive). It never sends `EDITOR*N CLOSE`, `MAIN EXIT` or `POOLS CLEANUP`, and
never touches the RENDERER (`EDITOR*1`) or its persistent host window.
SIGINT and SIGTERM trigger the same clean shutdown.

## Status (M1)

What works:
- protocol library and tests;
- handshake against the live engine;
- editor creation and window hand-over;
- scene new/load and the scene tree;
- the plugin catalogue, filtered by the scene's render pipeline;
- the dark docking workspace with save and restore.

Known problem: the engine renders the editor, but the frames rarely reach the visible Wine
host window (see `specs/QUESTIONS.md` Q1). Plugin icons from 6998 are unavailable while the
original GUI is connected, because that port accepts one client (Q3).

## Status (M2)

What works, verified against the live asset server 3.1.1 and engine 5.3:
- **Asset server client.** Naming bootstrap with LOCATION_FORWARD, BiDir callbacks and the Receiver listener, login and logoff, users, tree, files, thumbnails, search, HQL, and every write in spec §10.7 with its notifications.
- **Asset View.** Matches the reference layout: tree, type tabs, sort, search, thumbnail grid, filter, status, properties, and live refresh from callbacks.
- **Scenes.** Open from the grid or by drag and drop (shared scenes stay untouched), Save, and Save As into a server folder; the new item appears through the callback refresh.

Not yet: list view with columns, hot folders and location history per type, import/archive, keywords, reference search, a user-settings table shared with the original (Q19), and drops of non-scene assets (M3).

## Status (M3)

Scene Tree editing against the engine (`specs/protocol/scene-tree-commands.md`,
`specs/ui/scene-tree.md`).

**Fixes.**
- `EngineLink` refuses `MAIN EXIT`, `POOLS CLEANUP`, commands that carry an engine `ERROR <…>`
  echo, and NULs (`EngineLink::refusalReason`, unit-tested); `reply::toInt/toHandle/toUuid`
  return nothing for ERROR replies, so they cannot be spliced into locations.
- Names are sent as UTF-8; replies are decoded as UTF-8 with a Latin-1 fallback.
- Fresh engine: RENDERER first (see "Run"); `CONFIG` mode banner.
- Embedded view map watchdog (`specs/arch/render-host.md`, known bug).
- After a scene load: the current camera is edited (`EDITED_OBJECTS SET #S*CAMERA<n>` only for a
  numeric reply); `SET_CAMERA` is never sent to our scene editor.
- Scene Editor post-processing toggle (`SHOW_POSTPROCESSING`), on by default, remembered per
  workspace together with the other view toggles.

**Scene Tree.**
- Model from `TREE GET_EX 1 1 0 1`: path hierarchy, open state, colour labels
  (`CONFIGURATION*TREE_COLORS`), merged rows, `{active lock items…}`, every item kind
  (unknown kinds kept), glued brace groups and double spaces. Re-read (debounced 100 ms) on the
  notifications of spec §2; rows updated in place when the structure is unchanged.
- Rows: expand arrow (synced with `OPEN SET`), label strip, eye/padlock, transformation and
  property icons (engine icons from port 6998 by plugin id or object, e.g. `GEOM*#g`; own SVGs
  otherwise), "+" (Plug-in Overlay), name; hidden subtrees dimmed; selected rows light blue.
- Editing with the spec's exact sequences and undo brackets: create (toolbar, Ctrl+Insert,
  sub-container, dragged new-container button), rename (F2/double-click, Enter commits, focus loss
  cancels, '#' numbering for several), move/reorder/reparent with TOP/BOTTOM/RIGHT drop
  indicators, Ctrl-drop copy, Alt-drop keep-world move, copy/cut/paste, delete (Ctrl+Delete,
  context menu, trash), group/ungroup, merge/split, show/hide, lock/unlock, expand/collapse all
  and per subtree, property icon drag (copy) and trash (delete).
- Drops: plugins, built-ins and material definitions from the Plugins panel and the Plug-in
  Overlay (Favorites, Recently Used, search, arrow keys); Asset View images onto a row
  (image-Phong) or empty space (new container with Rect, scaled to the image); scenes open; plugins
  dropped onto the render view use `EDITOR*N DROP` (throttled) / `DROP -1 -1 ""` / `UNPROJECT`.
- Selection both ways: `EDITED_OBJECTS SET` (primary first); engine picks `EDIT_CONTAINER` /
  `EDIT_NONE` / `REBUILD_SCENETREE_AND_EDIT_CONTAINER` select and reveal rows; "N sel." with
  eye/lock in the Container panel.
- Undo/redo buttons (labels in the tooltips) and Ctrl+Z / Ctrl+Y; search bar (Ctrl+F) with
  match-case / whole-name / regex and next/previous/first/last/all.
- Multi-client: undo instances only for our own scenes and never while another GUI has editor
  windows; shared scenes are never closed or locked.

Open points are in `specs/QUESTIONS.md` (Q22–Q29), among them an engine hang seen after the
first M3 session ended (Q22) and the mitigations taken.

## Status (M4)

Property editors (`specs/protocol/property-commands.md`, `specs/ui/property-editors.md`).

**Common.**
- Widget kit: numeric fields drag the value (step 1, Ctrl 0.1, Shift+Ctrl 0.01, Alt 10,
  Shift+Alt 100 per 4 px), take typed expressions (`5+3*12`, `,` accepted), step with the arrows
  and with the wheel only when focused, show `-` for mixed multi-selection values; labels turn
  blue when a value differs from its default and reset it on click (group labels reset X/Y/Z);
  colour wells with live preview (OK commits, Cancel restores inside the same bracket);
  segmented buttons, dropdowns, collapsible sections (state remembered), asset slots (images and
  fonts from the Asset View, containers from the Scene Tree; right-click Clear).
- Wire forms: C-locale numbers, enum names only (plugin RADIO by index), engine colours 0..1,
  byte colours 0..255 with four values, raw strings verbatim (bare `SET` clears), container
  names sanitised, `CENTER` per axis only, the inverted `ALPHA*ACTIVE` read.
- Undo: one REMEMBER bracket per gesture listing one location per selected container, opened at
  the first real change (no empty brackets), drags coalesced to ≤ 30 SETs/s, re-read at gesture
  end; push buttons are INVOKEd without a bracket.
- Refresh: after our brackets and undo/redo (reply locations), `UNDO_REDO UPDATE`,
  `ICON_CHANGED`, `CONTAINER_EDITOR TRANSFORMATION` / `GUI_REBUILD_CONTAINER`, animator ticks
  (≤ 10/s), and a 500 ms poll while the window is active (big editors every 2 s; never while a
  field is being edited). Fields the engine reports missing are hidden.

**Editors.** Container tab with "N sel.", eye/lock, an icon column in `DATA_EX` order with
on/off dots and the active editor framed; Transformation (Parent/Local/World, Absolute/Relative,
± 45° rotation buttons, S/L/P scaling lock, pivot snap buttons from `BOUNDING_BOX`, rotation
order, container name and colour label, container info); Box Transformation; Alpha; Key; Expert
(V4 and classic); classic Material; Phong and PBR materials with image slots, sampler fields,
texture coordinates and material settings; classic Texture; V4 Light (type change = one
`LIGHT CREATE` step, inner ≤ outer cone); Viz Engine Text and classic Text; generated plugin
pages for every descriptor type (FLOAT, INT, BOOL, COLOR, RADIO, STRING, TEXT, INFO, PUSHBUTTON,
CONTAINER, IMAGE, FONT, FILE, LIST, DROPDOWN, SLIDER_FLOAT; others shown as unsupported), with
SHOW/ENABLED/UPDATE flags and `DYNAMIC_PARAMETER` lists. Camera tab (16 rows: name, lock,
control, visibility, view, copy/paste; click = current camera; one expanded camera with
transform, tracking slots and lens). Light tab (8 rows from `LIGHT*DATA`; expanded light with
colour, transformation, GI, shadow, spot). Scene tab (Global Settings, Rendering with post
processing, Real Time GI). Media: placeholder.

**Fixes.** `LIGHT` from the Plugins panel / overlay is created with
`#c*LIGHT CREATE DirectionalLight` (Q24 answer); the classic texture icon's property is
`TEXTURE` for delete and copy (Q25); the self-test's `EDITED_OBJECTS` check accepts the camera
handle the engine returns (M4-I1).

Not in M4: per-format values, Screen Transformations, stereo, depth of
field, the JavaScript plugin GUIs (a generated page is shown instead), font assignment (M4-G6).
Open points: `specs/QUESTIONS.md`, M4.

## Status (M5)

Stage and animation editors (`specs/protocol/animation-commands.md`, `specs/ui/stage-editor.md`).
OBC draws its own Stage (M5-Q1); it never creates or hosts an engine `DOPESHEET` editor.

**Stage dock.**
- Stage tree: directors (nested, "∞" for infinite ones, the active director in bold), actors
  (containers, cameras, scene lights, scene), sub-objects (Alpha, Expert, geometry plugin, V4
  light) and channels; expand/collapse (Alt = branch), expand/collapse all; empty channels hidden
  unless "Show Empty Channels" (gear menu); action channels read-only.
- Dopesheet: director bars with stop / tag / pause / local stop / next scene marks, actor bars,
  keys (unlocked position keys half height, keys without a known handle dimmed and read-only),
  connecting bars between differing keys, loop / swing continuation bars, the red time marker,
  grid; click = seek, drag on the ruler / empty area = scrub (≤ 30 Hz), click / Ctrl+click /
  Shift- or R-drag rubber band to select keys, drag keys (snapped; C = copy; Esc cancels; one
  bracket), drag a director bar = offset, drag an event = its time, P+click = stop, wheel = zoom
  (1.25 per notch), middle-drag = pan, info tooltips.
- Spline editor: the value curves of the selected channel (current spline 1/2/3, others at
  50 %), handles of selected keys, drag keys (time + value, Shift = one axis), drag handle ends
  (one "Keyframe Handles" bracket, ≤ 30 Hz), INS+click inserts a key, D resets handles, value
  zoom (Ctrl+wheel, A/S). The curve shape is OBC's mapping; it matched the engine's evaluation
  exactly for default handles (M5-Q8).
- Top bar: add key at the marker (selected channels), delete keys, add / delete stops, the five
  interpolation presets, key-name search, settings. Bottom bar: seconds / frames / fields,
  zoom to standard / whole spline, spline 1/2/3, info, grid, snap, grid width, object editor.
- Context menus: director (rename, delete with confirmation, copy, add sub-director, move
  under / after, currentCamera channel, add stop / tag at the marker, properties), actor (delete
  actor, create Transformation / Container / Alpha / Expert / Light / MaterialDefinition /
  camera channels with two keys), channel (delete channel = its keys, select all keys), keys
  (delete, copy, paste at the marker, interpolation).
- Object editor: director (name, offset, length, timeline, direction, auto start, system time,
  start/stop/continue), actor offset, channel (swing / loop in and out, counts, infinite, loop
  from zero, closed path, auto rearrange, speed manual / linear, path handle modes, integer
  interpolation), key frame (name, time with timecode and previous / next, values per class,
  path / speed / value handles), event (name, time, type, pause length, direction).
- Keyboard: Del, Ctrl+C / Ctrl+V, Enter / Shift+Enter (play), Space (stop / continue), ← / →
  (5 fields, Ctrl 1, Alt 1 s), Home / End (+Ctrl moves the marker), M, Z/Y/X, F2, Tab, Ctrl+G,
  Ctrl+I, Ctrl+8/9/0, Ctrl+1/2/3/4, Ctrl+F.

**Playback bar** (Scene Editor): Director popup (tree, All, Play/Stop/Continue), Lock Selection,
Reverse, Go to start, Start, Stop, Continue, Go to end, previous / next key of the selected
container, jump −/+, the frame field (type to seek, drag to scrub), Create Keyframe (Set Key in
a `#S*STAGE` bracket, Advance), jump amount. Director-level commands only; while playing,
`#d*STATUS GET` every 50 ms (a tick is skipped while a batch is out), every 500 ms when idle.

**Key buttons** on every animatable field of the M4 editors (Transformation, Alpha, Expert line
width, classic material, Phong/PBR colours and intensities, V4 light, camera, scene light) and on
FLOAT / SLIDER_FLOAT / INT / RADIO / BOOL / COLOR plugin parameters: hollow grey = not animated,
hollow blue = animated, filled = keyed at the marker, half = partly keyed, faded = animated only
in another director, orange = unkeyed change. Click = set key (creates the channel in the active
director if needed: CREATE_ANIMATION_CHANNEL only after a by-name lookup confirmed there is none;
plugins through `CHANNEL_FORCED`), Shift+click = delete key, right-click = previous / next key,
show in Stage, delete animation. They can be hidden (Stage gear menu).

Not in M5: tween (T), director scaling by its edges, group / ungroup, Director popup slots, tree
drag and drop (move / copy is in the director menu), action channel creation (M5-Q3), split
channels, clip / live / audio tracks, the Ctrl / Shift single / mirror handle drag overrides.
Keys of sub-director channels are read-only (no handle known, M5-I1).
Open points: `specs/QUESTIONS.md`, M5.

## Status (M6)

The rest of the editor (`specs/protocol/editor-commands-m6.md`, `specs/ui/editor-m6.md`).

- **Hazards.** `EngineLink` also refuses mode switches (`MAIN SWITCH_*`, `MAIN ON_AIR`), `MAIN RESTART`,
  post mode and `RENDER_TO_DISK RECORD/STOP`, `CONFIGURATION SAVE/LOAD/RESET`, every
  `CONFIGURATION*… SET` off the whitelist (import / archive path aliases, default import path and type),
  engine-side asset deletes, engine asset-server session changes, `<POOL> PREVIEW` and
  `@UNDOREDO*ENABLED SET`.
- **Undo / History.** History dock (Start + one row per step, redo tail in italics; click / arrow keys jump
  with `@UNDOREDO*STACK GOTO`; Clear History, Copy Label; 1 s poll while visible); Edit menu with the
  next undo / redo labels. One undo instance per scene: a switch PUSHes (history kept), close and
  revert POP.
- **Scenes.** File menu (New Ctrl+N, Open Scene… Ctrl+Shift+O, Recent Scenes, Save, Save As, Revert to
  Saved, Close Ctrl+W, Import F8, Archive F9). Several scenes in memory with the Open Scenes combo at the
  top of the Scene Tree; "Unsaved Scene" prompt (Save / Ignore / Discard / Cancel; one per scene on quit
  with Save All / Discard All); dirty `*` in the titles and a dot on the Save button (`SCENE IS_CHANGED`
  polled every 2 s and after edits); revert = `RELOAD` + `MARK_UNCHANGED` + fresh history; lock check
  before opening (another user's lock or check-out: read-only open, Save disabled); Asset View
  "Create New Scene…".
- **Copy / paste** across open scenes (the clipboard keeps its source scene; empty scenes get the
  helper-container paste), Duplicate (Ctrl+D), Paste in the empty tree area.
- **VizScript editor** dock: Container / Scene script tabs, line numbers, tracepoint gutter, syntax
  highlighting from `KEYWORDS` / `SYMBOLS`, completion, find / replace, F5 / F6 comment, Compile and
  Run (Ctrl+R) / Check / Stop / Revert, error line and column, Functions / Callbacks / Symbols / Debug
  (tracepoint hits) / Help (local script reference), script parameters as a generated page. Add Script
  from the tree's context menu; compile / stop all scripts from the tree toolbar.
- **Subscenes.** Subscene dock: drop a scene, Group / Ungroup, Save to Database (unlocking the
  containers first), Re-establish, formats, the subscene's containers read-only, Open Scene.
- **Scene Overview** dock, **Import** dialog (images and geometry, conflict dialog, path aliases),
  **Archive** dialog (export by drag or Asset View selection; view and import "as is" with an existence
  check per item), **Configuration** dialog (read-only except the whitelist, which asks before writing),
  **Post** and **On Air** information pages (reads only).

Not in M6 and other deviations: `specs/QUESTIONS.md`, "M6 (implementation side)".

## Status (phase 2, codecs)

The asset-format library and tool (`src/codec/`, `tools/obccodec/`); the editor does not use them yet.

Results of `obccodec verify` (2026-10-18):

| sample set | files | framed units: parse / element round trip | container round trip | scenes: decode → encode identical |
|---|---|---|---|---|
| `specs/format/vectors` | 18 blobs, 4 archives | 145 / 145 | 18 of 18 blobs, 4 of 4 archives | 15 of 15 |
| corpus (private) | 201 blobs | 1203 / 1203 | 201 of 201 | 189 of 189 |
| store copy (private) | 1325 blobs, 3 archives | 6320 / 6320 (191 with legacy endings) | 1325 of 1325, 3 of 3 | 335 of 335 |
| our exports (private) | 16 archives | 144 / 144 | 16 of 16 | 14 of 14 |
| the user's 30 archives (read in place, read-only) | 30 archives, 1223 items | 5867 / 5867 (182 with legacy endings) | 30 of 30 rebuilt from records | 267 of 267 |

- Every archive header checksum matches; every blob or item checksum without references matches
  (the 899 that differ all reference other assets, C-V1).
- 46 images use pixel formats outside AD§2.2 (`0x1906`, `0x190A`, `0x8042`, `0x8054`): decoded,
  pixels kept, not converted to QImage (QUESTIONS.md C-I2).
- Live check against engine 5.3: `cv_ct_c4` decoded, container renamed, another moved to
  11 22 33 in both transformation copies, new uuid and name, packed by `obccodec pack` into
  `/vizartist-qt-test`; `ARCHIVE OPEN` listed exactly that item, `ARCHIVE IMPORT` stored it, and
  `SCENE LOAD` + `TREE GET_EX` + `TRANSFORMATION*POSITION GET` showed the new name and position.
  The scene was closed with a request id and the asset deleted afterwards.

Not done: writing new blobs to the asset server (only archives), fonts beyond the element level,
images in other pixel formats and DXT decoding, editor integration.

## Status (phase 2, OBC Renderer R1)

The OBC Renderer library and tool (`src/render/`, `tools/obcrender/`), following `specs/render/`;
the editor does not use it yet. All numbers below are offscreen renders on 2026-10-19 (OpenGL
4.6 core under the offscreen platform and Vulkan through xcb give the same pass/fail table).

Numeric vectors (`tst_render_eval`, no GPU):

| vectors | result |
|---|---|
| `camera.json`, 19 cases | every marker within 0.0002 px of the engine's bound (tolerance 0.5 px) |
| `transform.json`, 13 cases | every child within 0.001 units (all six rotation orders, centre, negative scaling) |
| `animation.json`, 22 cases | 21 within the RA§5 tolerances (float / rotation / scaling ≤ 0.00002, paths ≤ 0.003 units, bool exact); `an_rot2_weights` off by 12° (handle bias, R-A1) |
| `geometry.json`, 118 cases (51 parameter sets) | counts and bounding boxes exact for the 43 sets with a specified layout; 8 reported only: Cylinder3 default and bevelled, Filecard (counts and boxes match, layout fitted), Cube rounded bevel, Cylinder bevel, faceted Cone, Pointer (boxes exact, counts differ), rounded-tip Cone (tip not rounded) |
| `lighting.json`, 8 cases | every sample within ±1/255 (classic lit, unlit, V4 unlit) |

Frames of `specs/render/vectors/manifest-probes.json` (`tst_render_probes`, README §6 tolerances,
edge bands from the per-item id image): **52 of 54 pass** — camera 5/5, scene graph 8/8,
geometry 18/19, materials/lighting 6/6, textures 5/5, animation 5/5, V4 5/6. The two expected
failures: `geo_cyl3_user_t` (Cylinder3 texture coordinates, R-I10) and `m4_pbr_dir` (PBR is out of
R1). The 7 `_w` probes are drawn with the wireframe mode forced (R-I1). `cam_ortho_frustum` passes
the metric but draws through the stored frustum, not the one the engine used (R-C2).

Opt-in private reference set (`OBC_RENDER_REFS`): 232 of 263 probe frames pass (camera 19/19,
scene graph 33/33, materials/lighting 24/24, animation 5/5, textures 19/20, V4 16/18, geometry
111/132, text 5/12); the user's 11 scenes: 2 pass — the others need images from the user's store,
2DRibbon / MultiPanel, function plugins, PBR and post effects (`postfx.md` §3; reported as
"approximate").

Not done: PBR / IBL / post effects, merged geometry (kind 0) and vector shapes (kind 6),
2DRibbon and other plugins outside RP (2DRibbon: see plugins B1 below), classic texture mappings other than LINEAR / VERTEX, the
Expert / key / mask properties, V4 light types, fonts from font assets, the editor preview dock
(QUESTIONS.md R-I19).

## Status (phase 2, OBC Renderer R2a: the V4 look, direct lighting)

`specs/render/v4/` milestone R2a (2026-10-21): the V4 output encoding moved to a GPU pass (`shaders/output.frag`:
the resolved RGBA16F frame → the snapshot's bytes through the same table the CPU read-back used, so the
offscreen renderer, the native view and the program output stay bit-identical; `GLOBALS*GAMMA_CORRECTION`
and the colour limits apply there), PBR direct lighting (Lambert + GGX, Smith in the Schlick-GGX form,
F0 = metallic × base, the measured residual dielectric lobe) and Phong (ambient + Lambert + normalised
Blinn) with directional, point and spot V4 lights (`v4/lights.md`), the texture slots (colour, normal,
roughness, metallic, ambient occlusion, emissive; Phong ambient / diffuse / specular / emissive), emissive
and unlit, and the file form of the lit-material and light parameters in the native backend (`CmdMaterial`,
`specs/format/scene-data.md` §9.6, §11.2). V3 frames are byte-identical to R1 on OpenGL and Vulkan.

Gate (`v4/testing.md` §3.1, `obcrender r2-probes`, `tst_render_v4a` on OpenGL and Vulkan): phong_diff 14/14,
phong_spec 9/9, phong2 3/5, pbr_dir 8/10, pbr_diel 4/4, tex 3/3, lights_plane 13/13, ptsp 13/13 — 67 of 71
frames; the four others are `phong2_env` / `phong2_unlit` (the PBR rectangle shows the environment, R2c) and
`pbr_dir_d_black` / `pbr_dir_graz` (2–4 pixels of the 2-px dielectric highlight over the 8/255 maximum; means
0.6 and 0.17/255). The sphere fits of `v4/materials.md` §1 on our frames agree with the fits on the reference
frames within 0.5 %. Open items and choices: `specs/QUESTIONS.md`, "Implementation notes R2a".

## Status (phase 2, plugins B1)

The plugin host and the 15 batch-1 plugins in `src/render/` (`specs/plugins/`), on 2026-10-19:

| check | result |
|---|---|
| declared parameters vs `descriptors.json` | all 15 classes: names, labels, kinds, defaults, ranges, items |
| numeric probe sets (`vectors/numeric`, 32 sets, V4 and V3) | 4 647 checks within PL§4 (positions 0.01, scalings 0.0001, flags / texts exact, counts exact, boxes 0.01); the 6 failing checks are the ones the spec lists open: Justifier `edges` 0 under rotation (19.958 vs 20, V4 + V3, position and world position) and the 2DRibbon Filled Area counts (282 / 1 vs 132 / 19) |
| vector frames (47, V4, after their cases, plugins live) | 47 / 47 pass (flat ≥ 99 % within 3/255; the counter frame lit: MAE 1.87) |
| saved probe scenes, "as saved" and live, against their last frame | all pass except `tbg_noggi` (the scene was saved after TextBG updated again, QUESTIONS.md PL-I6) |
| private set (`OBC_PLUGIN_REFS`) | 60 / 60 full-size frames pass; 4 886 checks, 77 differ: the never-rebuilt CircleArrange run `carr` (68), the first HideOnEmpty run `hoe` (3), and the 6 open checks above |

The 2DRibbon curve is fitted exactly (natural cubic spline, uniform parameter; QUESTIONS.md
PL-I3); classic shader maths stays a documented guess (V3 frames cannot be taken, PL-Q1).
Census expectation (`specs/plugins/census.md` §3.2, the user's 337 scenes are not in this
repository): with batch 1 the plugin-free scenes go from 224 → 312 as loaded, 157 → 310 animated
and 88 → 303 live; of these the 63 scenes with classic shaders remain "approximate" (inferred
maths), as do scenes with TextBG PARENT targets and system-font text measurements.
`obcrender plugin-report <dir>` counts them on a scene directory.

Performance (`obcrender bench`, 1920 × 1080, plugins live, Vulkan on an RTX A4000, 300 frames;
frame = evaluate + GPU frame, ms mean / p95 / max): every probe scene of `specs/render/vectors`,
`specs/plugins/vectors` and the private plugin set renders in ≤ 1.8 / 6.2 / 6.4 (the animated
counter, re-rasterizing its text each frame); stress copies (`--replicate`): 501 ribbons (85 k
vertices) 9.9 / 10.7 / 18.4, 1 005 Autofollow followers 9.7 / 17.0 / 24.2, 1 206 Grid items
4.2 / 4.8 / 10.3, 301 textured V4 quads 13.5 / 17.5 / 24.3 (GPU-bound overdraw at 8 × MSAA),
51 animated counters 1.4 / 4.4 / 10.0.

## Status (phase 2, GH client)

Our own Graphic Hub client, following `specs/protocol/gh-corba-write.md` (W§n) and the
"[Corrected 2026-10-19]" points of `gh-corba.md`. Editor UI integration is a later milestone.

- **Signatures** (W§1): `Login` (two u16), `ReadFileData` / `WriteFileData` (fragment index,
  framed flag), `GetFileOriginalChecksum` (octet sequence), folder/project pools (mask + size),
  `GetSelectedFilePool` (+ u16), `_v2`, `GetServerVersion(_v2)`, `Logoff`, `CheckOut/In`. Strings
  are sent as UTF-8 and read as UTF-8 with a Latin-1 fallback (W§10); names up to 255 bytes. A
  request whose values do not match its signature is never sent.
- **Reads** (W§3, §4.1): `readFile` (units, attributes, fragments until -3, references, optional
  header and links, cross-checked with `GetTotalByteCount`), `readAssetClosure`, `fileLinks`,
  checksums, modified user, referenced-by counts (mask 0x8000), object types. File sequences run
  one at a time per client and always close what they opened.
- **Writes** (W§5): `createFile` (existence check, client id, attributes, 51 200-byte fragments,
  references in list-2 order, `CloseFile`, `SendUpdateInFolder(256)`; on an error the partial file
  is closed and its only link removed), `overwriteFile` (own lock taken and released if not held,
  stored `VERSION` read and updated, `OpenFileTruncate`, retried once, `SendUpdateInFile(512)`).
  `GhAssetStore` stores and overwrites obccodec items with the W§5.4 `VERSION` records.
- **Locks** (W§6): own-lock set, `listOwnLocks` (`GetNextLockFileID`); `unlockFile` only for locks
  this session took and the hub still lists as its own.
- **Deletes** (W§7): `planDelete` / `executeDelete` / `deleteFileGuarded` with the referenced-by,
  lock and check-out pre-checks, *all links* (selected folder last) and *references* (fixpoint
  over the selection); each file is checked again right before its links go. `deleteFile` (Asset
  View) now runs the same checks. `KillFile` only through `killFileGuarded`, refused for used files.
- **Links, keywords** (W§4.2, §8): `linkFile`, keyword list / add / rename / delete, file keyword
  lists, `SendUpdateInKeywordCollection` (the hub relays it as `UpdateInKeywordCollection`).
- **Session** (W§9): `Logoff` verified; opt-in auto-reconnect (naming + login again, own locks
  re-taken for up to 4 min while the dead session still holds them, `reconnected()` /
  `lockLost()`); a liveness round trip after 150 s without a hub `Ping`.
- **Tests**: `tst_ghvectors` replays every vector 000–141 (requests re-encode byte-identical,
  replies and exceptions decode; G§6 summaries checked with the G§6 reading), `tst_ghfiles` runs
  the create / read / overwrite / lock / delete / link / keyword / closure / reconnect sequences
  and the codec bridge against the fake hub with an in-memory file store, `tst_cdr` the UTF-8
  strings. No live hub needed.
- **Live** (2026-10-19, hub 3.1.1, engine 5.3): every scene of `/obc-v4` with its closure (19
  files up to 100 MB, 82 MB images in one call sequence) read; units byte-identical to the
  store's blobs, `obccodec verify` all OK. Codec-built image, material, geometry and scene
  (3 references) created in `/vizartist-qt-test`, read back identical, overwritten three times
  (events 113/109/114 and the relays as in W§13; a dropped reference also leaves the referenced
  file's referenced-by list), locks, links (UTF-8 link name), delete pre-checks and keywords as specified; the engine
  loaded a fresh and an overwritten client-written scene (`SCENE LOAD`, all references loaded)
  and found a scene by a UTF-8 path. Open points: `specs/QUESTIONS.md`, "Phase 2 GH client
  (implementation side)".

## Status (phase 2, editor integration I1)

The editor runs on either backend (README "Backends"); `specs/native/` is the contract.
- **Backend interface** (`src/engine/CommandBackend`): `EngineLink` / `VizEngineBackend` (all
  engine-only paths: renderer, obchost, window commands, crash-safe teardown, 6998 icons, Wine paths,
  bulk-update guard) and `native::NativeBackend` (in process, NB§1.2 ordering, pushed dirty and
  director state). No licence read anywhere (G1); the start-up scene is closed when replaced unless
  the user edited it (G2, checked live on the engine: no empty scene left behind).
- **Native backend** (`src/native`, library `obcnative`): the command language over a COW scene
  runtime built on obccodec SceneData (handles, tree, properties, materials, lights, cameras,
  stage with directors / channels / keys / events, camera and scene-light animation actors, undo
  with brackets and tree operations), persistence through the editor's hub session (load, reload,
  save, save as, locks, `VERSION` records, content flags), `.via` archives with the NP§5.3 import
  checks, image import, the view commands (NC§24), CPU picking and unprojection, the publisher of
  view deltas. Script commands: see Status (phase 2, VizScript).
- **Native view** (`src/nativeview`): a render thread with its own swapchain (2 frames in flight),
  worker-built mirrors, in-place deltas, overlays in a separate pass, gizmo / picking / navigation /
  drops through the backend. The renderer split (`render::SceneRenderer`) keeps `OffscreenRenderer`
  byte-identical; all 54 probe frames through the view path equal the offscreen frames (52/54 pass,
  as offscreen).
- **Differential harness** (`tests/NativeScriptRunner`, `tests/BlobCompare`): offline, all 10 corpus
  scripts and all 7 corpus blobs match the engine recordings; live (2026-10-19, `OBC_DIFF_LIVE=1`)
  every script against engine 5.3 and natively with the same inputs: 0 differences.
- **Self-tests on the native backend**: tree 30/30, property 81/81, animation 46/46, M6 61/61 (SKIP:
  VizScript, OBJ import, subscene ungroup; VizScript checks pass since phase 2 VizScript).
- **Benchmark** (`obcnative-bench --backend`, real editor traffic, 1920 × 1080, Vulkan, vsync on, 10 s
  per phase): NB-1 meets A6 in P1–P4 (0 missed vsyncs, edit-to-photon p99 ≤ 18 ms, GET p99 ≤ 1.2 ms).
  The generated NB-2 (3000 containers, 20 looping directors, 600 channels, 60 function plugins) and
  NB-3 hold 60 fps at p50 but miss 2–12 vsyncs per 600 frames, with render-thread CPU p99 12–21 ms;
  A6 is not met for them yet (open: per-delta plugin reload, director-stop rebuilds; see
  `specs/QUESTIONS.md` I1-10).

## Status (phase 2, VizScript)

`specs/script/` is the contract (milestone S1; acceptance A1–A17, deviations D1–D6).
- **Interpreter** (`src/script`, library `obcscript`, namespace `obc::vs`, Qt Core only): line
  lexer with the engine's token boundaries, a single-pass compiler (parse, resolve, type check;
  errors at the engine's positions with its messages) to a typed, slot-resolved tree, lowered to
  register bytecode (`Bytecode.*`: unboxed Integer / Double / Boolean registers, jumps, folded
  literals, direct property slots on the model, the tree as the reference: `OBC_SCRIPT_TREE=1`).
  Refcounted copy-on-write values, a fixed value stack, call-depth stop at 200, watchdog (D1).
  Binding tables generated from the public reference (`src/script/data/gensigs.py` →
  `builtins.sig`); value types, `SharedMemory`, `Json`, `StringMap`, `DateTime`, `Matrix` in
  obcscript, the engine classes in `src/native/ScriptObjects.cpp`. Formatting rules F-CSTR /
  F-CAT / map escapes, MSVC NaN spellings, C locale. Holders with the same source share one
  compiled program.
- **Host** (`script/Host`): holders and instances, compile / COMPILE_ALL / load orders, all
  callbacks, parameters (clamping, change callbacks, animated parameters), INVOKE, dynamic calls,
  shared maps with change callbacks, editor tables (KEYWORDS, SYMBOLS, GETCALLBACKS, FUNCTIONS, DATA).
- **Native backend** (`native/ScriptBridge`): the VC rows, persistence (holders, `06B1`, run and
  "compiled" flags, byte-identical round trip), the per-field logic tick (VR§6.1) on a field-rate
  timer while the shown scene has scripts with `OnExecPerField` or parameters, script channels
  (`SCRIPT*INSTANCE` animation), `SendCommand` in process, sandbox (D2). Script value writes
  (transformation, alpha, numeric geometry parameters) reach the view as compact value deltas.
- **Results** (2026-10-19, lizard, gcc RelWithDebInfo): probes 422/422 (q16 = D3, compile only);
  case corpus: the 10 recorded sessions (all 15 cases) and 2 own live checks, 0 differing
  replies, blobs s01/s02 identical field by field; census (A8) 97 scenes / 2574 scripts / 21
  distinct sources: 0 compile failures, statuses and script state byte-identical after a native save,
  6682 load-time values against the engine's read-only recording of 12 user scenes, 0 differences;
  A7 live: the engine loads a native save with the same statuses, parameters and callbacks;
  A10: all nine VR§8.5 rows and both compile targets met; A13: scripts add ≤ 2.4 ms to the largest
  user scene's load; A14 / A15 / A17 unit tests; A16: `--m6-selftest` on the native backend passes
  every script check. A11: NS-1 logic tick p50 0.6–0.7 ms, p99 1.0–1.9 ms, max ≤ 3.1 ms at 50 and
  60 fields/s on a loaded desktop (the process asks for node-local memory, which keeps the
  kernel's NUMA balancing off the interpreter's pages: `NativeBackend::preferLocalMemory`); A12 with
  NS-1 playing: offscreen frame p99 ≤ 11.5 ms, on screen 0 missed vsyncs.
  Open items: `specs/QUESTIONS.md` "Phase 2 VizScript (implementation side)".

## Status (phase 2, video output O1)

`specs/output/` is the contract (milestone O1 of O1–O6; acceptance A1–A8, A12, A13, A15, A17
window). Open items and choices: `specs/QUESTIONS.md` "Phase 2 video output (implementation side)".
- **`obc-renderer`** (`src/renderer`, no Qt Widgets): the native interpreter (`obcnative` +
  `obcscript`) with its asset store (hub login, or `--asset-dir`), the program channel, the 6100
  server, window outputs, configuration file + command line, headless mode, logging with a
  statistics line, SIGTERM/SIGINT (clean stop within 5 s) and SIGHUP (output sections re-applied),
  benchmark mode. Runs without the editor and without Wine.
- **`obcserver`** (`src/server`, Qt Core + Network): framing of PO§2 (`Framing.*`, byte for byte
  as the engine's vectors), sockets on an I/O thread, round-robin execution on the control thread
  (64 commands / 1 ms per client and pass), per-client reply order, asynchronous commands that
  park only their client, back-pressure, connection limit and allow list, id-0 broadcasts (off on
  6100, on for a GUI-channel server: the same core will serve 6999 after the editor/engine split).
  It knows nothing about rendering: a `CommandExecutor` gives the commands their meaning.
- **`obcprogram`** (`src/program`): `ProgramChannel` (render thread, internal clock or a window's
  vblank, three layers, compose pass, output interface of OO§1 with read-back rings, the capture
  consumer, frame tags, statistics ring), `LayerRenderer` (worker-built mirrors, readiness
  warm-up, CUE adoption, evaluation of the next tick on a worker), `ProgramController` (the
  `external` profile and the PO§4 phase-1 commands on the interpreter, layer aliases, hub-path
  scene references, logic ticks driven by the program clock), `ProgramClock` (exact tick times,
  sleep + spin, skip rule, PLL).
- **`obcoutput`** (`src/output`): the window output (windowed / full screen on a chosen monitor,
  1:1 / fit / stretch, key preview, Ctrl+F, closing hides; master with vsync or non-blocking).
- The program frame is composed on the GPU from the layer images with the 8-bit encode of
  `OffscreenRenderer` (a 65536-entry table indexed by the half-float bits) and integer
  premultiplied "over", so it equals the offscreen image bit for bit.
- **Results** (2026-10-20, lizard, gcc RelWithDebInfo). A2: all 23 framing cases byte for byte
  (stub executor and the real controller), plus the OBC-only cases. A3: o01 equals the engine's
  reads (empty program, 44 rows) and its recording (scene on the main layer, 39 rows; one
  contradictory row, QUESTIONS O-I3); every phase-1 row of PO§4 checked; o02–o05 by their hints
  and frame tags. A4: 10 000-command flood + 32 pipelining clients + 1 000 connect/disconnect
  cycles + 32 kB garbage: every client gets exactly its replies in order, `MAIN VERSION` p99
  14 ms while flooded, 0 program frames dropped. A5/A6: text and layer changes land in exactly the
  tagged frame; three layers composite; a layer cleared while another animates shows no black or
  mixed frame. A12: all 45 non-wireframe R1 probe frames are bit-identical to `OffscreenRenderer`
  through the program channel; three layers equal the CPU composition. A13: killed clients, 32 kB
  without NUL, NUL storms, binary junk: no crash, program frames unaffected. A15: configuration
  tests. A17 (window): the window's own swapchain image in 1:1 equals the program frame bit for
  bit (real Vulkan window under a private virtual KWin; the offscreen variant checks the
  composite pass on OpenGL).
  **A7 (1080p60, 10 min each, full-screen window on a virtual 1920 × 1080 KWin output, internal
  clock):** NB-1 interval p99 16.68 ms, max 17.73 ms, 0 dropped, render CPU p99 1.25 ms → PASS.
  NS-1 p99 16.68 / max 17.75 ms, 0 dropped, CPU p99 7.2 ms, **1 late logic tick** in 36 000 →
  gate missed on that single tick. NB-2 p99 18.36 / max 20.09 ms, 0 dropped, 0 late, CPU p99
  16.9 ms → the p99 and CPU gates are missed (render-thread CPU is the limit: mesh / plugin
  evaluation of 3 000 containers, QUESTIONS O-I8). NB-3 p99 16.68 / max 16.74 ms, 0 dropped,
  CPU p99 12.0 ms → interval gate met, CPU gate missed. **A8** (NB-1, 120 s): 1080p50 p99 20.01 /
  max 20.05 ms, 1080p59.94 p99 16.72 / max 16.86 ms, 1080i50 (field rate) p99 20.02 / max
  20.06 ms, 0 dropped → PASS. The virtual compositor's own present cadence is not a vblank;
  the window-clock path (`clock = window:…`) was exercised (master election, PLL, demotion on
  refresh mismatch) but not benchmarked on a real 60.00 Hz monitor (the user's monitors run at
  59.95 Hz and must not be taken over by tests).

```sh
# headless, scenes from a folder of .vdb closures, a scene on the main layer, playing
./build/obc-renderer --headless --port 16100 --asset-dir /path/to/vdbs \
    --load 'main:<6DB62A1C-1186-6F46-8ACA0F20266B1FDB>' --start
# a window (or --fullscreen=DP-3) at 1080p60 with the hub as asset source
OBC_GH_PASSWORD=… ./build/obc-renderer --format 1080P_6000_SMPTE424M --fullscreen=DP-3 --hub Admin@127.0.0.1
./build/obc-renderer --print-config            # the effective configuration (file + command line + defaults)
./build/obc-renderer --help-config             # every key with its default
./build/obc-renderer --list-monitors           # connector names, sizes, refresh rates
```

Command line (OO§6.2; every option overrides the file): `--config <file>`, `--instance <n>`,
`--set <section.key>=<value>`, `--port`, `--listen`, `--format`, `--clock auto|internal|window:<id>`,
`--window[=<monitor>]`, `--fullscreen[=<monitor>]`, `--no-outputs`, `--hub <user>@<host>[:<port>][/<server>]`,
`--offline`, `--asset-dir`, `--load <layer>:<scene>`, `--start`, `--headless`, `--log-level`,
`--log-file`, `--stats`, `--print-config`, `--help-config`, `--list-formats`, `--list-monitors`,
`--version`, `--help`; `--ndi`, `--srt`, `--rtmp`, `--list-encoders`, `--check-ndi` are accepted and
report their milestone (O3 / O4). Exit codes: 0 clean, 2 configuration, 3 port, 4 GPU, 5 hub login.

Configuration (`~/.config/Integra/obc-renderer.conf`, INI; `obc-renderer-<n>.conf` with `--instance`):

```ini
[program]
format = 1080P_6000_SMPTE424M      ; OO§2.1 identifiers, FULLSCREEN <rate>
clock = auto                       ; auto | internal | window:<id>
load.main = SCENE*project/folder/scene
[communication]
port = 6100                        ; never 6100 on a machine whose Viz Engine listens there
allowExit = false
log = errors                       ; off | errors | all (every command with client, id, duration)
[hub]
host = 127.0.0.1                   ; password: OBC_GH_PASSWORD or hub.passwordFile (mode 600)
[output.window1]
type = window
monitor = DP-3                     ; connector, 0-based index or primary
fullscreen = true
scale = fit                        ; fit | 1:1 | stretch
```

Headless (`--headless` or no display) uses the `offscreen` platform; Qt's offscreen platform has no
Vulkan, so the program renders with OpenGL there (QUESTIONS O-I1); with a display it is Vulkan.
Real-time priority: the render thread asks for `SCHED_FIFO` 10 (needs `ulimit -r` ≥ 10, e.g.
`@audio - rtprio 20` in `/etc/security/limits.d/` and the user in that group) and falls back to
nice values (need `CAP_SYS_NICE`); what was obtained is logged. A systemd user unit:

```ini
[Service]
Type=simple
ExecStart=%h/projects/integra-obc/build/obc-renderer --headless --set hub.passwordFile=%d/gh
LoadCredential=gh:%h/.config/Integra/gh-password
Restart=on-failure
```

Tests and benchmark (`specs/output/testing.md`):

```sh
ctest --test-dir build -R 'tst_server|tst_program|tst_window|tst_renderer'
# the window test with a real Vulkan swapchain inside a private virtual KWin (never on your monitors)
tests/run-in-virtual-kwin.sh build/tests/tst_window_output
# OX§5.5: one phase for N seconds, OT§8.2 metrics as JSON (gate verdict printed)
./build/obc-renderer --asset-dir <dir> --format 1080P_6000_SMPTE424M --clock internal --fullscreen \
    --bench --bench-scene '<uuid>' --bench-phase P2 --bench-seconds 600 --bench-warmup 20 --bench-out out/
# P3 / P4 traffic against a running obc-renderer (command latencies, statistics)
./build/tools/obcoutbench/obcoutbench --port 16100 --phase P3 --seconds 60 --take SCENE*obc-out/obc_out_take
```

## Status (phase 2, plugin SDK)

`specs/plugins/sdk/` is the contract (SK, SKA, SKB, SKM, SKT; acceptance A1–A16); milestones
M0–M6 of SKM are done: the static plugins, the legacy switch and the A/B harness are gone, every
original plugin is a loadable module. Implementation notes and deviations: `specs/QUESTIONS.md`
"Phase 2 plugin SDK (design)" → "Implementation notes".
- **SDK** (`sdk/`): C ABI 1.0 (`plugin.h`, `plugin_gpu.h`: 45 structs, 23 enums, 27 constants,
  no implicit padding, pinned in `abi-layout.json`), header-only C++ layer, CMake package
  `OBCPluginSDK` with `obc_add_plugin()` / `obc_add_plugin_helper()`, stage template, mingw
  toolchain file, five examples (C++, C99, pure geometry, stage shader, a refused post-scene hook).
- **Host**: `src/pluginhost` (`obcpluginhost`), `src/render/HostServices.*`, `LiveScene` rebuilt
  around `InstanceRecord`; `obc-plugin-check`; `obcrender --plugin-path / --list-plugins`;
  `obcctl plugin list | enable`; `tools/obcplugingen` (descriptor headers, ABI layout table).
- **Modules** (`plugins/`): 32 bundles (18 geometry, 11 container functions, 3 shaders with
  stage files), 4 helper libraries, own SVG icons; code moved from the static plugins verbatim.
- **Results** (2026-10-20, lizard, RelWithDebInfo gcc 16 and clang 22; the machine ran the user's
  Viz.exe under Wine and other agents' builds throughout, load average 6–18).
  A1/A2 pass (`tst_pluginabi`, header hygiene, C99 and C++17 `-Werror -pedantic`).
  A3 pass: `sdk_outoftree_build` installs the sdk component to a scratch prefix and builds all
  five examples with `find_package` alone; `tst_sdk_examples` loads them (Spin/SpinC rotation at
  1 s = speed, Starburst mesh, Tint frame 0/255 from its reference on OpenGL and Vulkan).
  A4: ASan/LSan (clang) over the host, module and render-plugin tests: no report in a test
  process; the only leaks are the 1–8 byte `create` allocations of crash fixtures in children
  that faulted (a quarantined module is never called again, by design).
  A5 pass: 32/32 descriptors, display names, folders and engine tags byte-identical to the
  recorded catalogue; the native catalogue agrees.
  A6–A8 (`tst_pluginhost`, 17 cases): refusal matrix, duplicates, life cycle, 100 × scene
  open/close, developer reload, crash containment in `execute` / `on_load` / `build` worker /
  `init` (guard on: survives and quarantines; guard off: dies), suspension after exceptions,
  failures and slow frames, a 16 M-vertex mesh refused, NaN writes in strict mode, wrong-thread
  calls; 32 modules load in 19.9 ms. The start-up sentinel is per process: 18 simultaneous starts
  leave no quarantine record (a shared sentinel had quarantined 2DRibbon in another process).
  A9: TSan (clang) over `tst_plugin_threads` (two scenes on two threads, one with asynchronous
  geometry; digests equal the single-threaded run), host, module and render-plugin tests: no
  report in our code (the two reports are QtTest's watchdog stack reuse and its thread at exit).
  A10 (`tst_plugin_perf`): host overhead per `execute` 0.10 µs median / 0.135–0.15 µs p99
  (limit 0.3 / 0.5); `PARM.block` 5.4–5.8 ns (limit 5), `get_active` 8.1–8.6 ns (limit 5),
  `get_transform` of one field 10.9–13.7 ns (limit 10), cached `box` 38–45 ns (limit 50), queued
  `set_transform` 22–30 ns (limit 20); the NB-2 function pass is 93–97 % of the legacy build's
  (1.15 vs 1.19–1.20 ms median). The three getters over their limit are within 2 × on this
  loaded machine; the read signature is now a word-wise 64-bit mix (was byte-serial FNV-1a).
  A11 pass: 0 allocations in the hot callbacks over 600 frames of NB-2, NB-P (V4) and NB-P (V3),
  host and modules; the `alloc_execute` fixture is detected.
  A12 **not demonstrated**: NB-P (`obcnativegen nbp|nbp3`: 4 320 containers, 3 000 geometry
  instances with 300 animated, 2 000 function instances, 500 texts, 920 channels; V3 with 300
  stage instances) in `obcrender pass-bench --prebuild --async`: animation + pass median 3.5 ms,
  p99 6.1 ms at load average 12 (pass alone median 2.1 / p99 3.8 ms; an earlier quieter run gave
  pass median 1.8–2.1 / p99 2.9–3.8 ms); the asynchronous prebuild of the 300 animated
  geometries costs 1.1 ms median on the render thread. The 10-minute 1080p60 playout through the
  program channel was not run (O1's harness). NB-2: animation + pass 1.26 ms median / 1.51 ms p99.
  A13 pass: `mesh-dump`, `numeric-dump` (three modes) and `state-dump` (120 frames × 3 modes ×
  87 scenes) byte-identical to the pre-migration archive (`build/premigration/`); gate decisions
  identical (A/B harness, 88/88, before its removal).
  A14 pass: 531/531 Vulkan frames identical; OpenGL identical except 5 NB-2 frames differing by
  1/255 on 1–8 pixels, the baseline's own run-to-run noise; no stage-related difference (SK-Q2).
  A15: gcc and clang on Linux (0 warnings outside third-party), `ObcExampleSpinC` cross-built with
  mingw-w64 (exports exactly the three entry points, imports KERNEL32 and msvcrt only); every
  bundle passes `obc-plugin-check` (3 exports; `libstdc++`, `libm`, `libgcc_s`, `libc`).
  A16: 32/32 classes have their own SVG icon, rasterised at 16/24/32/64 px without a warning
  (`tst_plugin_conformance`); the editor UI is unchanged (icons not wired into it, SK-Q5).
  ctest: gcc 59/61 (the two failures are O1's `tst_server_concurrency` / `tst_window_output`,
  Vulkan on the offscreen platform), clang: all plugin and render tests pass.
