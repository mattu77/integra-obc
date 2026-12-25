# Command-line reference {#command-line}

Every program prints its options with `--help`. This chapter lists the options of every
program, the environment variables they read and the files and folders they keep. The
option tables are made from the programs' own `--help` output (with each release); the
chapters on the programs explain the options in more detail, and the links lead there.

Where the programs are:

| System | Folder |
|---|---|
| Linux (rpm, deb, Arch) | `/usr/bin`: `obc-editor`, `obc-renderer`, `obc-db`, `obc-db-tray`, `obc-control`; `obc-plugin-check` with the SDK package |
| Linux (AppImage) | inside the image: `./IntegraOBC-<version>-x86_64.AppImage <program> <options>` ([AppImage](#installation-appimage)) |
| Windows | `C:\Program Files\Integra OBC\bin`, as `obc-editor.exe` and so on |
| macOS | `OBC Editor.app/Contents/MacOS` (the editor, `obc-renderer`, `obc-db`, `obc-db-tray`); `OBC Control.app/Contents/MacOS/obc-control` |

The programs built with Qt's option parser (all but `obc-renderer` and `obc-plugin-check`)
also accept `--help-all`, which adds Qt's own options (for example `-platform`), and
`-v`, `--version`.

## obc-editor {#command-line-editor}

OBC Editor needs no options: started from the menu it starts a renderer of its own. The
options choose another renderer, open something at the start, or run the editor without
a person for tests and for the pictures of this manual.

**Which renderer.** The editor decides at the start which renderer it works with
([Connecting to a renderer](#editor-connect-renderer)):

| Option | What it does |
|---|---|
| `--engine spawn` | Starts a renderer of its own in edit mode, on the standard ports (6100 for control programs, 6999 and 6998 for the editor) when they are free, otherwise on free ports, and logs it in to the database the editor uses. It ends a while after the editor. This is what the menu entry does. |
| `--engine <host>[:<port>]` | Connects to the renderer on that computer and editor port (default port 6999). `OBC_ENGINE` does the same when the option is not given. |
| `--launch auto` | (default) Looks for the renderer of the settings (127.0.0.1:6999 unless **Connect to Renderer…** saved another); when none answers, starts one on this computer. Given on the command line it connects to a renderer that answers without asking; without any of `--engine`, `--launch`, `--backend`, `OBC_ENGINE`, `OBC_ENGINE_HOST`, `OBC_ENGINE_PORT` or `OBC_BACKEND`, the editor first asks whether to use that renderer or start a new one. |
| `--launch never` | Only connects; when no renderer answers, the editor waits with **Retry** and **Start renderer** in the Scene Editor. |
| `--launch always` | Always starts a renderer of its own, as `--engine spawn` (standard ports when free). |
| `--renderer-owned-by-me` | The renderer named by `--engine` was started for this editor (`obc-renderer --with-editor` passes it): quitting the editor ends that renderer. |
| `--backend <kind>` | Old form of the same choice, kept for scripts: `viz` (or `engine`) only connects, `native` uses a local OBC Renderer. Use `--engine` and `--launch` instead. |

**At the start.**

| Option | What it does |
|---|---|
| `--open-scene <path or UUID>` | Opens a scene once the editor has logged in: a database path (`/Demo/simple_vs`) or a UUID. |
| `--load-scene <UUID>` | Opens the scene with this UUID once the editor is ready. |
| `--gh-folder <path>` | Shows this database folder in the Asset View after the login. |
| `--gh-types <letters>` | The type tabs of the Asset View to turn on, as their letters, for example `S,I` (scenes and images). |
| `--reset-layout` | Starts with the default arrangement of the panels instead of the saved one ([Workspaces](#editor-workspaces)). |

The login to the database uses the settings of the [login window](#editor-login): the
remembered password, or `OBC_GH_PASSWORD` ([Environment variables](#command-line-environment)).

**For tests and for this manual.** `--save-as`, `--screenshot`, `--screenshot-delay`,
`--quit-after`, `--open-post`, `--snapshot` and `--doc-shots` run steps without a person
(save the open scene under a database path, save a picture of the window, quit after a
time, open the Post page, open the Snapshot window or save a snapshot, make the pictures
of this manual); `--tree-selftest`, `--prop-selftest`, `--anim-selftest`, `--m6-selftest`,
`--selftest-image`, `--selftest-hold`, `--float-test` and `--onair-selftest` are the
editor's self-tests. They change the scene they run on and are meant for test machines
only. An editor run with a self-test, `--save-as`, `--screenshot`, `--snapshot`,
`--quit-after` or `--doc-shots` does not look for updates.

<!-- BEGIN command-line obc-editor: made by tools/manual/command-line.py -->
**Usage:** `obc-editor [options]`

OBC Editor — the scene editor of OBC Renderer (and of Viz Engine compatible renderers)

| Option | Meaning |
|--------------------------------|--------------------------------------------------|
| `-h`, `--help` | Displays help on commandline options. |
| `--help-all` | Displays help, including generic Qt options. |
| `-v`, `--version` | Displays version information. |
| `--tree-selftest` | Run the scene tree self-test on the opened scene (use with `--save-as`: it edits the scene) |
| `--prop-selftest` | Run the property editor self-test on the opened scene (use with `--save-as`: it edits the scene) |
| `--anim-selftest` | Run the stage / animation self-test on the opened scene (use with `--save-as`: it edits the scene) |
| `--m6-selftest` | Run the dialogs self-test on the opened scene (use with `--save-as`: it edits and saves the scene) |
| `--selftest-image <path>` | Asset-server image used by the self-test drops (/folder/name) |
| `--selftest-hold <ms>` | Pause before the self-test clean-up (ms) |
| `--float-test` | Float and re-dock the Scene Editor and log the embedded view's map state |
| `--onair-selftest <mode>` | On Air self-test against an OBC renderer: cycle \| keep \| hold |
| `--backend <kind>` | viz (alias engine): only connect to the renderer; native: a local obc-renderer (connect or spawn). Deprecated, see `--engine` / `--launch`; `OBC_BACKEND` overrides it |
| `--engine <target>` | The renderer to use: \<host\>\[:\<port\>\] (default 127.0.0.1:6999, env `OBC_ENGINE`), or `spawn` for a obc-renderer of its own (standard ports when free) |
| `--launch <policy>` | auto (spawn a local obc-renderer when nothing answers), never (only connect), always (a renderer of its own, standard ports when free); overrides the saved choice |
| `--renderer-owned-by-me` | The renderer on `--engine` was started for this editor (obc-renderer `--with-editor`): quit ends it |
| `--load-scene <uuid>` | Load this scene UUID (asset server) once the editor is ready |
| `--reset-layout` | Ignore the saved dock layout |
| `--gh-folder <path>` | Select this asset-server folder after login |
| `--gh-types <letters>` | Asset View type tabs to enable, e.g. S,I |
| `--open-scene <path-or-uuid>` | Load a scene by asset-server path (/folder/name) or UUID after login |
| `--save-as <path>` | Save the current scene to this asset-server path |
| `--screenshot <file>` | Save a PNG of the main window after the steps |
| `--screenshot-delay <ms>` | Delay before the screenshot (ms) |
| `--quit-after <ms>` | Quit this long after the steps (ms) |
| `--open-post` | Open the Post page after the steps (before the screenshot) |
| `--snapshot <spec>` | After the steps: 'dialog' opens the Snap dialog, 'name,w,h,RGB\|RGBA' saves a snapshot |
| `--doc-shots <dir>` | After the steps: save the user manual's pictures (window, menus, docks) into this folder |
<!-- END command-line obc-editor -->

## obc-renderer {#command-line-renderer}

The options, grouped as `--help` prints them. Each one is explained in
[Command-line options](#renderer-options), the exit codes in
[Running the renderer](#renderer-running), the configuration keys that `--set` and
`--help-config` work with in [Configuration file](#renderer-config).

<!-- BEGIN command-line obc-renderer: made by tools/manual/command-line.py -->
**Usage:** `obc-renderer [options]`

OBC's renderer: the program channel (back, main, front layer) at the program format's rate, sent to its outputs, controlled over TCP 6100 with the external command language, and the editor ports 6999 / 6998 for OBC Editor.

**Configuration** (every option overrides the file)

| Option | Meaning |
|--------------------------------|--------------------------------------------------|
| `--config <file>` | configuration file (default `~/.config/Integra/obc-renderer[-<n>].conf`) |
| `--instance <n>` | instance number (default 1): config file, log names and the default ports |
| `--set <section.key>=<v>` | any key (repeatable), e.g. `--set` program.format=1080P\_6000\_SMPTE424M |
| `--print-config` | print the effective configuration and exit |
| `--help-config` | list every key with its default |

**Program and port**

| Option | Meaning |
|--------------------------------|--------------------------------------------------|
| `--format <id>` | video format (default 1080I\_5000\_SMPTE274); `--list-formats` |
| `--clock auto` \| `internal` \| `window:<id>` \| `display:<id>` | what paces the program: `auto`, the internal clock, or the refresh of a window or a display output ([Video formats and clock](#renderer-formats)) |
| `--port <n>` | command port (default 6100, instance n: 6100 + 10(n-1); 0: any free port) |
| `--listen <addr>` | listen address (default 0.0.0.0) |
| `--no-mux` | close the MUX ports 50007-50009, the still-preview port 50010 and the GFX ports (communication.gfxPort, 60000-60031) |
| `--feedback-port <n>` | command feedback UDP port (default 7476; 0: any free port; none: off) |

**Editor ports and lifecycle**

| Option | Meaning |
|--------------------------------|--------------------------------------------------|
| `--mode edit` \| `onair` | start mode (default onair; the editor starts its renderer in edit) |
| `--gui-port <n>` | editor port, text (default 6999; 0: any free port) |
| `--gui-binary-port <n>` | editor port, binary (default 6998; 0: any free port) |
| `--gui-listen <addr>` | editor ports' listen address (default 127.0.0.1) |
| `--ready-fd <fd>` | write "READY gui=\<port\> binary=\<port\> view=\<…\> pid=\<pid\>" to this fd (else stdout) |
| `--owner-pid <pid>` | the editor process that may claim ownership (MAIN\*GUI\*PID SET) |
| `--hub-password-fd <fd>` | read the hub password (the first line) from this inherited descriptor |
| `--hub-login-fd <fd>` | an inherited pipe kept open by the editor that spawned us: each line "LOGIN\<TAB\>user\<TAB\>host\<TAB\>port\<TAB\>server\<TAB\>password" logs in to that asset server (or replaces the session); with `--offline` too. It may be the `--hub-password-fd` descriptor (its later lines). EOF: no more logins |
| `--console`, `--no-console`, `-C` | show / do not show the console window (default: when a display exists) |
| `--console-stdin`, `--no-console-stdin` | read console commands from stdin (default: when stdin is a terminal) |
| `--reload <pid>` | Windows: the running renderer \<pid\> re-reads its configuration, as SIGHUP does |
| `--orphan-timeout <s>` | an owned renderer off air exits this long after its editor left (default 60; 0 never) |
| `--with-editor[=<args>]` | after READY, start obc-editor on this renderer as its owner (never restarted) |

**Outputs**

| Option | Meaning |
|--------------------------------|--------------------------------------------------|
| `--window[=<monitor>]` | a window output (adds or edits output.window1) |
| `--fullscreen[=<monitor>]` | the same in full screen |
| `--srt <url>` | an SRT stream output (output.srt1; srt://host:port\[?mode=caller\|listener&latency=\<us\>\]) |
| `--rtmp <url>` | an RTMP / RTMPS stream output (output.rtmp1; rtmp://host/app/key) |
| `--no-outputs` | no outputs from the file or the command line |
| `--list-monitors` | the monitors (connector names, sizes, refresh rates) |
| `--list-encoders` | probe NVENC / VAAPI / software encoders at the program format; what auto picks |

**Assets**

| Option | Meaning |
|--------------------------------|--------------------------------------------------|
| `--hub <user>@<host>[:<port>][/<server>]` | asset server (password: `OBC_GH_PASSWORD` or hub.passwordFile) |
| `--offline` | no asset server |
| `--asset-dir <dir>` | scenes from a folder of .vdb / .via closures |
| `--load <layer>:<scene>` | put a scene on a layer at start (back\|main\|front or 0\|1\|2; repeatable) |
| `--start` | start the loaded scenes' directors |

**Process**

| Option | Meaning |
|--------------------------------|--------------------------------------------------|
| `--headless` | no display (QT\_QPA\_PLATFORM=offscreen; window outputs off) |
| `--log-level debug` \| `info` \| `warning` \| `error`, `--log-file <file>`, `--stats <seconds>` | the least important messages written; the log file (`off`: none); seconds between statistics lines ([Logs](#renderer-logs)) |
| `--doc-shots <dir>` | save the manual's pictures of the console window into \<dir\>, then quit |
| `--version`, `--help` | the version; this list |

**Benchmark**

| Option | Meaning |
|--------------------------------|--------------------------------------------------|
| `--bench` `--bench-scene <scene>` `[--bench-phase P1` \| `P2]` `[--bench-seconds <n>]` `[--bench-warmup <s>]` `[--bench-out <dir>]` | measures the renderer with a scene and writes the frame timings as JSON ([Benchmark](#renderer-options)) |

Exit codes: 0 clean shutdown, 2 configuration error, 3 port cannot be bound, 4 no usable GPU / renderer, 5 is no longer used (a failed hub login is retried in the background).
<!-- END command-line obc-renderer -->

## obc-db {#command-line-db}

`obc-db` is the database server and its administration tool: the first argument is a
command, the options apply to the commands named in their description. The commands are
explained in [Commands](#database-commands), the options in [Options](#database-options),
the exit codes in [Exit codes](#database-exit-codes).

<!-- BEGIN command-line obc-db: made by tools/manual/command-line.py -->
**Usage:** `obc-db [options] command`

OBC Database: Graphic Hub compatible asset server.

Commands: serve \| init \| status \| stop \| restart \| config \| user \| group \| service \| install-service \| web-link \| import-vdb \| import-via \| import-hub \| export-via \| export-vdb \| backup \| backups \| restore \| trash \| check \| version

obc-db import-hub `--help` lists the options of the hub import.

| Option | Meaning |
|--------------------------------|--------------------------------------------------|
| `-h`, `--help` | Displays help on commandline options. |
| `--help-all` | Displays help, including generic Qt options. |
| `--data-dir <dir>` | data directory (default `$OBC_DB_DATA` or the platform default) |
| `--admin-password-fd <fd>` | init: read the Admin password from this file descriptor |
| `--server-name <name>` | init: server name (default VizDbServer) |
| `--demo` | init: add the demo content (a /Demo folder with a sample scene); `OBC_DB_DEMO`=1 does the same |
| `--fixture` | init: the fixed content of the automated tests (tests) |
| `--root-id <id>` | init: id of the root project |
| `--pbkdf2-iterations <n>` | init: password hash iterations (tests) |
| `--foreground` | serve: run in the foreground (the default; accepted for service managers) |
| `--log-level <level>` | serve: error \| warning \| info \| debug \| trace |
| `--naming-port <port>` | serve: override server.naming\_port |
| `--server-port <port>` | serve: override server.server\_port |
| `--listen <addresses>` | serve: override server.listen (comma list) |
| `--http-port <port>` | serve: override http.port |
| `--http-listen <addresses>` | serve: override http.listen (comma list) |
| `--no-http` | serve: no web interface |
| `--ready-fd <fd>` | serve: write READY to this fd once the ports are bound |
| `--json` | status, user list, group list: JSON output |
| `--url <url>` | status: ask the /health endpoint of this server instead |
| `--group <group>` | user add: group id or name |
| `--rights <mask>` | user add, group add: rights mask (hex) |
| `--full-name <name>` | user add: full name |
| `--password-fd <fd>` | user add/passwd: read the password from this file descriptor |
| `--no-password` | user add: no password yet (must be set before the first login) |
| `--new-owner <id>` | user delete: user id that gets the user's folders and files |
| `--user` | service: a systemd user service (default) |
| `--system` | service: a systemd system service |
| `--unit-dir <dir>` | service: write the unit into this directory instead of the systemd default |
| `--start` | service install: also start it (enable `--now`) |
| `--linger` | service install: loginctl enable-linger (start at boot without a login) |
| `--no-systemctl` | service: only write/remove the unit file |
| `--dry-run` | service: print what would be done |
| `--no-firewall` | service (Windows): leave the firewall alone |
| `--service` | serve (Windows): run as a service, started by the Service Control Manager |
| `--control-sid <sid>` | serve `--service` (Windows): this user may open the control pipe too |
| `--to <path>` | import-vdb/import-via: target folder path; export-via: the .via file; export-vdb: the directory; backup: the backup directory; restore: the new data directory |
| `--from <path>` | export-via/export-vdb: folder or file path to export (repeatable; default the whole root) |
| `--mode <mode>` | import-via: rebuild \| under-target \| target-only (default rebuild) |
| `--overwrite <how>` | import-via: overwrite \| skip \| duplicate (default overwrite) |
| `--with-references` | export-via: also the files the exported files use |
| `--all-links` | export-via: every folder link of a file, not only those below the exported folders |
| `--folder <path>` | trash restore: folder path for a file whose folders are gone |
| `--older-than-days <n>` | trash purge: only files deleted more than N days ago |
| `--id <id>` | import-vdb (one file): id of the new file; user add, group add: the id |
| `--name <name>` | import-vdb (one file): name of the new file |
| `--ref <id>` | import-vdb (one file): references (list 2), replaces the blob's |
| `--no-refs` | import-vdb (one file): no references |
| `--fix` | check: remove orphans and rebuild derived rows (never user content) |

| Argument | Meaning |
|--------------------------------|--------------------------------------------------|
| `command` | one of the commands above |
<!-- END command-line obc-db -->

**`obc-db import-hub`** copies the content of another running database into this one
([Importing and exporting](#database-import-export)); it has options of its own:

<!-- BEGIN command-line obc-db-import-hub: made by tools/manual/command-line.py -->
**Usage:** `obc-db [options] import-hub`

obc-db import-hub: read-only copy from a running Graphic Hub (or OBC Database) into this database. Only read operations are sent to the source; it is never locked or changed.

| Option | Meaning |
|--------------------------------|--------------------------------------------------|
| `-h`, `--help` | Displays help on commandline options. |
| `--help-all` | Displays help, including generic Qt options. |
| `--data-dir <dir>` | target data directory (default `$OBC_DB_DATA` or the platform default) |
| `--host <host>` | naming service host of the source |
| `--port <port>` | naming port of the source (default 19396) |
| `--server <name>` | server name of the source (default VizDbServer) |
| `--user <nick>` | user to log in to the source with (default Admin) |
| `--password-fd <fd>` | read the source password from this file descriptor (else a prompt) |
| `--from <path>` | source folder path (default / = everything) |
| `--to <path>` | target folder path here (default /) |
| `--users` | also users and groups (passwords must be set again) |
| `--keywords` | also the keyword table and the files' keywords |
| `--settings` | also viz\_UserSettings |
| `--addons` | also sys\_AddOn\* rows |
| `--dry-run` | count what would be imported, change nothing |
| `--resume` | skip the folders a previous run completed |
| `--rate <n>` | at most N files per second (default unlimited) |

| Argument | Meaning |
|--------------------------------|--------------------------------------------------|
| `import-hub` | the command |
<!-- END command-line obc-db-import-hub -->

## obc-db-tray {#command-line-db-tray}

The tray icon of OBC Database; the menu entry starts it with `--show`. See
[The tray](#database-tray).

<!-- BEGIN command-line obc-db-tray: made by tools/manual/command-line.py -->
**Usage:** `obc-db-tray [options]`

OBC Database tray icon: server status, start/stop, web interface.

| Option | Meaning |
|--------------------------------|--------------------------------------------------|
| `-h`, `--help` | Displays help on commandline options. |
| `--help-all` | Displays help, including generic Qt options. |
| `-v`, `--version` | Displays version information. |
| `--data-dir <dir>` | data directory of the server (default `$OBC_DB_DATA` or the platform default) |
| `--obc-db <path>` | the obc-db executable (default: next to the tray, then $PATH) |
| `--mode <mode>` | auto (default) \| direct (spawn obc-db serve) \| systemd (systemctl `--user`) \| service (Windows) |
| `--systemctl <path>` | systemctl executable |
| `--headless` | no icon: states, notifications and URLs are printed (automation, tests) |
| `--commands-from-stdin` | read menu commands from stdin (start, stop, restart, open-web, autostart on\|off, quit, …) |
| `--show` | started from the menu: open the web interface when a tray already runs, offer to create a missing database |
| `--idle-interval <ms>` | status poll interval in ms (default 5000) |
| `--doc-shots <dir>` | save the manual's pictures of the tray menu and dialogs into \<dir\>, then quit |
<!-- END command-line obc-db-tray -->

## obc-control {#command-line-control}

See [Command line](#control-command-line) in the OBC Control chapter: the options, with
examples, and how OBC Editor hands a project over.

<!-- BEGIN command-line obc-control: made by tools/manual/command-line.py -->
**Usage:** `obc-control [options] [project]`

OBC Control — fires actions at OBC Renderers and Viz Engines on their command port

| Option | Meaning |
|--------------------------------|--------------------------------------------------|
| `-h`, `--help` | Displays help on commandline options. |
| `--help-all` | Displays help, including generic Qt options. |
| `-v`, `--version` | Displays version information. |
| `--open-db <path>` | Open the project at \<path\> in the OBC Database |
| `--db-host <host>` | The database's naming service host (with `--open-db`) |
| `--db-port <port>` | The database's naming service port (with `--open-db`) |
| `--db-name <name>` | The database's server name (with `--open-db`) |
| `--db-user <user>` | The database user (with `--open-db`) |
| `--doc-shots <dir>` | Save the manual's pictures of the window and dialogs into \<dir\>, then quit |

| Argument | Meaning |
|--------------------------------|--------------------------------------------------|
| `project` | An OBC Control project (.obcctl) to open |
<!-- END command-line obc-control -->

## obc-plugin-check {#command-line-plugin-check}

Part of the [plugin SDK](#installation-sdk): checks plugin bundles before they are
installed or shipped ([Installing third-party plugins](#editor-plugins-installing),
[Writing plugins](#plugins-sdk)).

<!-- BEGIN command-line obc-plugin-check: made by tools/manual/command-line.py -->
**Usage:** `obc-plugin-check <bundle>... [options]`

Checks OBC plugin bundles (\<Name\>.obcplugin) before they are shipped: the manifest, the platform binary, its exported symbols and the libraries it needs. Exit status 1 on any error; warnings do not fail.

| Option | Meaning |
|--------------------------------|--------------------------------------------------|
| `--json` | print the reports as JSON |
| `--load` | also load each bundle and print every class and parameter |
| `--describe` | load the bundles and print their classes and parameters as JSON |
| `--catalog <catalog.json>` | compare the classes with a recorded catalogue |
| `--render <scene>` `-o <png>` | render a scene with the bundles on the plugin path |
| `-h`, `--help` | this help |
<!-- END command-line obc-plugin-check -->

**Other programs.** `obc-display-helper` (Linux, in `libexec`) is started by OBC Renderer
through `pkexec`, with administrator rights, to take a monitor away from the desktop for a
[display output](#renderer-outputs) and to give it back; it is not meant to be run by
hand. `obchost.exe` (in `libexec/obc-editor`) is used by OBC Editor only next to a Viz
Engine under Wine.

## Environment variables {#command-line-environment}

Variables of the environment the programs are started in. They are for special setups,
scripts and diagnosis; the settings windows and configuration files cover the usual
needs. A variable "set" means set to any value, `1` means set to 1.

**Which renderer OBC Editor uses**

| Variable | Program | Meaning |
|--------------------|----------|------------------------------|
| `OBC_ENGINE` | editor | The renderer: `<host>[:<port>]`, or `spawn` for a renderer of its own. `--engine` wins over it. |
| `OBC_ENGINE_HOST`, `OBC_ENGINE_PORT` | editor | The host and the editor port of the renderer to connect to, instead of the saved ones; used when neither `--engine` nor `OBC_ENGINE` is given. |
| `OBC_BACKEND` | editor | `viz` (or `engine`) or `native`, as `--backend` (old form), and it wins over that option. |
| `OBC_RENDERER` | editor | The `obc-renderer` program the editor starts (default: the one next to the editor, else the one on the `PATH`). |
| `OBC_RENDERER_ARGS` | editor | More options for the renderer the editor starts, separated by spaces (for example `--set render.backend=gl`). |
| `OBC_SPAWN_HEADLESS` | editor | `1`: the renderer the editor starts runs without a display (`--headless --no-console`). |
| `OBC_RENDERER_REMOTE` | editor | `1`: treats the renderer as one on another computer even when it runs on this one: the files the editor hands to the renderer (imports, for example) are sent over the connection. For checking a remote setup. |

**Database and login**

| Variable | Program | Meaning |
|--------------------|----------|------------------------------|
| `OBC_GH_PASSWORD` | editor, renderer, control | The database password for the login at the start, instead of a remembered one or a password file. It is never stored. |
| `OBC_DB_DATA` | obc-db, obc-db-tray | The [data folder](#database-data) when `--data-dir` is not given. |
| `OBC_DB_ADMIN_PASSWORD` | obc-db `init`, the Windows installer | The password of the Admin user of a new database, for installers ([Creating a database](#database-init)). |
| `OBC_DB_DEMO` | obc-db `init`, the Windows installer | `1`: a new database gets the demo content, as `--demo`. |

**Windows and panels**

| Variable | Program | Meaning |
|--------------------|----------|------------------------------|
| `OBC_RESET_LAYOUT` | editor | Set: the default arrangement of the panels, as `--reset-layout`. |
| `OBC_SHOW_PREVIEW`, `OBC_SHOW_RENDERER_CONSOLE` | editor | `1`: the default arrangement shows the Preview or the Renderer Console panel too. |
| `OBC_LOG_COMMANDS` | editor | `1`: **Log Renderer Commands** from the start: every command sent to the renderer, with its answer, goes to the editor's messages ([Logs and diagnostics](#troubleshooting-logs)). |
| `OBC_NO_UPDATE_CHECK` | editor, control | Set: no look for a newer release at the start ([Updates](#installation-updates)). |
| `OBC_MANUAL_DIR` | every program with F1 | The folder of the manual that **F1** and the Help menus open, instead of the installed one ([Files and folders](#command-line-files)). |

**Graphics**

| Variable | Program | Meaning |
|------------------------|----------|------------------------------|
| `OBC_RHI` | renderer, editor | The graphics API: `vulkan`, `gl` (OpenGL) or `metal`. For OBC Renderer it overrides `render.backend` ([Graphics cards and APIs](#renderer-gpu)); in the editor it sets the API of the picture views. |
| `QT_VK_PHYSICAL_DEVICE_INDEX` | renderer | The Vulkan graphics card by its number (0 = the first) on a computer with several; `render.device` sets it too. |
| `OBC_REFLECTIONS` | renderer | `ssr` or `raytraced`: the reflections of Modern scenes, overriding `render.reflections`. |
| `OBC_SHARP_TEXT` | renderer | `0`: every text is drawn from its triangles instead of with Sharp text (to compare the two). |

**Plugins**

| Variable | Program | Meaning |
|--------------------|----------|------------------------------|
| `OBC_PLUGIN_PATH` | renderer | More plugin folders, searched first; separated by `:` (`;` on Windows) ([Installing third-party plugins](#editor-plugins-installing)). |
| `OBC_PLUGIN_DEFAULT_DIRS` | renderer | `0`: only the folders of `OBC_PLUGIN_PATH`, not the user's and the installation's. |
| `OBC_PLUGIN_STATE_DIR` | renderer | The folder of `plugin-faults.jsonl`, the record of plugins put in quarantine, instead of the default (below). |
| `OBC_PLUGIN_FAULT_GUARD` | renderer | `0`: a crash in a plugin is not caught (the renderer crashes with it); for plugin developers with a debugger. |

**Streams**

| Variable | Program | Meaning |
|--------------------|----------|------------------------------|
| `OBC_SRT_PASSPHRASE` | renderer | The passphrase of encrypted SRT outputs, when the output has no `passphraseFile` ([Outputs](#renderer-outputs)). |

**OBC Editor next to a Viz Engine under Wine (Linux)**

| Variable | Program | Meaning |
|--------------------|----------|------------------------------|
| `OBC_WINEPREFIX`, `OBC_WINE` | editor | The Wine prefix that holds the Viz installation, and the Wine program to run it with. |
| `OBC_OBCHOST` | editor | The helper `obchost.exe` (default: the installed one). |
| `OBC_RENDERHOST` | editor | `overlay`: the engine's window is laid over the Scene Editor instead of embedded in it. |

**Folders.** `XDG_CONFIG_HOME`, `XDG_DATA_HOME`, `XDG_STATE_HOME` and `XDG_CACHE_HOME`
move the folders of the next section, on every system: on Linux as usual; on Windows and
macOS, when one of them is set, the programs keep their files in it as they do on Linux
(the settings of OBC Editor and OBC Control then become an `Integra/OBC Editor.ini` file
in `XDG_CONFIG_HOME`). This gives a test or a second set-up its own settings without
touching the user's.

## Files and folders {#command-line-files}

`~` is the user's home folder (`%USERPROFILE%` on Windows), `%LOCALAPPDATA%` is
`C:\Users\<user>\AppData\Local`. Where a folder starts with `~/.config`, `~/.local/share`,
`~/.local/state` or `~/.cache`, the matching `XDG_…` variable replaces that part when it is
set.

### Linux {#command-line-files-linux}

| Program | What | Where |
|------|--------------|--------------------------|
| Editor, Control | Settings of OBC Editor and OBC Control, with the database login ([Settings kept by the editor](#editor-settings-files), [OBC Control's keys](#control-files)) | `~/.config/Integra/OBC Editor.conf` |
| Editor, Control | Thumbnails of database files (a cache; may be deleted) | `~/.cache/Integra/OBC Editor/thumbnails` |
| Editor, Control | OBC Control projects | `*.obcctl` files wherever they are saved, or files in OBC Database ([The project file](#control-project-file)) |
| Renderer | Configuration file, instance 1 (*n*: `obc-renderer-<n>.conf`) ([Configuration file](#renderer-config)) | `~/.config/Integra/obc-renderer.conf` |
| Renderer | Log file, rotated (`obc-renderer-<n>.log` for instance *n*) ([Logs](#renderer-logs)) | `~/.local/state/obc/logs/obc-renderer.log` |
| Renderer | Crash logs, console history | `~/.local/state/obc/` (`renderer-<n>-crash-<time>.log`, `console-history-<n>`) |
| Renderer | Snapshots (`snapshot.directory`) | `~/.local/share/Integra/obc-renderer/snapshots` |
| Renderer | Clip files of the Clip channels (`clipin.root`) | `~/.local/share/obc/clips` |
| Renderer | Your plugins ([Installing third-party plugins](#editor-plugins-installing)) | `~/.local/share/Integra/OBC/plugins` |
| Renderer | The installation's plugins | `/usr/lib/obc/plugins` (`lib/obc/plugins` next to `bin`) |
| Renderer | Plugins in quarantine (`plugin-faults.jsonl`) | `~/.local/state/Integra/OBC` |
| Renderer | Compiled shaders (a cache; may be deleted) | `~/.cache/Integra/OBC/shaders` |
| Renderer | The systemd unit of the renderer service ([Running as a service](#renderer-service)) | `/usr/share/obc/systemd/obc-renderer@.service` |
| Database | Data folder: the database, its `obc-db.conf`, `backups/`, `logs/obc-db.log` ([The data folder](#database-data)) | `~/.local/share/obc-db`; the system service: `/var/lib/obc-db` |
| Database | The tray's setting (`obc-db-tray.conf`) | `~/.config/obc-db-tray.conf` |
| Database | The first error lines of a server the tray starts | `~/.cache/obc-db-tray/serve-stderr.log` |
| Database | **Start at login** of the tray | `~/.config/autostart/obc-db-tray.desktop` |
| Database | The service (`obc-db service install`) ([Running as a service](#database-service)) | `~/.config/systemd/user/obc-db.service`; with `--system`: `/etc/systemd/system/obc-db.service` |
| Manual | The installed manual (HTML pages; the PDF `integra-obc-manual.pdf` when it was installed with them) | `/usr/share/obc/manual` |

### Windows {#command-line-files-windows}

| Program | What | Where |
|------|--------------|--------------------------|
| Editor, Control | Settings of OBC Editor and OBC Control, with the database login ([Settings kept by the editor](#editor-settings-files), [OBC Control's keys](#control-files)) | registry, `HKEY_CURRENT_USER\Software\Integra\OBC Editor` |
| Editor, Control | Thumbnails of database files (a cache; may be deleted) | `%LOCALAPPDATA%\Integra\OBC Editor\cache\thumbnails` |
| Editor, Control | OBC Control projects | `*.obcctl` files wherever they are saved, or files in OBC Database ([The project file](#control-project-file)) |
| Renderer | Configuration file, instance 1 (*n*: `obc-renderer-<n>.conf`) ([Configuration file](#renderer-config)) | `~\.config\Integra\obc-renderer.conf` |
| Renderer | Log file, rotated (`obc-renderer-<n>.log` for instance *n*) ([Logs](#renderer-logs)) | `~\.local\state\obc\logs\obc-renderer.log` |
| Renderer | Crash logs, console history | `~\.local\state\obc\` |
| Renderer | Snapshots (`snapshot.directory`) | `~\.local\share\Integra\obc-renderer\snapshots` |
| Renderer | Clip files of the Clip channels (`clipin.root`) | `%LOCALAPPDATA%\obc\clips` |
| Renderer | Your plugins ([Installing third-party plugins](#editor-plugins-installing)) | `%LOCALAPPDATA%\Integra\OBC\plugins` |
| Renderer | The installation's plugins | `plugins` next to the programs |
| Renderer | Plugins in quarantine (`plugin-faults.jsonl`) | `%LOCALAPPDATA%\Integra\OBC` |
| Renderer | Compiled shaders (a cache; may be deleted) | `%LOCALAPPDATA%\Integra\OBC\cache\shaders` |
| Database | Data folder: the database, its `obc-db.conf`, `backups/`, `logs/obc-db.log` ([The data folder](#database-data)) | `%ProgramData%\OBC\db` |
| Database | The tray's setting (`obc-db-tray.conf`) | `%LOCALAPPDATA%\obc-db-tray.conf` |
| Database | The first error lines of a server the tray starts | `%LOCALAPPDATA%\cache\obc-db-tray\serve-stderr.log` |
| Database | **Start at login** of the tray | the value *OBC Database Tray* of the registry key `HKEY_CURRENT_USER\Software\Microsoft` `\Windows\CurrentVersion\Run` |
| Database | The service (`obc-db service install`) ([Running as a service](#database-service)) | the Windows service *OBC Database* |
| Manual | The installed manual (HTML pages; the PDF `integra-obc-manual.pdf` when it was installed with them) | `C:\Program Files\Integra OBC\share\obc\manual` |

### macOS {#command-line-files-macos}

| Program | What | Where |
|------|--------------|--------------------------|
| Editor, Control | Settings of OBC Editor and OBC Control, with the database login ([Settings kept by the editor](#editor-settings-files), [OBC Control's keys](#control-files)) | `~/Library/Preferences/com.integra.OBC Editor.plist` |
| Editor, Control | Thumbnails of database files (a cache; may be deleted) | `~/Library/Caches/Integra/OBC Editor/thumbnails` |
| Editor, Control | OBC Control projects | `*.obcctl` files wherever they are saved, or files in OBC Database ([The project file](#control-project-file)) |
| Renderer | Configuration file, instance 1 (*n*: `obc-renderer-<n>.conf`) ([Configuration file](#renderer-config)) | `~/.config/Integra/obc-renderer.conf` |
| Renderer | Log file, rotated (`obc-renderer-<n>.log` for instance *n*) ([Logs](#renderer-logs)) | `~/.local/state/obc/logs/obc-renderer.log` |
| Renderer | Crash logs, console history | `~/.local/state/obc/` |
| Renderer | Snapshots (`snapshot.directory`) | `~/.local/share/Integra/obc-renderer/snapshots` |
| Renderer | Clip files of the Clip channels (`clipin.root`) | `~/Library/Application Support/obc/clips` |
| Renderer | Your plugins ([Installing third-party plugins](#editor-plugins-installing)) | `~/Library/Application Support/Integra/OBC/plugins` |
| Renderer | The installation's plugins | `OBC Editor.app/Contents/Resources/plugins` |
| Renderer | Plugins in quarantine (`plugin-faults.jsonl`) | `~/Library/Application Support/Integra/OBC/state` |
| Renderer | Compiled shaders (a cache; may be deleted) | `~/Library/Caches/Integra/OBC/shaders` |
| Database | Data folder: the database, its `obc-db.conf`, `backups/`, `logs/obc-db.log` ([The data folder](#database-data)) | `~/Library/Application Support/obc-db` |
| Database | The tray's setting (`obc-db-tray.conf`) | `~/Library/Preferences/obc-db-tray.conf` |
| Database | The first error lines of a server the tray starts | `~/Library/Caches/obc-db-tray/serve-stderr.log` |
| Database | **Start at login** of the tray | — (*Login Items* in System Settings) |
| Manual | The installed manual (HTML pages; the PDF `integra-obc-manual.pdf` when it was installed with them) | `OBC Editor.app/Contents/Resources/manual`, `OBC Control.app/Contents/Resources/manual` |

Neither program writes a log file: the editor writes its messages to the terminal it was
started from (standard error), OBC Control to its [Log](#control-log) panel.

The programs look for the manual in the folder of `OBC_MANUAL_DIR`, then in
`share/obc/manual` next to their own `bin` folder (`Contents/Resources/manual` on macOS),
then in the `obc/manual` folder of the system's shared data folders (on Linux
`~/.local/share/obc/manual`, `/usr/local/share/obc/manual`, `/usr/share/obc/manual`).
Without a manual the Help menus have no **OBC Manual** entry and F1 does nothing; **Manual
(PDF)** is offered only when the PDF is in the manual's folder.
