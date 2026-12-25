# OBC Renderer {#renderer}

OBC Renderer (`obc-renderer`) draws the scenes and sends the picture to its outputs:
windows, displays taken from the desktop, and SRT or RTMP streams. It takes commands on
its *command port* (6100), in the language of the Viz Engine family, so control programs
written for that family drive it unchanged. It has no editing tools of its own: OBC Editor
edits scenes *in* a renderer, through the renderer's editor port.

The renderer's only window of its own is the **console**, a terminal-like window with the
messages of the renderer and the commands it receives ([below](#renderer-console)). The
picture goes to its [outputs](#renderer-outputs); in OBC Editor the Scene Editor and the
program monitor show the same renderer's picture.

## Running the renderer {#renderer-running}

There are three ways to run a renderer:

* **With OBC Editor.** The editor started from the menu (or with `obc-editor --engine
  spawn`) starts a renderer of its own, in [edit mode](#renderer-modes), on the same
  computer, and passes it the database login. That renderer belongs to the editor: it
  quits a while after the editor quits (`process.orphanTimeout`, 60 s, unless the renderer
  is on air), and its console window opens with **Show Commands** (Alt+C) in the editor.
  The editor can also connect to a renderer that already runs, on this computer or another
  one ([Connecting to a renderer](#editor-connect-renderer)).
* **On its own, on air.** The **OBC Renderer** menu entry (`obc-renderer --mode onair`)
  starts a renderer for a play-out machine: its outputs open at once and it waits for
  commands from OBC Control or another control system. OBC Editor can connect to it too.
* **As a service** without a desktop session, on Linux ([below](#renderer-service)).

A renderer reads its [configuration file](#renderer-config) at start; options on the
command line override the file. It logs in to the database given there (`[hub]`) or by
`--hub`; when the database cannot be reached it starts anyway, without it, and keeps
trying in the background (`DATABASE STATUS` answers `DISCONNECTED` until then).

```
obc-renderer --mode onair --hub Admin@dbserver --fullscreen=DP-1
obc-renderer --mode edit --offline --asset-dir ~/scenes --window
```

The database password never goes on the command line: it comes from the environment
variable `OBC_GH_PASSWORD` or from a file named by `hub.passwordFile` that only its owner
can read (the renderer refuses a file others can read).

**When it is ready** the renderer prints `obc-renderer: listening on port 6100` and, once
it has drawn its first frame, a line `READY gui=<port> binary=<port> view=<…> pid=<pid>`
(for programs that start it). It stops cleanly on Ctrl+C in its terminal, on SIGTERM, on
**quit** in its console, or on `MAIN EXIT` when the configuration allows it: it stops
accepting commands, closes its outputs and its scenes (without saving them) and logs out
of the database, within 5 seconds.

**Exit codes:**

| Code | Meaning |
|---|---|
| 0 | A clean shutdown. |
| 2 | A configuration error: a bad value in the file or on the command line (the message names the key, the value and what is allowed). |
| 3 | The command port, or in edit mode the editor port, cannot be opened (another program uses it). |
| 4 | No usable graphics card or graphics API. |

### Command-line options {#renderer-options}

Every option overrides the configuration file. `obc-renderer --help` prints this list;
the [command-line reference](#command-line-renderer) has all programs.

**Configuration**

| Option | What it does |
|---|---|
| `--config <file>` | The configuration file (default `~/.config/Integra/obc-renderer.conf`, `obc-renderer-<n>.conf` for instance *n*). A file given here must exist. |
| `--instance <n>` | The instance number (default 1): which configuration file, log file and console history, and the default editor, MUX and preview ports ([several renderers](#renderer-instances)). |
| `--set <section.key>=<value>` | Sets any key of the configuration, for example `--set program.format=1080P_5000_SMPTE424M`. Repeatable. |
| `--print-config` | Prints the effective configuration (file and options together) and quits. Passwords and stream keys are masked. |
| `--help-config` | Lists every key with its default and meaning, and quits ([the keys](#renderer-config-keys)). |

**Program and ports**

| Option | What it does |
|---|---|
| `--format <id>` | The [video format](#renderer-formats) (default `1080I_5000_SMPTE274`). `--list-formats` lists them. |
| `--clock <clock>` | What paces the program: `auto`, `internal`, `window:<id>` or `display:<id>` ([clock](#renderer-formats)). |
| `--port <n>` | The command port (default 6100; 0: any free port). |
| `--listen <address>` | The address of the command port (default `0.0.0.0`, every network). |
| `--no-mux` | Closes the MUX ports (50007–50009), the still-preview port (50010) and the GFX ports. |
| `--feedback-port <n>` | The UDP port command feedback is sent from (default 7476; 0: any free port; `none`: off). |

**Editor ports and life cycle**

| Option | What it does |
|---|---|
| `--mode <mode>` | The start mode, `edit` or `onair` (default `onair`; the editor starts its renderer in `edit`). See [Edit and on-air modes](#renderer-modes). |
| `--gui-port <n>`, `--gui-binary-port <n>` | The editor port and its binary channel (default 6999 and 6998; 0: any free port). |
| `--gui-listen <address>` | The address of the editor ports (default `127.0.0.1`: editors on this computer only). |
| `--orphan-timeout <s>` | How long a renderer owned by an editor stays after that editor left, when it is not on air (default 60; 0: it never quits). |
| `--with-editor[=<args>]` | Once the renderer is ready, starts OBC Editor connected to it, as its owner (with the given editor options). The editor is not started again when it quits. |
| `--console`, `--no-console`, `-C` | Show or do not show the [console window](#renderer-console) (default: shown when there is a display). |
| `--console-stdin`, `--no-console-stdin` | Read [console commands](#renderer-console-commands) from the terminal the renderer runs in (default: when its input is a terminal). |
| `--reload <pid>` | Windows: the running renderer with this process id reads its configuration again, as SIGHUP does on Linux and macOS. |
| `--ready-fd <fd>`, `--owner-pid <pid>`, `--hub-password-fd <fd>`, `--hub-login-fd <fd>` | Used by OBC Editor when it starts a renderer: where the READY line goes, which editor owns the renderer, and the inherited pipe the editor sends the database login through. Not for manual use. |

**Outputs**

| Option | What it does |
|---|---|
| `--window[=<monitor>]` | A window output (the section `[output.window1]`), on the given monitor. |
| `--fullscreen[=<monitor>]` | The same in full screen. |
| `--srt <url>` | An SRT stream output (`[output.srt1]`): `srt://host:port`, with `?mode=caller` or `?mode=listener` and optionally `&latency=<µs>`. |
| `--rtmp <url>` | An RTMP or RTMPS stream output (`[output.rtmp1]`): `rtmp://host/app/key`. |
| `--no-outputs` | Leaves out the outputs of the configuration file (`--window`, `--srt` and the others still add theirs). |
| `--list-monitors` | Lists the monitors (connector names, sizes, refresh rates) and quits. |
| `--list-encoders` | Tries the NVENC, VAAPI and software encoders at the program format, shows what `auto` picks, and quits. |

**Assets**

| Option | What it does |
|---|---|
| `--hub <user>@<host>[:<port>][/<server>]` | The database to log in to (password: `OBC_GH_PASSWORD` or `hub.passwordFile`). |
| `--offline` | No database. |
| `--asset-dir <folder>` | Scenes from a folder of `.vdb` / `.via` files instead of a database. |
| `--load <layer>:<scene>` | Puts a scene on a layer at start: `back`, `main` or `front` (or 0, 1, 2) and the scene's path, for example `--load main:/Demo/simple_vs`. Repeatable. |
| `--start` | Starts the directors of the scenes loaded at start. |

**Process**

| Option | What it does |
|---|---|
| `--headless` | No display: no windows, no console window (window outputs stay off; streams and display outputs still work). Without a display (no `DISPLAY` or `WAYLAND_DISPLAY` on Linux) the renderer is headless anyway. |
| `--log-level <level>` | The least important messages written: `debug`, `info`, `warning` or `error` ([logs](#renderer-logs)). |
| `--log-file <file>` | The log file (`off`: none). |
| `--stats <seconds>` | Seconds between statistics lines in the log (0: none). |
| `--doc-shots <folder>` | Saves the pictures of this chapter (the console window) into the folder and quits; used to make the manual. |
| `--version`, `--help` | The version, or the list of options. |

**Benchmark**

`--bench --bench-scene <scene> [--bench-phase P1|P2] [--bench-seconds <n>] [--bench-warmup
<s>] [--bench-out <folder>]` measures the renderer: it puts the scene on the main layer,
leaves it still (`P1`) or plays it in a loop (`P2`, the default) for *n* seconds (default
60) after a warm-up (default 3 s), and writes the frame timings and whether they keep the
frame rate as JSON.

### Several renderers on one computer {#renderer-instances}

Each renderer on a computer is an *instance* with its own number (`--instance <n>`): its
own configuration file (`obc-renderer-<n>.conf`), log file and console history, and its
default ports move so that it starts next to the others without changes to its file:

| Ports | Instance 1 | Instance *n* | Instance 2 |
|---|---|---|---|
| Command port | 6100 | 6100 + 10 × (*n* − 1) | 6110 |
| Editor ports | 6999, 6998 | + 10 × (*n* − 1) | 7009, 7008 |
| MUX and still-preview ports | 50007–50010 | + 10 × (*n* − 1) | 50017–50020 |
| GFX ports | 60000–60031 | + 32 × (*n* − 1) | 60032–60063 |

Only a port left at its default moves; a port set to another value in the file or on the
command line is used as set. Programs that talk to instance *n* (OBC Control, other
renderers sending to its GFX channels) use its moved ports.

## Edit and on-air modes {#renderer-modes}

A renderer is in one of two modes; the console's title shows which (**EDIT** or
**ON AIR**):

| | Edit mode | On-air mode |
|---|---|---|
| Started by | OBC Editor (its own renderer), `--mode edit` | the menu entry, the service, `--mode onair` (the default) |
| Outputs | closed | the enabled outputs of the configuration run |
| Program | drawn when something changes | drawn at every frame of the format, paced by the clock |
| Editors' views | at full rate | slowed down or paused (`view.onAirMaxFps`) so that the program keeps its rate |
| `MAIN IS_ON_AIR` | `0` | `1` |

The layers, their scenes and the program clock keep running when the mode changes; only
the outputs open or close. An editor switches its renderer with **On Air** (F11) and back
with **Workspace** ([On Air](#editor-onair)); a control program can use `MAIN ON_AIR ON`
and `MAIN ON_AIR OFF`. Who may switch over the editor port is set by
`gui.allowModeSwitch`: only the editor that owns the renderer (`owner`, the default) or
any editor (`any`).

**Ownership.** The editor that started a renderer owns it. Only the owner may switch it on
or off air (by default), change its outputs and quit it (`gui.allowExit`). When the owner
quits while the renderer is on air, the renderer stays on air with its scenes; off air it
waits `process.orphanTimeout` seconds for an editor to take it over, then quits. Another
editor that connects in that time takes it over with its scenes.

## The console {#renderer-console}

![The console window with a few commands sent from its input line and their answers](images/renderer-console.png){width=100%}

The console window shows what the renderer does: its start-up lines, connections, loaded
scenes, warnings and errors, and, when asked, every command it receives with its reply.
It has three parts: the **filter bar** at the top, the **text area**, and the **input
line** (`# `) at the bottom, where [console commands](#renderer-console-commands) are typed.

The window opens when the renderer starts on a computer with a display (`console.show`,
`--no-console`). Closing it only hides it: the renderer keeps running. It comes back with
**Show Commands** (Alt+C) in OBC Editor (`MAIN SHOW_COMMANDS 1`), which also turns the
command lines on and keeps the window above the others; `MAIN SHOW_COMMANDS 0` turns them
off and minimises the window. With `console.showOnError` a hidden console shows itself
again when an error is logged. Its title is **OBC Renderer [*n*] — EDIT** or **— ON AIR**
(`console.title` changes the first part).

The renderer OBC Editor starts has this window too. For a renderer on another computer the
editor has the same view in its [Renderer Console](#editor-dock-renderer-console) panel.

### The filter bar {#renderer-console-filters}

![The filter bar](images/renderer-console-filter-bar.png){width=100%}

| Control | What it does |
|---|---|
| **Commands** | Shows the command lines: each command a client sends and the renderer's reply. Off by default (`console.showCommands`); also `show commands on` and `show commands off`. |
| **Internal** | Shows the commands that come from no connection: those of scripts and of the renderer itself (`console.showInternal`). |
| **Broadcasts** | Shows the messages the renderer sends to every connected editor at once (`console.showBroadcasts`). |
| **Replies** | Shows the reply lines under the command lines (on by default). |
| **Level:** | The least important messages shown: **Trace**, **Debug**, **Info** (the default, `console.level`), **Warning** or **Error**. |
| **Channel:** | Only the lines of one channel: **all**, **system** (the renderer itself), **6999** (editors' text channel), **6998** (editors' binary channel), **6100** (the command port), **view** (the editors' view channel), **script** or **console** (this window). |
| **Client:** | Only the lines of one client. Clicking a client tag (`#n`) in the text area selects that client here. |
| **Find:** | Shows only the lines that contain this text. Enter (or F3) jumps to the next match. |
| **Help** | **OBC Manual** (F1) opens this chapter; **Manual (PDF)** the PDF manual. Shown when the manual is installed. |

**F2** hides or shows the filter bar; **Ctrl+F** shows it and puts the cursor into
**Find:**; **Esc** there goes back to the input line.

### The text area {#renderer-console-text}

Each line starts with its time and its level (`[I]` information, `[W]` warning, `[E]`
error, `[D]` debug, `[T]` trace), in colour by kind. Long lines wrap to the window's width.
The area follows the newest line; after scrolling up, a marker **▼ *n* new lines (End)**
counts what arrived since.

| Key or mouse | What it does |
|---|---|
| Mouse wheel, PgUp, PgDn | Scroll. |
| Home, End | The oldest line, the newest line (End also follows new lines again). |
| Drag with the mouse | Selects lines. Ctrl+C or Ctrl+Shift+C copies them. |
| Enter or double-click on a selected line | Shows or hides the full text of a reply that was cut (`console.maxLineBytes`). |
| F3 | The next line that matches **Find:**. |

The window keeps the last 100 000 lines (`console.scrollback`); the [log file](#renderer-logs)
keeps everything. `console.theme` chooses the colours (`dark`, or `original`, black text
on grey); `console.font` the font.

### The input line {#renderer-console-input}

The input line takes [console commands](#renderer-console-commands); `send <command>` sends
a renderer command. Enter runs the line; a known word typed in the wrong case is corrected
first (`main version` becomes `MAIN VERSION`).

| Key | What it does |
|---|---|
| Up, Down | The earlier lines (the last 1000 are kept between runs, per instance). |
| Tab | Completes the word at the cursor: console commands, and after `send` the locations, sub-locations and commands of the renderer's language, with the arguments of a known command. |
| Tab, Shift+Tab, arrows, PgUp, PgDn | While the completion is open: choose a word. Enter takes it; Esc closes the list and restores the line. |
| Esc | Clears the line. |
| Left, Right, Home, End, Backspace, Delete | Edit the line. |

![Completion after `send MAIN*`: the sub-locations (blue) and the commands (red) of `MAIN`](images/renderer-console-completion.png){width=100%}

When the renderer runs in a terminal, the same console commands can be typed there
(`--console-stdin`).

## Console commands {#renderer-console-commands}

![The list of console commands (`help`)](images/renderer-console-help.png){width=100%}

| Command | What it does |
|---|---|
| `?`, `help` | Lists the console commands. |
| `send <command>` | Sends a renderer command as the console's own client and shows the answer, for example `send RENDERER*MAIN_LAYER SET_OBJECT SCENE*/Demo/simple_vs`. |
| `send -1 <command>` | The same without an answer (fire and forget). |
| `log <file>`, `log off` | Copies everything the console shows to a file, or stops. |
| `clog [<file>]` | Writes a snapshot: the start-up lines, the renderer's state, the last commands and the last lines (by default into the [logs folder](#renderer-logs), `obc-renderer-<n>_clog_<date>.log`). Useful for a fault report. |
| `clear` | Clears the window (the log file keeps everything). |
| `flush` | Writes out what the log files still hold in memory. |
| `show <what> on`, `show <what> off` | The toggles of the filter bar; *what* is `commands`, `internal`, `broadcasts` or `replies`. |
| `level <level>` | The **Level:** of the filter bar: `trace`, `debug`, `info`, `warning` or `error`. |
| `clients` | The connected clients: id, channel, address, since when, commands, owner. |
| `stats` | The latest statistics line: frame rate, frame intervals, late and dropped frames, render times, clock, outputs, clients, commands per second. |
| `quit` | Quits the renderer cleanly. On air it asks first (**The renderer is on air. Quit? (y/N)**). |

## The command port {#renderer-command-port}

Control programs drive the renderer over TCP on its command port, 6100 by default
(`communication.port`). The language and the replies are those of the Viz Engine family,
so existing control systems work unchanged; OBC's own additions are new commands only.

* A request is `<id> <command>` ended by a NUL byte; the reply is `<id> <answer>` ended by
  a NUL byte. The id is any word the client chooses; `-1` asks for no reply.
* A command names a location and what to do there, for example `MAIN VERSION`,
  `RENDERER*MAIN_LAYER SET_OBJECT SCENE*/Demo/simple_vs`, `MAIN_SCENE*STAGE START`.
* A command that fails answers with an error text (`ERROR …`).
* An example of an OBC addition: `<scene>*MISSING_PLUGINS GET` answers the plugins the scene
  uses that this renderer does not have, as `FUNCTION*<name>`, `GEOM*<name>` and
  `SHADER*<name>` separated by spaces (empty when every plugin is there); OBC Editor shows
  them when a scene opens ([Plugins are missing](#troubleshooting-plugins)).

[Concepts](#concepts-commands) shows the basics. The renderer also offers the other
ports of the family, set on the [Communication](#editor-config-communication) page of OBC
Editor's configuration or in the `[communication]`, `[mux]`, `[preview]`, `[shm]` and
`[feedback]` sections of the [configuration file](#renderer-config-keys):

| Port | Default | Use |
|----------|-------|------------------|
| Command port (TCP) | 6100 | Control programs. Optionally also UDP and multicast (`communication.udp`). |
| Editor port (TCP) | 6999, 6998 | OBC Editor (text and binary channel), this computer only by default (`gui.listen`, `gui.allow`). |
| MUX ports (TCP) | 50007, 50008, 50009 | Sessions with their own scenes, sessions sharing scenes, shared sessions with fixed names. |
| Still-preview port (TCP) | 50010 | Pictures of scenes for control programs. |
| GFX ports (TCP) | 60000 … 60031 | One per GFX channel of the main scene: a control program connected there drives that channel. |
| Shared memory (TCP, UDP, multicast) | off | Values sent to the scenes by data programs. |
| Command feedback (UDP) | from 7476 | Events (scene loaded, director stopped …) sent to the control programs that asked for them. |

A port that cannot be opened is logged and left closed; only the command port (and, in
edit mode, the editor port) stops the renderer from starting. `communication.allow` and
`gui.allow` limit who may connect; refused connections are logged in the console.

## Configuration file {#renderer-config}

The renderer reads `~/.config/Integra/obc-renderer.conf` (instance 1) or
`obc-renderer-<n>.conf` (instance *n*) at start; `~` is the user's home folder on Linux,
Windows and macOS alike (`%USERPROFILE%` on Windows), and `XDG_CONFIG_HOME` replaces
`~/.config` when it is set. Without a file the renderer starts with the defaults. The file
is text, in sections:

```
[program]
format = 1080P_5000_SMPTE424M
clock = auto

[hub]
host = dbserver
user = Admin
passwordFile = /srv/obc/gh-password

[communication]
port = 6100

[output.program]
type = window
monitor = DP-1
fullscreen = true

[output.fill]
type = srt
url = srt://0.0.0.0:9710?mode=listener
signal = fill

[livein.1]
source = srt://camera.local:9000?mode=caller
```

A key `program.format` in this manual is the key `format` in the section `[program]`.
Most keys can also be set on the command line (`--set program.format=…`), which overrides
the file. A wrong value stops the renderer with exit code 2 and a message naming the key,
the value and what is allowed; an unknown key is only warned about at start.

**Changes while it runs.** Many settings are changed from OBC Editor's
[Configuration](#editor-configuration) window, which writes them into this file: the
output format, the video outputs, the live inputs, the clip players, the ports of the
Communication page, the database's *Save as Viz*. They apply at once. After editing the
file by hand, `kill -HUP <pid>` (Linux, macOS; `systemctl --user reload
obc-renderer@<n>` for the service) or `obc-renderer --reload <pid>` (Windows) makes the
renderer read it again: the outputs, the live inputs and the clip players are applied;
other changed keys are logged as needing a restart.

`obc-renderer --print-config` prints the configuration the renderer would use, with
passwords and stream keys masked.

### Every key {#renderer-config-keys}

These tables are made from `obc-renderer --help-config`. Durations without a unit are in
seconds unless the key says otherwise; for ports, `none` closes the port and 0 picks any
free one where noted.

<!-- BEGIN renderer-config-keys: made by tools/manual/renderer-config-keys.py -->

**\[program\]** The program: its format, its clock, the scenes loaded at start, quality.

| Key | Default | Meaning |
|-----------------------------|-------------------------|----------------------------------------------|
| `format` | `1080I_5000_SMPTE274` | the program's video format (`--list-formats`; also FULLSCREEN \<rate\> or USER_DEFINED \<w\> \<h\> \<rate\> \<x\> \<y\>) |
| `aspect` | `0` | display aspect ratio, width / height (0: the format's own) |
| `onAirFormat` | *(empty)* | the output format that Adaptive Scene Design scenes prefer on air (CONFIGURATION\*FORMAT\*ONAIR; empty: none) |
| `clock` | `auto` | what paces the program: auto, internal (the computer's clock), window:\<id\> (a window output's refresh) or display:\<id\> (a display output's refresh) |
| `load.back` | *(empty)* | scene put on the back layer at start (its database path) |
| `load.main` | *(empty)* | scene put on the main layer at start (its database path) |
| `load.front` | *(empty)* | scene put on the front layer at start (its database path) |
| `start` | `false` | start the directors of the scenes loaded at start |
| `msaa` | `-1` | multisample anti-aliasing, samples per pixel (-1: the same as the editor's view) |
| `postProcessing` | `true` | post-processing as in the editor's view (has no effect yet: always as the editor's view) |
| `readyTimeout` | `5000` | milliseconds a take waits for the scene's textures and geometry to be on the graphics card |
| `uploadBudget` | `8388608` | texture bytes sent to the graphics card per frame while a taken scene warms up |

**\[hub\]** The database (asset server) the renderer loads scenes and assets from.

| Key | Default | Meaning |
|-----------------------------|-------------------------|----------------------------------------------|
| `host` | `127.0.0.1` | the database (asset server) host |
| `port` | `19396` | the database's naming port |
| `server` | `VizDbServer` | the database's server name |
| `user` | `Admin` | the database user (password: OBC_GH_PASSWORD or hub.passwordFile) |
| `passwordFile` | *(empty)* | a file holding the database password, readable only by the user |
| `saveAsViz` | `false` | saved files name Viz 5.3 as their writer instead of OBC |
| `offline` | `false` | no database: scenes only from assets.dir |

**\[assets\]** Scenes from a local folder instead of a database.

| Key | Default | Meaning |
|-----------------------------|-------------------------|----------------------------------------------|
| `dir` | *(empty)* | a local folder of .vdb / .via scene files, used instead of the database |

**\[snapshot\]** Pictures saved by the RENDERER SNAPSHOT command.

| Key | Default | Meaning |
|-----------------------------|-------------------------|----------------------------------------------|
| `directory` | *(empty)* | folder of the pictures RENDERER SNAPSHOT saves (empty: `$XDG_DATA_HOME/Integra/obc-renderer/snapshots`) |

**\[log\]** The log file and the terminal output.

| Key | Default | Meaning |
|-----------------------------|-------------------------|----------------------------------------------|
| `level` | `info` | the least important messages written to the terminal and the log file: debug, info, warning or error |
| `file` | *(empty)* | log file, rotated at 10 MB, 10 files kept (empty: `$XDG_STATE_HOME/obc/logs/obc-renderer.log`, obc-renderer-\<n\>.log for instance n; off: none) |
| `stats` | `10` | seconds between statistics lines in the log file (0: off) |

**\[render\]** The graphics card and the graphics API.

| Key | Default | Meaning |
|-----------------------------|-------------------------|----------------------------------------------|
| `backend` | `vulkan` | graphics API: vulkan (Metal on macOS) or gl (OpenGL); the environment variable OBC_RHI overrides |
| `device` | *(empty)* | the Vulkan graphics card by its index (empty: the system's choice) |
| `reflections` | `ssr` | reflections of Modern scenes (GLOBALS\*SSR): ssr (screen space) or raytraced (hardware ray tracing where the graphics card has it, else ssr; OBC_REFLECTIONS overrides) |

**\[process\]** The process: its start mode and its life with an editor.

| Key | Default | Meaning |
|-----------------------------|-------------------------|----------------------------------------------|
| `realtime` | `auto` | auto: higher priorities for the render and command threads where the system allows it; off: normal priorities |
| `mode` | `onair` | start mode: onair (outputs open) or edit (outputs closed, IS_ON_AIR answers 0) |
| `orphanTimeout` | `60` | seconds a renderer owned by an editor stays off air after that editor left, then quits (0: never quits) |

**\[gui\]** The editor ports: how OBC Editor connects.

| Key | Default | Meaning |
|-----------------------------|-------------------------|----------------------------------------------|
| `enabled` | `true` | open the editor ports (gui.port and gui.binaryPort) |
| `port` | `6999` | the editor port, text channel (0: any free port; instance n: 6999 + 10(n-1)) |
| `binaryPort` | `6998` | the editor port, binary channel for icons (0: any free port; instance n: 6998 + 10(n-1)) |
| `listen` | `127.0.0.1` | address of the editor ports (127.0.0.1: this computer only; 0.0.0.0: every network) |
| `allow` | *(empty)* | networks (CIDRs, comma-separated) whose editors may use the editor and view ports (empty: this computer only) |
| `maxClients` | `8` | editors connected at once |
| `allowExit` | `owner` | who may quit the renderer with MAIN EXIT on the editor port: owner (the editor that started it), any or never |
| `allowModeSwitch` | `owner` | who may switch between edit and on air on the editor port: owner or any |

**\[view\]** The view channel: the picture of the editors' Scene Editor and program monitor.

| Key | Default | Meaning |
|-----------------------------|-------------------------|----------------------------------------------|
| `enabled` | `true` | the view channel that gives the editors their Scene Editor picture |
| `socket` | *(empty)* | the view channel's local socket (empty: `$XDG_RUNTIME_DIR/obc/renderer-<instance>.view`) |
| `transport` | `auto` | how frames reach an editor on this computer: auto, vk-opaque-fd, win32-nt, dmabuf, shm (shared graphics or memory buffers) or encoded (the compressed stream of remote editors) |
| `port` | *(empty)* | the view channel over TCP for editors on other computers (empty: gui.port - 2 when gui.listen is not loopback, else off; none: off; 0: any free port) |
| `streamBitrate` | `20M` | highest bit rate of the compressed view stream (lowered when the network is congested) |
| `stillDelayMs` | `200` | compressed view stream: milliseconds without change before a lossless still is sent |
| `streamEncoder` | `auto` | encoder of the compressed view stream: auto (NVENC, VAAPI, then software), nvenc, vaapi or software |
| `stats` | `false` | STATS messages once a second on the view channel (diagnostics) |
| `programMonitorFps` | `0` | frames per second of the program monitor in the editors (0: every program frame) |
| `onAirMaxFps` | `0` | frames per second of the editors' views while on air (0: paused, the last frame stays) |

**\[console\]** The console window.

| Key | Default | Meaning |
|-----------------------------|-------------------------|----------------------------------------------|
| `show` | `true` | show the console window when a display exists (`--no-console`, -C: never) |
| `title` | *(empty)* | console window title (empty: OBC Renderer \[\<instance\>\]) |
| `onTop` | `false` | keep the console window above other windows |
| `showCommands` | `false` | show the command lines from the start (as MAIN SHOW_COMMANDS 1) |
| `showInternal` | `false` | show the commands that come from no connection (scripts, the renderer itself) |
| `showBroadcasts` | `false` | show the messages sent to every connected editor at once |
| `level` | `info` | the least important messages the console window shows: trace, debug, info, warning or error |
| `scrollback` | `100000` | lines the console window keeps (at most 64 MiB) |
| `maxLineBytes` | `4096` | command and reply text longer than this is cut in the console |
| `theme` | `dark` | console colours: dark, original (black on grey) or light (the same as original) |
| `textBackground` | `192,192,192` | theme original: the grey behind written text, as R,G,B (not below 150) |
| `commandFormat` | `original` | how command lines look: original (receive …) or extended (#client channel ---\> …) |
| `font` | *(empty)* | console font as Family,pointSize (empty: the system's fixed-width font in 8 x 16 pixel cells) |
| `showOnError` | `false` | show a hidden console window again when an error is logged |
| `traceSize` | `500` | last commands kept for clog snapshots and crash logs |

**\[communication\]** The command port and the other command ports.

| Key | Default | Meaning |
|-----------------------------|-------------------------|----------------------------------------------|
| `port` | `6100` | the command port (instance n: 6100 + 10(n-1)) |
| `listen` | `0.0.0.0` | address of the command port (0.0.0.0: every network) |
| `allow` | *(empty)* | networks (CIDRs, comma-separated) allowed to connect to the command port (empty: all) |
| `maxConnections` | `255` | control clients connected at once |
| `allowExit` | `false` | MAIN EXIT on the command port quits the renderer (false: refused) |
| `readOnlyHub` | `false` | commands on the command port may not write to the database |
| `versionReply` | *(empty)* | what MAIN VERSION answers after 'Version: ' (empty: 5.3.0.0 OBC \<version\>) |
| `udp` | `off` | commands over UDP and multicast too: off, udp, multicast or both (EnableUdpAndMulticast) |
| `udpPort` | *(empty)* | UDP / multicast command port (empty: the same as communication.port; UdpPort) |
| `multicastAddress` | `224.1.1.1` | the multicast group commands arrive on (MulticastIp) |
| `multicastInterface` | *(empty)* | the network interface (name or address) that joins the group (empty: all) |
| `log` | `errors` | commands written to the log file: off, errors (the failed ones) or all |
| `gfxPort` | `60000` | first GFX port: GFX channel n on gfxPort + n - 1, 32 ports (1 … 65504; none: off; instance n: 60000 + 32(n-1)) |
| `notificationsOnMuxPorts` | `false` | answer 0 ERROR … to failed fire-and-forget (-1) commands on the MUX and preview ports |

**\[shm\]** Shared-memory values: data sent to the scenes over the network.

| Key | Default | Meaning |
|-----------------------------|-------------------------|----------------------------------------------|
| `tcpPort` | *(empty)* | shared-memory values over TCP (empty or none: off) |
| `udpPort` | *(empty)* | shared-memory values over UDP (empty or none: off) |
| `multicastAddress` | `224.2.2.2` | the multicast group of shared-memory values |
| `multicastPort` | *(empty)* | shared-memory values over multicast (empty or none: off) |
| `multicastInterface` | *(empty)* | the network interface (name or address) that joins the group (empty: all) |
| `maxConnections` | `1` | shared-memory TCP connections at once (smm_thread_count) |
| `log` | `off` | log the shared-memory traffic: off, on or verbose (smm_log_mode) |

**\[feedback\]** Command feedback: events sent to control programs over UDP.

| Key | Default | Meaning |
|-----------------------------|-------------------------|----------------------------------------------|
| `port` | `7476` | UDP port command feedback is sent from (0: any; none: off; command_feedback_port) |
| `version` | `VERSION_2.8_EXT` | format of the command feedback messages (command_feedback_version) |
| `maxClients` | `64` | command feedback clients at once |

**\[mux\]** MUX sessions: control programs with their own or shared scenes.

| Key | Default | Meaning |
|-----------------------------|-------------------------|----------------------------------------------|
| `isolatedPort` | `50007` | MUX port of sessions with their own scenes (none: closed) |
| `sharedPort` | `50008` | MUX port of sessions sharing scenes (none: closed) |
| `fixedPort` | `50009` | MUX port of shared sessions with fixed names (none: closed) |
| `maxSessions` | `64` | MUX sessions at once |

**\[preview\]** Still previews of scenes.

| Key | Default | Meaning |
|-----------------------------|-------------------------|----------------------------------------------|
| `port` | `50010` | still-preview port (none: closed) |
| `currentAllLayers` | `true` | PREVIEW CURRENT draws all three layers (CurrentPreviewAllLayers) |
| `cloneScenes` | `false` | previews draw a copy of the session's scene (PreviewCloneScenes) |
| `noActions` | `false` | no script actions in preview copies (no_actions_during_preview) |

**\[livein\]** Live, Clip and GFX channels without a picture.

| Key | Default | Meaning |
|-----------------------------|-------------------------|----------------------------------------------|
| `inactiveMode` | `testcard` | what a Live, Clip or GFX channel without a picture shows: its test card (testcard), opaque black or transparent |

**\[clipin\]** The clip players of the Clip channels.

| Key | Default | Meaning |
|-----------------------------|-------------------------|----------------------------------------------|
| `root` | *(empty)* | folders the Clip channels find clip files in, separated by ';', the first that has the file wins (empty: `$XDG_DATA_HOME/obc/clips`) |
| `aliases` | *(empty)* | clip name prefixes of other computers mapped to local folders: prefix=folder, separated by ';' (D:/clips/=/srv/clips) |
| `channels` | `32` | Clip channels 1 … n that have players (the others are inactive) |
| `buffer` | `8` | frames each clip player decodes ahead |
| `loadOnSceneLoad` | `true` | a scene load gives its stored clip names to the players (clip_load_on_scene_load) |

**\[output.*name*\]** with `type = window`: a window output.

| Key | Default | Meaning |
|-----------------------------|-------------------------|----------------------------------------------|
| `type` | `window` | the output's kind: window, display, srt or rtmp |
| `enabled` | `true` | the output runs while the renderer is on air (false: kept, but off) |
| `monitor` | `primary` | the monitor: its connector name (DP-1), its index from 0, or primary (`--list-monitors`) |
| `fullscreen` | `false` | full screen on that monitor (Ctrl+F in the window switches) |
| `geometry` | *(empty)* | window position and size as x,y,w,h (empty: the program's size fitted to half the monitor) |
| `title` | `OBC Renderer — Program` | window title |
| `scale` | `fit` | how the program fits the window: fit (keeps the aspect ratio), 1:1 (pixel for pixel) or stretch |
| `vsync` | `true` | present in step with the monitor's refresh |
| `clockMaster` | `auto` | the window's refresh paces the program: auto, yes or no |
| `keyPreview` | `false` | show the key (the alpha as black and white) instead of the fill |
| `hideCursor` | `true` | hide the mouse pointer over the window |
| `overlay` | `none` | none, or performance: the performance bar drawn into the window |

**\[output.*name*\]** with `type = srt` or `type = rtmp`: a stream output; `type` and `enabled` as for a window, and:

| Key | Default | Meaning |
|-----------------------------|-------------------------|----------------------------------------------|
| `url` | *(empty)* | the address: srt://host:port with ?mode=caller, listener or rendezvous, &latency=\<us\> and &streamid=…; or rtmp(s)://host/app/key |
| `codec` | `h264` | video codec: h264, hevc or av1 |
| `encoder` | `auto` | auto (NVENC, then VAAPI, then software), nvenc, vaapi or software |
| `bitrate` | *(empty)* | CBR (12M, 6000k, 12000000); default 12 Mbit/s SRT, 6 Mbit/s RTMP |
| `gop` | `2s` | keyframe interval: seconds (2, 2s) or frames (120f) |
| `bframes` | `0` | B-frames between reference frames (0 … 2) |
| `preset` | *(empty)* | default p4 (NVENC), veryfast (x264 / x265), driver default (VAAPI) |
| `audio` | *(empty)* | audio track: silent or none (default silent for RTMP, none for SRT) |
| `interlaced` | `false` | woven fields for interlaced formats (not implemented yet: progressive at the field rate) |
| `container` | *(empty)* | fixed: mpegts (SRT), flv (RTMP) |
| `alpha` | `false` | streams carry no alpha (the key is a second stream: signal = key) |
| `signal` | `fill` | fill: the picture; key: its alpha as a black-and-white picture |
| `fill` | `shaped` | the fill's colour: shaped (premultiplied, over black) or unshaped (straight) |
| `passphraseFile` | *(empty)* | SRT passphrase file readable only by the user (else OBC_SRT_PASSPHRASE) |
| `vaapiDevice` | *(empty)* | DRM render node (default: the first whose VA driver opens) |

**\[output.*name*\]** with `type = display`: a display output (a connector taken from the desktop); `type` and `enabled` as for a window, and:

| Key | Default | Meaning |
|-----------------------------|-------------------------|----------------------------------------------|
| `connector` | *(empty)* | display output: the connector taken from the desktop (DP-3, HDMI-A-1) |
| `signal` | `fill` | fill: the picture; key: its alpha as a black-and-white picture |
| `fill` | `shaped` | the fill's colour: shaped (premultiplied, over black) or unshaped (straight) |

**\[livein.*n*\]**, *n* = 1 … 32: the source of Live channel *n*.

| Key | Default | Meaning |
|-----------------------------|-------------------------|----------------------------------------------|
| `source` | *(empty)* | empty \| /dev/videoN \| v4l2:/dev/videoN \| dshow:\<name\> \| device:\<name\> \| srt:// \| rtmp(s):// \| rtsp:// \| http(s)://….m3u8 \| udp:// \| file \| lavfi:\<graph\> |
| `width` | `0` | device capture width (0: the device's default) |
| `height` | `0` | device capture height |
| `fps` | `0` | device capture rate (0: default) |
| `pixelFormat` | *(empty)* | device pixel format (mjpeg, yuyv422 …; FFmpeg input_format) |
| `inputFormat` | *(empty)* | force an FFmpeg demuxer (mpegts, flv …) |
| `latency` | `-1` | stream buffering in ms (-1: per protocol; SRT latency, RTMP buffer, RTSP max delay) |
| `loop` | `true` | a file starts again at its end |
| `deinterlace` | `auto` | auto (interlaced frames only), on or off |
| `audio` | `off` | audio is not supported (ignored) |
| `reconnect` | `2` | seconds between attempts (streams and devices retry forever) |

<!-- END renderer-config-keys -->

## Video formats and clock {#renderer-formats}

The program has one video format: its size, frame rate, scanning and aspect
(`program.format`, `--format`). `obc-renderer --list-formats` lists them:

| Format ids | Picture |
|---|---|
| `1080I_5000_SMPTE274`, `1080I_5994_SMPTE274`, `1080I_6000_SMPTE274` | 1920 × 1080 interlaced, 50, 59.94 or 60 fields per second (the default is 1080i50) |
| `1080P_5000_SMPTE424M`, `1080P_5994_SMPTE424M`, `1080P_6000_SMPTE424M` | 1920 × 1080 progressive, 50, 59.94 or 60 frames per second |
| `1080P_23976_SMPTE274` … `1080P_3000_SMPTE274` | 1920 × 1080 progressive, 23.976, 24, 25, 29.97 or 30 frames per second |
| `720P_5000_SMPTE296`, `720P_5994_SMPTE296`, `720P_6000_SMPTE296` | 1280 × 720 progressive |
| `2160P_…_UHDTV1`, `2160P_…_4K` | 3840 × 2160 (UHDTV1) or 4096 × 2160 (4K) at 25 … 60 frames per second |
| `576I_5000_SMPTE259_PAL`, `480I_5994_SMPTE259_NTSC` | Standard definition |
| `FULLSCREEN [<rate>]` | The size of the primary monitor at the given rate (50 without one) |
| `USER_DEFINED <w> <h> <rate> <x> <y>` | Any size and rate, with an offset |

`program.aspect` sets another display aspect (width / height) than the format's own. In
OBC Editor the [Output Formats](#editor-config-output-formats) page changes the format of
a running renderer: it takes the new format at once and reopens its outputs.

**The clock** decides when the next frame is drawn (`program.clock`, `--clock`):

| Value | Meaning |
|---|---|
| `auto` (default) | The refresh of a window or display output that can pace the program, else the computer's clock. |
| `internal` | The computer's clock at the format's rate. |
| `window:<id>` | The refresh of the window output `[output.<id>]`. |
| `display:<id>` | The vertical blank of the display output `[output.<id>]`. |

The statistics line (`stats` in the console, every `log.stats` seconds in the log) shows
whether the program keeps its rate: the frame intervals, late and dropped frames.

## Outputs: windows, dedicated displays, SRT, RTMP {#renderer-outputs}

Each output is a section `[output.<name>]` of the configuration with its `type`. Outputs
run only [on air](#renderer-modes); `enabled = false` keeps an output in the file but off.
OBC Editor adds, changes and removes them on the [Video Output](#editor-config-video-output)
page and switches them on the On Air page; the renderer writes the changes into its file.

| Type | What it is |
|---|---|
| `window` | A window on a monitor of the desktop, or full screen on it (`--window`, `--fullscreen`). |
| `display` | A display connector (DisplayPort, HDMI, DVI) taken from the desktop: the renderer drives it directly, without the desktop's windows, at the program's format. |
| `srt` | An SRT stream (MPEG-TS) as caller, listener or rendezvous (`--srt`). |
| `rtmp` | An RTMP or RTMPS stream (FLV) to a streaming server (`--rtmp`). |

**Fill and key.** Every output carries either the **fill** (the picture) or the **key**
(its transparency as a black-and-white picture, for a mixer's keyer): `signal = fill` or
`signal = key`. A fill is *shaped* (premultiplied, the graphics over black; the default) or
*unshaped* (straight colour): `fill = shaped` or `fill = unshaped`. For fill and key into a
mixer, add two outputs of the same kind, one with each signal.

**Window outputs.** The window shows the program scaled to fit (`scale`), titled **OBC
Renderer — Program**. **Ctrl+F** in the window switches full screen; no other key does
anything (so that no key press can disturb the program). Closing the window hides it; the
program keeps running and the window comes back the next time the outputs open. The mouse
pointer is hidden over it (`hideCursor`); `keyPreview` shows the key instead of the fill;
`overlay = performance` draws the performance bar (also **Overlays** on OBC Editor's On
Air page). A window output does not exist on a headless renderer.

**Display outputs.** A connector with a monitor or a video converter is taken from the
desktop with **Take from desktop** on the Video Output page (it asks for the
administrator's password of the renderer's computer and stays the renderer's until that
computer restarts or **Return to desktop**). It works on a headless renderer too.

**Streams.** The encoder is chosen by `encoder`: `auto` tries NVIDIA NVENC, then VAAPI
(Intel, AMD), then software. `obc-renderer --list-encoders` shows what is
available at the program format. A receiver that is not there is retried by the output;
the program never waits for the network. The SRT passphrase comes from a file only its
owner can read (`passphraseFile`) or from the environment variable `OBC_SRT_PASSPHRASE`; an
RTMP stream key in a URL is masked in the logs and in `--print-config`.

The state of each output (open, failed and why) is in the console when the outputs open,
on OBC Editor's On Air page (**Video Output** panel) and in `MAIN*OBC_OUTPUTS` commands.

## Video inputs: live sources and clip players {#renderer-inputs}

Scenes show moving pictures from three kinds of input channels, each numbered 1 … 32;
a scene uses them as textures or as video planes ([Media Assets](#editor-props-media)).

* **Live channels** take video from a capture device of the renderer's computer (a webcam,
  a capture card) or from a stream (SRT, RTMP, RTSP, HLS, UDP), a file played in a loop, or
  a test pattern. Each channel is a section `[livein.<n>]` with its `source`; OBC Editor
  sets them on the [Live Input](#editor-config-live-input) page. The renderer opens a
  source as soon as it is set and opens it again when it is lost (`reconnect`). Audio is
  not supported.
* **Clip channels** play video files. A scene or the stage's clip keys give a channel a
  clip name; the renderer finds the file in its clip folders (`clipin.root`, by default
  `$XDG_DATA_HOME/obc/clips`; `clipin.aliases` maps the folder names of other computers to
  local ones) and plays it in step with the program. Set on the
  [Clip players](#editor-config-clip-players) page.
* **GFX channels** are graphics of the main scene that a control program drives through
  the channel's own GFX port (60000 + *n* − 1).

A channel without a picture shows its test card, black or transparent
(`livein.inactiveMode`). The console logs each source's state changes (opened, lost,
reconnecting) under **system**.

## Legacy and Modern scenes {#renderer-pipelines}

The renderer draws both kinds of scene ([Legacy and Modern scenes](#concepts-scene-versions)),
each with its own pipeline, and can show a Legacy scene on one layer and a Modern scene
on another. Nothing has to be configured for either. For Modern scenes:

* **Reflections** are screen-space by default; `render.reflections = raytraced` uses the
  graphics card's ray tracing where it has it (Vulkan), else stays screen-space. OBC
  Editor offers the choice on the [Render Options](#editor-config-render-options) page
  when the card can trace rays; it takes effect when the renderer starts again.
* **Anti-aliasing** follows the editor's view unless `program.msaa` sets the samples.

## Transition Logic {#renderer-transition-logic}

Transition Logic plays graphics through one **master scene** that stays on a renderer layer,
with **layers** that each show one object at a time and move between **states**. It is built
with the [Toggle](#plugin-toggle) plugin and ordinary directors:

* **Layer**: a container with a unique name and the Toggle function. Adding Toggle to an empty
  container gives it two sides, `<layer>,A` and `<layer>,B`, with a placeholder each (`current`
  and `other`), and the directors `<layer>,AX` and `<layer>,BX` (a one-second fade of each side)
  and `<layer>,AO` and `<layer>,BO` (they hold the loaded objects' directors). Nothing is
  created that is already there. In a nested container the prefix is the comma-joined path of
  names, at most its last 19 characters.
* **Layer director**: a director named exactly like the layer container. Its stops are the
  layer's states; the stop `O` is the out state, normally at time 0. The master is saved with
  every layer director at `O`.
* **Toggle keys**: **Default Keyframes** puts keys on the layer director that press **Out** just
  after leaving a stop and **Switch in** just before reaching the next one (in the other
  direction when the director plays backwards). A key acts only when the director plays over
  it in its direction; moving the director with `SHOW` presses nothing.
* **Objects**: scenes (or merged geometries) that the layer shows. Setting Toggle's **Object**
  loads one into the hidden side; it comes in at the next **Switch** or **Switch in** key.
  Of an object scene only the container with the **ControlObject** and everything below it
  is loaded; other containers of the scene stay out (all its directors are loaded). A scene
  without a ControlObject is loaded whole.
  Loaded objects are kept for reuse and are not saved with the master. An object whose root
  has a ControlObject with **Filter Continues** on ignores **Continue**.

A control program drives a master with commands of the Viz Engine family, for example
(`L` the layer container's name, `S` a state, the master on the main layer):

| Step | Commands |
|------|----------|
| Load the master | `RENDERER*MAIN_LAYER SET_OBJECT SCENE*<folder>/<master>` |
| Take an object into state S | `RENDERER*MAIN_LAYER*TREE*$L*FUNCTION*Toggle*object SET SCENE*<folder>/<object>`, then `RENDERER*MAIN_LAYER*STAGE*DIRECTOR*L GOTO_TRIO $<current state> $S` |
| Another object in the same state | `…*object SET …`, then `RENDERER*MAIN_LAYER*TREE*$L*FUNCTION*Toggle*switch INVOKE` |
| Continue the object | `RENDERER*MAIN_LAYER*TREE*$L*FUNCTION*Toggle*continue INVOKE` |
| Take the layer out | `…*object SET` with an empty value, then `…*STAGE*DIRECTOR*L GOTO_TRIO $<current state> $O` |

`GOTO_TRIO $A $B` finds the first place where the events A and B follow each other on the
director (stops, tags and pauses all count), jumps to A and plays to the next stop; when B comes
first it plays that part backwards from A. A pair that is not next to each other anywhere
answers *Could not find a valid section for the GOTO request*. The renderer does not remember a
layer's state: the control program passes both names.

OBC Editor builds and tries out such scenes in its [Transition Logic](#editor-transition-logic)
panel.

Not available yet: `GOTO_REL`; video channel control by Toggle (**Controls video**).

## Graphics cards and APIs {#renderer-gpu}

The renderer draws with **Vulkan** on Linux and Windows and with **Metal** on macOS
(`render.backend = vulkan`, the default). `render.backend = gl` uses OpenGL instead, for
cards or drivers without Vulkan; when no Vulkan driver is installed at all the renderer uses
OpenGL by itself. `render.device` chooses the Vulkan card by its index on a computer with several.
The first start-up line in the console names the card and the API in use, for example
**GPU *card name* (Vulkan)**. Without a usable card the renderer exits with code 4.

The environment variable `OBC_RHI` (`vulkan`, `gl`, `metal`) overrides `render.backend` for
one run.

## Logs {#renderer-logs}

Everything the console shows also goes to the **log file**,
`~/.local/state/obc/logs/obc-renderer.log` (`obc-renderer-<n>.log` for instance *n*;
`XDG_STATE_HOME` replaces `~/.local/state`), rotated at 10 MB with 10 files kept
(`log.file`, `--log-file`; `off` for none). `log.level` sets how much is written;
`communication.log` adds the commands (`all`) or only the failed ones (`errors`, the
default). A statistics line is written every 10 seconds (`log.stats`).

In a terminal the messages also go to the terminal (stderr); under systemd they go to the
journal (`journalctl --user -u obc-renderer@1`).

In `~/.local/state/obc`, besides the `logs` folder:

| File | What it is |
|---|---|
| `logs/obc-renderer-<n>_clog_<date>.log` | Snapshots written by the console's `clog` command. |
| `renderer-<n>-crash-<time>.log` | Written when the renderer crashes: its start-up lines, its state, the last commands and the last lines. Add it to a fault report. |
| `console-history-<n>` | The input line's history. |

## Running as a service {#renderer-service}

On Linux an on-air renderer can run as a systemd user service, one per instance, without
anybody logged in to a desktop: the packages install the unit
`/usr/share/obc/systemd/obc-renderer@.service` ([installation](#installation-renderer-service)).

```
mkdir -p ~/.config/systemd/user
cp /usr/share/obc/systemd/obc-renderer@.service ~/.config/systemd/user/
systemctl --user enable --now obc-renderer@1
systemctl --user reload obc-renderer@1     # read the configuration again
journalctl --user -u obc-renderer@1        # its messages
```

The service runs `obc-renderer --mode onair --instance <n> --no-console-stdin`, restarts
it when it fails, and stops it with SIGTERM. The database password comes from
`hub.passwordFile`, or from a systemd credential (`LoadCredential=` in the unit, with
`--set hub.passwordFile=%d/gh`). For the user's services to run without a login,
`loginctl enable-linger <user>` once. Without a display the renderer is headless: streams
and display outputs work, window outputs do not.

On Windows and macOS the renderer has no service of its own: start **OBC Renderer** with
the user's session (the Startup folder on Windows; *Login Items* on macOS, with
`OBC Editor.app/Contents/MacOS/obc-renderer --mode onair`). The renderer has no tray icon;
its console window is its interface.
