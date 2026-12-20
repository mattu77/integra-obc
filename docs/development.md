# Building, running and developing Integra OBC

This is the long reference. For an overview see the [README](../README.md).

## Build

Requirements:
- CMake ≥ 3.24 and Ninja
- a C++20 compiler
- Qt ≥ 6.5 (developed against 6.11): Core, Network, Gui, Widgets, Svg, Test, plus GuiPrivate on Linux (used by ADS
  and by the OBC Renderer's QRhi) and **Qt Shader Tools** (`qsb`, for `qt_add_shaders`)
- for the OBC Renderer at run time: a Vulkan driver or OpenGL ≥ 3.3 (the tests skip without either)
- libxcb
- zlib (the asset-format library `obccodec`; zlib-ng's compat package works)
- for the OBC Renderer's text, found with pkg-config: FreeType and fontconfig (without FreeType the fonts are read
  with Qt's QRawFont), and **HarfBuzz** ≥ 2.0 for the OpenType shaping of V4 text — GPOS kerning, ligatures, marks
  (`harfbuzz-devel` on Fedora, `libharfbuzz-dev` on Debian / Ubuntu, `harfbuzz` on Arch, Homebrew and MacPorts,
  `mingw-w64-ucrt-x86_64-harfbuzz` on MSYS2). It is used with its own OpenType functions on the font file's bytes,
  only by `obcrender`; the editor does not link it. `-DOBC_TEXT_SHAPING=OFF`, or a system without the library,
  builds without it: V4 text is then laid out by advances and the `kern` table, without ligatures, and the
  renderer reports such a text approximate (the configure output says which case applies)
- optional: `x86_64-w64-mingw32-gcc`, to build `obchost.exe`
- optional: **pandoc** ≥ 2.19 for the user manual (`docs/manual/`, HTML into `<build>/manual/`, opened by F1
  and the Help menus). `-DOBC_BUILD_MANUAL=AUTO` (default) builds it when pandoc is found, `ON` requires it
  (the release packages), `OFF` skips it. Packages: `pandoc` on Fedora and Debian / Ubuntu, `pandoc-cli` on
  Arch, `mingw-w64-ucrt-x86_64-pandoc` on MSYS2, `pandoc` in Homebrew and MacPorts. The PDF manual:
  `tools/manual/build-pdf.sh [out-dir]` (pandoc + xelatex, e.g. `texlive-xetex` and the DejaVu fonts) writes
  `integra-obc-manual-<version>.pdf`; `-DOBC_MANUAL_PDF=<file>` installs it with the HTML manual.
  `tools/manual/shots.sh [build-dir]` makes the manual's pictures again (offscreen, demo content only).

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

### Windows (MSYS2 UCRT64)

MinGW, not MSVC. In a UCRT64 shell with GCC, CMake, Ninja, pkgconf, Qt 6, FFmpeg, HarfBuzz, Vulkan headers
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

### macOS

Xcode's command line tools and, on Apple silicon, Homebrew's `cmake ninja pkgconf qt ffmpeg harfbuzz`; on Intel (Homebrew has
no Intel bottles any more), MacPorts' `cmake ninja pkgconfig qt6-qtbase qt6-qtsvg qt6-qtshadertools
qt6-sqlite-plugin ffmpeg8 harfbuzz` with the prefix below:

```sh
cmake -B build -G Ninja -DCMAKE_PREFIX_PATH="/opt/local/libexec/qt6;/opt/local/libexec/ffmpeg8"
cmake --build build
```

The whole tree builds (`-DCMAKE_PREFIX_PATH=/opt/homebrew` on Apple silicon); plugins are `.dylib` bundles
(`macos-arm64`, `macos-x86_64`). The renderer and the editor's views use Metal
(`OBC_RHI=gl` for OpenGL); there is no Vulkan. The view channel's shared memory is `shm_open`. Tests run with
`QT_QPA_PLATFORM=offscreen` (Metal works there) and private `XDG_*` folders, which OBC follows on macOS as on Linux.

## Packages

`packaging/build-linux.sh` builds the `.rpm` (`fedora` for Fedora 44, `fedora45` for Fedora 45) or `.deb` (Ubuntu 26.04) from a git tag in a container, and
`packaging/build-arch.sh` the Arch Linux `.pkg.tar.zst` files of `packaging/arch/PKGBUILD` (the PKGBUILD alone builds
the release tag with `makepkg -si`). All
packages are 64-bit (x86-64). One package, `integra-obc`, holds OBC Editor, OBC Renderer, OBC Database and the
plugins; the plugin SDK is `integra-obc-sdk`, separate and optional. On Windows, `packaging/windows/make-payload.sh`
and `packaging/windows/obc.nsi` make `IntegraOBC-<version>-setup.exe`, which also creates the database and registers
the service. On macOS, `packaging/build-macos.sh` makes `integra-obc-<version>-macos-<arm64|x86_64>.dmg` with
`OBC Editor.app` (all programs in `Contents/MacOS`, plugins in `Contents/Resources/plugins`, Qt and FFmpeg bundled,
signed ad hoc).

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
view. Classic shader plugins act only in V3 scenes: SoftMask, FilterColorBalance and FilterBlur
as measured, the others with the inferred maths of `shaders.md` / `b4g.md` (`--classic-shaders
guess`, the default; `off` draws the inferred ones as no-ops); in V4 they are no-ops [V].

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
| `OBC_MANUAL_DIR` | the folder of the HTML user manual (`index.html`) the Help menus and F1 open; default: the installed one (`<prefix>/share/obc/manual`, macOS `Contents/Resources/manual`) or the build tree's `manual/` |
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
