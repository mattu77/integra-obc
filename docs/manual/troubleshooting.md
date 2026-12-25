# Troubleshooting {#troubleshooting}

This chapter collects the common problems of the four programs and what to do about them.
The chapters on the programs end with tables of their own problems:
[OBC Database](#database-troubleshooting) and [OBC Control](#control-troubleshooting).
When nothing here helps, the [logs](#troubleshooting-logs) usually say why, and
[Reporting a problem](#troubleshooting-reporting) says what to send.

## The editor shows no picture {#troubleshooting-no-view}

OBC Editor draws nothing itself: the Scene Editor shows the picture of its renderer
([Connecting to a renderer](#editor-connect-renderer)). When there is no picture, the
Scene Editor shows a notice and the renderer button of the top bar turns dark red; the
status bar names the state of the connection.

| What the Scene Editor shows | What to do |
|---|---|
| *No renderer on 127.0.0.1:6999* with **Retry** and **Start renderer** | No renderer answers on the editor port the editor was told to use (`--launch never`, or a renderer that stopped). **Start renderer** starts one on this computer; **Retry** tries the same address again; **Connect to Renderer…** in the main menu chooses another one. |
| *Renderer did not start: …* with **Show log** | The renderer the editor started ended before it was ready. **Show log** has its last lines and the path of its log file; the reason is usually [a port in use](#troubleshooting-ports) or [the graphics card](#troubleshooting-gpu). See [The renderer does not start](#troubleshooting-renderer). |
| *Port 6999 is in use by another renderer.* with **Connect to it** and **Start OBC Renderer on other ports** | A renderer, or another program, holds the default editor port. **Connect to it** works with that renderer; the other button starts a renderer of the editor's own on free ports. |
| *The renderer stopped.* with **Restart renderer** and **Show crash log** | The editor's own renderer ended (or crashed). **Restart renderer** starts it again; **Show crash log** shows the [crash log](#renderer-logs) of that run when there is one. |
| *The renderer stopped.* with **Reconnect** | A renderer the editor did not start (another computer, an on-air renderer) went away. **Reconnect** when it runs again. |
| The connection is fine, but the Scene Editor stays black | No scene is open (open one from the [Asset View](#editor-asset-view)), the camera looks away from the scene, or the scene is loading (the status bar shows its progress). |

With a renderer on another computer the picture comes as a video stream over the network
(the status bar says which kind of picture it is), with more delay than the shared picture
of a renderer on the same computer.

## Cannot log in to the database {#troubleshooting-login}

OBC Editor and OBC Control log in with the [login window](#editor-login); the renderer
the editor starts gets the same login from the editor; an on-air renderer logs in with its
configuration (`[hub]`).

| Problem | What to do |
|---|---|
| The login window cannot connect | OBC Database must run on the computer given as **Server:** — the [tray](#database-tray) shows its state, `obc-db status` too. The port is the naming port, 19396 for OBC Database; the **Server name:** must be the database's (default `VizDbServer`; the tray's **Copy connection settings** gives `server@host:port`). |
| It connects from this computer but not from others | Both client ports, 19396 and 19397, must be open in the database computer's firewall, and the server must listen on the network (`server.listen` not `127.0.0.1`); behind NAT set `server.advertise` ([Configuration file and ports](#database-config)). |
| The login fails because of the user or the password | The window shows the reason under the fields. Check the user on the [Users & Groups](#database-web-users) page of the web interface. A forgotten Admin password: on the database computer, `obc-db user passwd Admin`. A user made with `--no-password` needs a password first. |
| The editor works offline after **Work Offline** | Log in with **Log in…** in the Asset View or the asset server menu of the top bar. Scenes cannot be opened or saved until then. |
| A remembered password no longer works | **Forget Saved Password** in the asset server menu (OBC Editor) or the **Database:** menu (OBC Control), then log in again. Both programs share the remembered login ([Logging in to the database](#control-database-login)). |
| The editor is logged in, but its renderer cannot load scenes | The renderer logs in by itself with the editor's login. `DATABASE STATUS` in the [console](#renderer-console-commands) answers `DISCONNECTED` while it is not logged in; it keeps trying in the background. |
| An on-air renderer does not log in | Its `[hub]` section or `--hub user@host:port/server` names the database; the password comes from `OBC_GH_PASSWORD` or from the file named by `hub.passwordFile`, which only its owner may read: the renderer refuses a file others can read ([Configuration file](#renderer-config)). |

## The renderer does not start {#troubleshooting-renderer}

A renderer started in a terminal prints why it stops; one started by the editor shows it
under **Show log**; one started as a service writes it to the journal
(`journalctl --user -u obc-renderer@1`). Its exit code says what kind of problem it is
([Running the renderer](#renderer-running)):

| Exit code | Meaning and what to do |
|---|---|
| 2 | A configuration error: a bad value in the configuration file or on the command line. The message names the key, the value and what is allowed. `obc-renderer --print-config` shows the configuration the renderer would use; `--help-config` lists every key. |
| 3 | A port cannot be opened: the command port (6100), or in edit mode an editor port (6999, 6998). Another renderer runs already, or another program uses the port. See [Ports in use](#troubleshooting-ports). |
| 4 | No usable graphics card or graphics API. See [Graphics card, Vulkan and OpenGL](#troubleshooting-gpu). |

A renderer that cannot reach its database does not stop: it starts without it and keeps
trying. A renderer that crashes writes a crash log (below) before it ends.

### Graphics card, Vulkan and OpenGL {#troubleshooting-gpu}

OBC Renderer draws with Vulkan on Linux and Windows and with Metal on macOS
([Graphics cards and APIs](#renderer-gpu)). The first line of its console names the card
and the API in use, for example **GPU *card name* (Vulkan)**.

* **No Vulkan driver at all:** the renderer uses OpenGL by itself.
* **A Vulkan driver that does not work** (an old card, a broken driver, a remote desktop
  without a GPU): the renderer ends with exit code 4. Use OpenGL: `render.backend = gl` in
  the [configuration file](#renderer-config), or for one run `OBC_RHI=gl` (for the editor's
  own renderer: `OBC_RENDERER_ARGS="--set render.backend=gl"` or `OBC_RHI=gl` in the
  editor's environment, which the renderer inherits).
* **Several cards:** `render.device` chooses the Vulkan card by its number (0 = the first).
* **The editor's own picture views** follow `OBC_RHI` too: with `OBC_RHI=gl` in the
  editor's environment they draw with OpenGL.
* **No display** (a server, a service, `--headless`): window outputs and the console window
  stay off; streams and display outputs still work.
* **Modern scenes look different from another computer:** ray-traced reflections need a
  card that traces rays; elsewhere `render.reflections = raytraced` falls back to screen-space
  reflections.

### Ports in use, several renderers {#troubleshooting-ports}

| Port | Used by | When it is taken |
|---|---|---|
| 6100 | OBC Renderer's command port | The renderer ends with exit code 3. |
| 6999, 6998 | OBC Renderer's editor ports | Edit mode: exit code 3. On-air mode: the renderer runs on without them (no editor can connect) and says so in its console. |
| 50007–50009, 50010, 60000–60031, 7476 (UDP) | MUX, still previews, GFX channels, command feedback | Logged in the console and left closed; the renderer runs on. |
| 19396, 19397, 19399 | OBC Database (clients, web interface) | `obc-db serve` ends with exit code 4 ([Database troubleshooting](#database-troubleshooting)). |
| 9200 | OBC Control's REST API and web panel | The status bar indicator turns red, *failed*: choose another port in **Remote Access**. |

To run **several renderers on one computer**, give each its own instance number,
`--instance <n>`: it gets its own configuration file, log and console history, and its
default ports move: the command, editor, MUX and still-preview ports by 10 × (*n* − 1)
(instance 2: command port 6110, editor ports 7009 and 7008) and the 32 GFX ports by
32 × (*n* − 1) (instance 2: 60032–60063). A port set to another value in the configuration
file or on the command line stays where it is
([Several renderers on one computer](#renderer-instances)). A renderer OBC Editor starts
with `--engine spawn` takes the standard ports (command port 6100, so control programs such
as OBC Control find it at the same port every time) when they are free. When another renderer
holds them, it uses free ports and leaves the MUX, still-preview and feedback ports to that
renderer, so it never collides with one.

## Plugins are missing {#troubleshooting-plugins}

The Plugins panel lists what the renderer has loaded ([Working with plugins](#editor-plugins)).

**The scene uses plugins that the renderer does not have.** When a scene opens, OBC Editor
asks the renderer which of the scene's plugins it has no plugin for, and names them in a
notice above the Scene Editor: *This scene uses plugins that the renderer does not have:
…*, geometry and shader plugins marked as such, with **Help** (this section) and
**Dismiss**. The status bar names them too, and the editor's log has the full list. The
missing plugins stay in the scene with all their values and are saved with it; they are
only not drawn (a missing geometry plugin leaves its container empty, a missing container
plugin does not act). The notice comes once per scene and renderer; it goes away with
**Dismiss** or when a scene without missing plugins becomes the current one. With a renderer
that cannot answer the question (a Viz Engine) no notice appears.


* **Only the built-in properties, no plugins at all:** the renderer found no plugin
  folder. The packages install the plugins with the programs (`/usr/lib/obc/plugins` on
  Linux, `plugins` next to the programs on Windows, inside `OBC Editor.app` on macOS). A
  build installed from source with `cmake --install` must install the `plugins` component
  too (`cmake --install <build> --component plugins`).
* **A third-party plugin is missing:** it must be an OBC plugin bundle
  (`<Name>.obcplugin`) in one of the [plugin folders](#editor-plugins-installing), and the
  renderer must be restarted after copying it. The renderer's console and log say why a
  bundle was refused (an invalid manifest, another plugin interface version, no library
  for this platform); `obc-plugin-check <bundle>` checks it.
* **A plugin disappeared after a crash:** a plugin that crashes is put in quarantine and
  not loaded again; it is listed in `plugin-faults.jsonl` ([Files and
  folders](#command-line-files)). Delete its line there to try it again.
* **A plugin is not offered for this scene:** the Plugins panel shows only what the scene's
  pipeline draws: classic shaders and classic materials for Legacy scenes, material
  definitions for Modern ones ([Legacy and Modern scenes](#concepts-scene-versions)).

## Fonts are missing or texts look wrong {#troubleshooting-fonts}

* **Legacy and Modern texts use different fonts:** a Legacy text uses a classic font (the
  **F** tab of the Asset View), a Modern text a font face (**FF**) of an imported font file
  (**FL**). Dropping the other kind on a text is refused with a message
  ([Texts and fonts](#editor-assets-texts)).
* **A font is not in the list:** import the font file with
  [Font Management](#editor-assets-fonts); fonts imported by another editor appear after
  **Refresh** in **Browse Fonts**, which makes the renderer read its list again.
* **Some characters show in another typeface:** the font has no glyph for them; the
  renderer draws them with the system's default font. Use a font that has them.
* **Texts are wrong only on another computer or database:** fonts are assets of the
  database. Move scenes between databases with an [archive](#editor-archive), which takes
  the fonts and the other assets along.

## Scenes made with Viz Artist {#troubleshooting-scenes}

OBC opens scenes in the formats of the Viz Artist and Viz Engine family, from the database
or from archives (`.via`, [Archives](#editor-archive)).

* **Which pipeline:** each scene keeps its pipeline, Legacy (V3) or Modern (V4); older
  scenes are Legacy scenes ([Legacy and Modern scenes](#concepts-scene-versions)). The
  pipeline decides which properties and plugins the scene can use.
* **A plugin of the scene is not drawn:** OBC Renderer draws the plugins it has (the
  [Plugin reference](#plugins) lists the ones shipped); the editor names the missing ones
  when the scene opens. Plugins of other vendors must be available as OBC plugins
  ([above](#troubleshooting-plugins)).
* **Not every function is available yet:** a command of the original that OBC does not
  have answers with an error that says *not available in OBC*; the console shows it.
* **Scenes going back to Viz Artist:** **Save as Viz** ([Configuration](#editor-configuration))
  makes the renderer name Viz 5.3 as the program that saved them, instead of Integra OBC.

## Script errors {#troubleshooting-scripts}

Scripts are compiled by the renderer and run there ([Scripts](#editor-scripts)).

* **A compile error:** the status line under the Script Editor shows it in red with the
  line and the column, and the editor jumps to that line ([The Script
  Editor](#editor-scripts-editor)).
* **The script stopped while running:** the status shows **error** with the reason: a
  callback ran longer than 250 ms (**script stopped: time limit exceeded in** …), or
  procedures called each other more than 200 levels deep. Fix the script and press
  **Compile and Run** again ([Compiling, running and stopping
  scripts](#editor-scripts-running)).
* **A function does nothing:** functions that read or write files, open network
  connections, start programs or read the keyboard compile but do nothing in OBC, for
  safety.
* **Finding out what a script does:** `Println` writes to the renderer's console (channel
  *Script*) and to the editor's status bar; tracepoints record the values of the variables
  on the **Debug** tab.

## Logs and diagnostics {#troubleshooting-logs}

| Program | Where its messages go |
|---|---|
| OBC Renderer | The [console](#renderer-console) and the log file `~/.local/state/obc/logs/obc-renderer.log` (`obc-renderer-<n>.log` for instance *n*), rotated at 10 MB; under systemd the journal too. `communication.log = all` adds every command. After a crash: `renderer-<n>-crash-<time>.log` in `~/.local/state/obc`. The console command `clog` writes a snapshot of the state, the last commands and the last lines ([Logs](#renderer-logs)). |
| OBC Editor | The terminal it was started from (standard error). **Log Renderer Commands** in the main menu (or `OBC_LOG_COMMANDS=1`) adds every command sent to the renderer with its answer. The messages of its renderer are in the renderer's log; **Show Commands** (Alt+C) opens that renderer's console. |
| OBC Database | `logs/obc-db.log` in the [data folder](#database-data), the [Log](#database-web-log) page of the web interface, **Show log…** in the tray; the terminal or the service's journal. The [Journal](#database-web-journal) page records what users changed. A server started by the tray that fails at once: `~/.cache/obc-db-tray/serve-stderr.log`. |
| OBC Control | The [Log](#control-log) panel of its window: every command sent and every answer, errors in red. It writes no file. |

The folders on Windows and macOS are in [Files and folders](#command-line-files).
`obc-renderer --print-config` shows the configuration in effect (passwords masked);
`obc-db status` the state of the database server; `obc-renderer --list-monitors` and
`--list-encoders` what the computer offers for outputs.

## Reporting a problem {#troubleshooting-reporting}

Report problems on the project's GitHub page,
[github.com/mattu77/integra-obc](https://github.com/mattu77/integra-obc/issues) (**Issues**).
A useful report has:

* the version (**About** in OBC Editor, OBC Control and the tray; `obc-renderer --version`) and the system
  (Linux distribution, Windows or macOS version, the graphics card and its driver — the
  first line of the renderer's console);
* what you did, what you expected and what happened, step by step;
* the renderer's log file, its crash log when there is one, or a `clog` snapshot taken
  right after the problem; for OBC Database the lines of `obc-db.log` around the time;
* the scene, when the problem is in one scene and it may be shared (an archive made with
  **Archive…** holds it with its assets).

Remove passwords, stream keys and anything private from what you send: configuration
files, logs and scenes may hold addresses, user names and keys.
