# OBC Editor: configuration and settings {#editor-configuration}

The Configuration window (**Config** in the top bar, **F12**) shows the settings of the
renderer the editor is connected to. Most of them belong to the renderer, not to the
editor: they are read from the running renderer each time the window opens, and a change
is sent to it. The editor's own settings are few; they are described with each page and
in [Settings kept by the editor](#editor-settings-files).

![The Configuration window with the User Interface page](images/editor-configuration.png){width=100%}

| Part | What it does |
|---|---|
| Banner | **Values come from the running Renderer. Most Renderer settings take effect only after the Renderer is restarted.** |
| **Search** | Shows only the pages whose name contains the text typed. |
| Page list | The pages this renderer offers. Click one to show it. The window opens on **User Interface**. |
| **Close** | Closes the window. Changes are already sent when they are made; there is no Apply or Cancel for the whole window. |

**Which pages are listed.** The list depends on the renderer. OBC Renderer offers
**Communication**, **Database**, **Local Settings**, **Path Aliases**, **Output
Formats**, **Scene Default Values**, **User Interface**, **Video Input: Clip players**,
**Video Input: Live Input** and **Video Output**, and **Render Options** when its
graphics card can trace rays. A page this renderer does not have is
not listed. Connected to another compatible renderer, several pages show that renderer's
values read only.

**F1** on a page opens its section below.

## Read-only settings and the badges {#editor-config-badges}

The pages **User Interface**, **Path Aliases**, **Scene Default Values** and **Local
Settings** are lists of fields, each with a badge at its right end:

| Badge | Meaning |
|---|---|
| **R** | The field is read only: the renderer's value, shown for reference (tooltip: **Read only: the Renderer's value, shown for reference.**). Such a value is changed in the renderer's own configuration. |
| **saved in the OBC Editor settings** | With OBC Renderer: the field can be edited here, and the value is kept in the settings of the user who runs the renderer (the `native/config` group of the file described in [Settings kept by the editor](#editor-settings-files)), not in the renderer's configuration file. |
| **saved in the Renderer's configuration file** | The same with another compatible renderer, which keeps the value in its own configuration file. |

To change an editable field, type the new value and press Enter (or leave the field). The
editor asks first — with OBC Renderer **This changes the setting permanently for the user
who runs the Renderer:**, with another renderer **This changes the Renderer's
configuration file permanently:**, followed by `CONFIGURATION*<key> = <value>` and
**Continue?** — and, after **Yes**, sends the value and reads it back. **No** restores the
old value.

A field that the renderer does not answer stays empty and shows **(not readable)**.

The editable fields are the default import type, the default import path and the path
aliases. Because OBC Renderer keeps them per user, they apply to all the renderers that
user starts.

The pages with their own controls (**Output Formats**, **Render Options**, **Video
Input**, **Video Output**, **Communication**) say at the top whether a change applies at
once or after a restart, and where it is kept.

## User Interface {#editor-config-user-interface}

![The User Interface page](images/editor-config-user-interface.png){width=80%}

The renderer's values that the editor uses. Only **Import default type** can be changed;
the others are read only (**R**).

| Field | What it is |
|---|---|
| **Import default type** | The type the [Import](#editor-import) window chooses when it opens for the first time: `ARCHIVE`, `IMAGE`, `GEOM`, `FONT` or `SCENE`. Later the window remembers the last type used. Editable. |
| **Default merge mode** | What **Merge** (Ctrl+M) does in the [Scene Tree](#editor-tree-group-merge); for example `M_W_ACT_EVENTS`: merge with the action channels and events. |
| **Default split mode** | What **Split** (Ctrl+Shift+M) does; `S`: split into new directors. |
| **Tree colors** | The 16 colours a container's row can have in the Scene Tree, as hexadecimal RGB values. The editor reads them when it connects and each time the Configuration window closes. |

Under the renderer's values is the editor's own option, kept in the editor's settings
(not by the renderer):

| Option | What it does |
|---|---|
| **OBC Editor: Script Editor Autocompletion** | The [Script Editor](#editor-scripts-editor) proposes names while you type. On by default. |

## Path Aliases {#editor-config-path-aliases}

![The Path Aliases page (its first rows)](images/editor-config-path-aliases.png){width=80%}

Short names for folders of the computer that files are imported from. Every field of this
page can be edited (with OBC Renderer the badge says **saved in the OBC Editor settings**).

| Field | What it is |
|---|---|
| **Default import path** | The folder the [Import](#editor-import) window shows the first time it opens (later it remembers the last folder). With OBC Renderer it is your home folder until you change it. |
| **Import 1 alias** … **Import 10 alias** | The name of an import alias, as the Import window lists it. |
| **Import 1 path** … **Import 10 path** | The folder the alias stands for. |
| **Import 1 type** … **Import 10 type** | The type the Import window chooses with that alias (`FONT`, `IMAGE`, `GEOM`, `SCENE` or `ARCHIVE`). |
| **Archive 1 alias** … **Archive 5 alias**, **Archive 1 path** … **Archive 5 path** | Names and folders for archive files (`.via`). |

An import alias with both a name and a path appears in the list above the folder tree of
the Import window as *name (type)*; a click opens its folder. An alias is also offered in
the path list of the [Asset View](#editor-asset-view).

## Scene Default Values {#editor-config-scene-defaults}

![The Scene Default Values page](images/editor-config-scene-defaults.png){width=80%}

The setting new scenes start with. It is read only (**R**).

| Field | What it is |
|---|---|
| **Renderer** | The pipeline of new scenes: **Modern** or **Legacy**. See [Legacy and Modern](#concepts-scene-versions). OBC Renderer starts with **Modern**. |

The options of an import (textures, scale, the FBX options) are chosen in the
[Import](#editor-import) window.

## Output Formats {#editor-config-output-formats}

![The Output Formats page](images/editor-config-output-formats.png){width=80%}

The picture format of the renderer's program: its size, frame rate and aspect. OBC
Renderer switches to the chosen format at once and keeps it in its configuration file
(the note at the top says so); a renderer that does not allow the change shows **Read
only: this Renderer's output format is changed in its own configuration.**

| Part | What it does |
|---|---|
| Format table | One row per format the renderer supports, with its **Name**, **Specification**, **Dimension**, **Frequency** and **Aspect**: NTSC and PAL (4:3 and 16:9), 720p, 1080i and 1080p at the usual frame rates, 2160p UHDTV1 and 2160p 4K, **Fullscreen** and **User Defined**. The current format has its button set. Click the button of another row (or double-click the row) to switch. Fullscreen and User Defined switch video input and output off (the tooltip says so). |
| User Defined settings | Shown when **Fullscreen** or **User Defined** is the format: **Width:**, **Height:**, **Frequency:** (frames per second), **Aspect:** (width / height), **Offset X:**, **Offset Y:**. A field is sent when you press Enter or leave it. Each has a reset button (**Reset**) that shows that field's value as last read from the renderer again; the other fields keep what was typed. Fullscreen changes only Frequency and Aspect. Under them: *Make sure the graphics card's refresh rate and the video hardware use compatible settings.* |
| **Adaptive Scene Design: Preferred Output Format** | The format a scene with several formats (Adaptive Scene Design) is shown in; empty (**default**) or a format the scene does not have: the scene's default format. |

After a change the note shows **The renderer uses the new format.** or **Not applied:**
and the reason. The editor reads the new format at once: the Stage's field rate and the
Scene Editor follow it.

## Local Settings {#editor-config-local}

![The Local Settings page](images/editor-config-local.png){width=80%}

| Field | What it is |
|---|---|
| **Configuration file** | The renderer's configuration file, read only. For OBC Renderer: `~/.config/Integra/obc-renderer.conf` (`obc-renderer-<n>.conf` for instance *n*); see [the renderer's configuration](#renderer-config). |

## Render Options {#editor-config-render-options}

Listed only when the renderer can trace rays with its graphics card (OBC Renderer on a
card with ray tracing support).

| Field | What it does |
|---|---|
| **Reflections** | How the reflections of the scenes' **Reflections** setting ([Scene settings](#editor-props-scene)) are computed: **Screen space (SSR)** (what the picture shows is reflected) or **Ray traced** (reflections also show objects outside the picture). |

The note under the choice says **Applies to every scene with Reflections switched on.** A
new choice is **Saved in the renderer's configuration file. It takes effect when the
renderer is started again.**

## Video Input: Clip players {#editor-config-clip-players}

![The Clip players page](images/editor-config-clip-players.png){width=80%}

The clip players of OBC Renderer. A scene names a clip for a Clip channel (in [Media
Assets](#editor-props-media) or in the stage's clip keys); the renderer finds the file and
plays it. Change the fields and press **Apply**: the renderer uses the new values at once
and keeps them in its configuration file.

| Field | What it does |
|---|---|
| **Clip root** | The folders that `<clip_root>` in a clip name stands for, separated by `;`, searched in order. By default `~/.local/share/obc/clips` (Linux). |
| **Path aliases** | Maps clip names written on other machines to folders of this one: `from=to` pairs separated by `;`, for example `D:/clips/=/srv/clips;Z:/=/mnt/z`. |
| **Usable channels** | How many Clip channels (0 … 32) the renderer opens players for. |
| **Decode ahead** | How many frames a player decodes in advance (2 … 60). |
| **A scene load gives its clips to the players** | When a scene is loaded, the clips it names are loaded into their players. |
| **Apply** | Sends the fields that changed. The line beside it shows the renderer's answer: **Applied**, **Nothing changed**, or **Not applied:** and the reason. |
| **Channel**, **Player** | The 32 Clip channels and the state of each player (for example `EMPTY`), updated every second. |

Connected to another renderer, the page is called **Video Input: Clip Input** and shows that
renderer's clip channel settings read only, one channel at a time (**Clip channel**).

## Video Input: Live Input {#editor-config-live-input}

![The Live Input page](images/editor-config-live-input.png){width=80%}

Each of the 32 Live channels of OBC Renderer can take a picture from a capture device of
the renderer's computer (a webcam, a capture card) or from a live stream (SRT, RTMP, RTSP,
HLS, UDP). The renderer opens the source as soon as it is applied and keeps it in its
configuration file; scenes only say which channel they use (in [Media
Assets](#editor-props-media)).

| Part | What it does |
|---|---|
| **A Live, Clip or GFX channel without a picture shows** | What a channel without a picture shows: **Test card**, **Black** or **Transparent**. Applies at once. |
| **Source** | The device or URL of the channel; **none** when empty. |
| **Choose…** | A menu: **Local device** (the capture devices the renderer found, or **(none found)**), **Stream URL…** (asks for a URL: `srt://host:port?mode=caller`, `rtmp(s)://host/app/key`, `rtsp://host/path`, `https://host/live.m3u8`, `udp://group:port`) and **None** (clears the field). |
| **Options…** | The channel's options (below). |
| **Status** | The state of the source, every second: green when it delivers pictures (`OK …`), red on an error. |
| **Apply** | Sends the sources that changed. The line beside it shows the renderer's answer: **Live*n*: applied**, **Nothing changed**, or **Live*n*: not applied:** and the reason. |

![The options of a Live channel](images/editor-config-live-options.png){width=50%}

**Live*n* options** (from **Options…**): a changed field is sent when you press **OK**;
a refused value is reported on the line beside **Apply**.

| Field | What it does |
|---|---|
| **Capture width (0: default)**, **Capture height** | The picture size asked of a capture device. |
| **Capture rate (0: default)** | The frame rate asked of a capture device. |
| **Device pixel format** | The pixel format asked of a capture device. |
| **Demuxer (empty: detect)** | The input format of a stream, when it cannot be detected. |
| **Stream buffering ms (-1: default)** | How much of a stream is buffered, in milliseconds. |
| **Loop a file source (true/false)** | Whether a video file given as the source starts again at its end (`true` by default). Devices and streams are not affected. |
| **Deinterlace (auto/on/off)** | Whether interlaced pictures are deinterlaced. |
| **Seconds between reconnects** | How long the renderer waits before it opens a lost source again. |

Connected to another renderer, the page shows that renderer's live input configuration read
only, one channel at a time.

## Video Output {#editor-config-video-output}

![The Video Output page](images/editor-config-video-output.png){width=80%}

The video outputs of OBC Renderer's program: streams over the network (SRT, RTMP) and
display connectors (DisplayPort, HDMI, DVI) that belong to the renderer instead of the
desktop. An output carries the **fill** (the picture) or the **key** (its transparency as
a black-and-white picture, for a mixer's keyer). The picture size and frame rate are those
of [Output Formats](#editor-config-output-formats). Outputs run while the renderer is [On
Air](#editor-onair). Changes apply at once and are kept in the renderer's configuration
file.

| Part | What it does |
|---|---|
| Output table | **Output** (its name), **Kind** (SRT, RTMP or Display), **On**, **State** and **Address / connector**. Select a row to edit it below. |
| **Add fill + key** | Adds two SRT streams, `fill` and `key`, waiting for a receiver on ports 9710 and 9711 (`srt://<this computer>:9710`). |
| **Add stream…** | Asks for a name, **SRT** or **RTMP**, and **Fill** or **Key**. |
| **Add display…** | Lists the connectors of the renderer's computer with something connected (**free for the renderer** or **a monitor of the desktop**), then asks for **Fill** or **Key**. |
| **Remove** | Removes the selected output. A stream is removed after asking (**Remove the stream …?**); a display output is removed at once. |

The fields of the selected output:

| Field | What it does |
|---|---|
| **Output is switched on** | Off: the output is kept but does not run. |
| **Signal** | **Fill** or **Key**. |
| **Fill mode** | For a fill: **Shaped (premultiplied, over black)** or **Unshaped (straight colour)**. |
| **Protocol** | **SRT (MPEG-TS)** or **RTMP (FLV)** (streams). |
| **Connector** | For a display: the connector, its state, and **Take from desktop** / **Return to desktop**. Taking a connector asks first: the monitor goes dark until the renderer is On Air, the renderer's computer asks for the administrator's password, and the connector stays the renderer's until that computer restarts or it is returned. |
| **Address** | The stream's URL, for example `srt://0.0.0.0:9710?mode=listener` or `rtmp://server/app/key`. |
| **Codec** | **H.264**, **HEVC (H.265)** or **AV1**. |
| **Encoder** | **Automatic (hardware first)**, **NVIDIA NVENC (hardware)**, **VAAPI: Intel, AMD (hardware)** or **Software**. |
| **Bit rate** | In Mbit/s; **Default (12 Mbit/s SRT, 6 Mbit/s RTMP)** at 0. |
| **Keyframe every** | The distance between key frames, in seconds. |
| **B-frames** | 0 … 2. |
| **Encoder preset** | The encoder's speed preset; empty: p4 (NVENC), veryfast (software). |
| **Audio** | **Default (silent track for RTMP, none for SRT)**, **Silent track** or **No audio**. |
| **Status** | While on air: the encoder, the bit rate, the frames sent and dropped; otherwise **the renderer is not On Air**. |

**Apply** sends the fields of the selected output. **Detect encoders** lists the hardware
and software encoders the renderer can use.

## Communication {#editor-config-communication}

![The Communication page](images/editor-config-communication.png){width=80%}

The network ports of OBC Renderer. **Changes are saved in the renderer's configuration and
apply at once**: the renderer opens the new port as soon as a field is changed. A port
that another of its ports already uses is refused, and the reason is shown in red under
the field. Connected to another renderer, the page is read only (**Read from the renderer
(read only).**).

**Global**

| Field | What it does |
|---|---|
| **General Communication Port** | The command port (6100 by default; see [ports](#installation-ports)). Control programs connect here. |
| **Additional Communication** | **None**, **UDP**, or **Udp and Multicast**: also accept commands over UDP (and multicast) on the port below. |
| **Udp and Multicast Port** | The UDP / multicast command port. |
| **Multicast IP Address** | The multicast group commands arrive on. |
| **MUX Isolated Port**, **MUX Shared Port**, **MUX Fixed Port** | Ports for sessions with their own scenes, sessions sharing scenes, and shared sessions with fixed names (50007, 50008, 50009). **On** opens the port. |
| **Still Preview Port** | Still previews of scenes (50010). |
| **GFX Port** | **GFX ports** on: the command port of GFX channel 1; GFX 2 uses the next port and so on, 32 ports in all (60000 … 60031 by default; the line under it shows the range). A control program connected there drives that GFX channel of the main scene. |

**Shared Memory**

| Field | What it does |
|---|---|
| **Multicast IP Address**, **Multicast Port** | Shared-memory values over multicast. |
| **UDP Port**, **TCP Port** | Shared-memory values over UDP and TCP. **On** opens the port. |
| **Debug** | **Off**, **On** or **Verbose**: log the shared-memory traffic. |

## Database {#editor-config-database}

![The Database page](images/editor-config-database.png){width=80%}

The asset server the editor connects to. These are the editor's settings, not the
renderer's. **The editor connects with these settings when the Configuration window
closes.**

| Field | What it does |
|---|---|
| **Host Name** | The computer that runs the database's naming service. |
| **Hub** | The database server's name. |
| **Port Number** | The naming service port (19396 for OBC Database). |
| **User** | The default user. |
| **Password** | The default user's password, kept for **Auto Log On**. |
| **Auto Log On** | Log on with the default user at start, without the login window. The password is then stored in the editor's settings, obfuscated but not encrypted (as **Remember password** of the [login window](#editor-login)). |
| **Save as Viz** | Scenes and other objects the renderer saves name Viz 5.3 as the program that saved them, instead of Integra OBC and its version. Saved in the renderer's configuration. Shown when the renderer offers it. |

## Settings kept by the editor {#editor-settings-files}

OBC Editor keeps its own settings per user, in one place:

| System | Where |
|---|---|
| Linux | `~/.config/Integra/OBC Editor.conf` (in `$XDG_CONFIG_HOME` when it is set) |
| Windows | the registry, `HKEY_CURRENT_USER\Software\Integra\OBC Editor` |
| macOS | `~/Library/Preferences/com.integra.OBC Editor.plist` |

On Windows and macOS, when the variable `XDG_CONFIG_HOME` is set, the settings are an
`Integra/OBC Editor.ini` file in that folder instead (as the tests use it).

What the file holds, by group:

| Group | What |
|---|---|
| `window`, `workspace` | The window's size and position, the current workspace and its layout. |
| `Perspectives` | The user workspaces ([Workspaces](#editor-workspaces)). |
| `onair`, `onAirLayouts` | The layout of the [On Air](#editor-onair) page, and a copy with each user workspace. |
| `recentScenes` | The **Recent Scenes** list. |
| `assetServer` | The asset server's address, the user, whether the password is remembered and, if so, the password (obfuscated, not encrypted). |
| `engine` | The renderer to connect to (host, port) and whether to start one ([Connect to Renderer](#editor-connect-renderer)). |
| `assetView` | The Asset View's last folder, history, bookmarks, saved searches, icon size and view. |
| `stage`, `props`, `pluginOverlay`, `scriptEditor` | The Stage's units and layout, the open tabs and collapsed sections of the property pages, the favourite plugins of the Plug-in Overlay, the Script Editor's font size and autocompletion (the option of the [User Interface](#editor-config-user-interface) page). |
| `import`, `export`, `archive`, `fonts`, `snapshot` | The last folders and choices of the Import, Export, Archive and Font Management windows and of the [Snapshot](#editor-snapshot) window. |
| `native/config` | Written by OBC Renderer, not by the editor: the editable values of the generic pages of this window (path aliases, the default import type and path) for the renderers this user runs. |

Thumbnails of the database's files are cached in `~/.cache/Integra/OBC Editor/thumbnails`
on Linux (the user's cache folder on the other systems); the folder can be deleted at any
time.

To start with the default layout, run the editor with `--reset-layout`
([command line](#command-line-editor)); to start from scratch, delete the settings file
(or the registry key) while the editor is closed.
