# OBC Editor: On Air, Post and snapshots {#editor-onair-post}

Besides editing, OBC Editor can put its renderer on air and play the scene there (the On
Air page), render the scene's animation into video files or image sequences (the Post
page), and save a still picture of the scene into the database (snapshots). The On Air and
Post pages replace the workspace while they are open; the docks come back as they were
when you leave them.

## On Air {#editor-onair}

**On Air** in the top bar (**F11**) switches the renderer to on-air mode and shows the On
Air page. The button is there only when the renderer offers it (OBC Renderer does); it
turns red while the renderer is on air. Pressing it again, or F11, does not switch back:
the way back is **Workspace** (below).

When the renderer goes on air it keeps the scene of the Scene Editor on its main layer (if
the main layer was empty), and its [video outputs](#editor-config-video-output) start.
If the renderer does not go on air, a message gives the reason. A renderer whose mode is
set by its configuration (`gui.allowModeSwitch`) cannot be switched from the editor: the
editor says so and stays in the workspace. An editor that connects to a renderer that is
already on air opens on the On Air page.

![The On Air page with the Director Control, On Air Information (Clients) and Performance Monitor panels; the program monitor is set to Preview: None](images/editor-onair.png){width=100%}

**The header** shows the output format at the left (for example `1080I_5000_SMPTE274`),
the renderer's clock and measured frame rate in the middle, and the renderer's name and
version with the red **ON AIR** badge at the right.

**The toolbar:**

| Button | What it does |
|---|---|
| **\|◀** | Back: the selected directors to their start. |
| **▶** | Play the selected directors. |
| **■** | Stop the selected directors. |
| **\|▶** | Continue after a stop point. |
| **Directors** | Shows or hides the **Director Control** panel. |
| **On Air Information** | Shows or hides the **On Air Information** panel. |
| **Video Output** | Shows or hides the **Video Output** panel (also Alt+V). |
| **Performance** | Shows or hides the **Performance Monitor** panel. |
| **Overlays** | **Performance Bar**: the renderer draws its performance bar into its window outputs. |
| **Preview: None / Fill / Fill + Key / Key** | What the program monitor at the right shows: nothing (**Preview is off**; the renderer then spends nothing on it), the fill, the key, or both side by side (or one above the other, whichever shows them larger). |
| **Shaped fill / Unshaped fill** | How the fill is shown: shaped, the picture over black as it is multiplied by the key; unshaped, the fill divided by the key. |
| **Workspace** | Goes off air and back to the workspace (also Esc, Ctrl+Q, or the Workspace button at the top left). |

Without a selection the animation buttons act on the main layer's stage.

**The program monitor** (right) shows the renderer's program at the output format's own
size when it fits, otherwise scaled down with its aspect ratio, on black.

**The panels** (left; any number at once, one above the other):

| Panel | What it shows |
|---|---|
| **Director Control** | Three columns, **Back**, **Main** and **Front**: the scene on each layer (**Empty** when there is none) and its top-level directors with their state, updated five times a second. Click, Ctrl+click and Shift+click select directors; **All** and **None** select all or none. When the page opens, the main layer's directors are selected. |
| **On Air Information** | **Basic**: the renderer's computer, addresses, command port, database and the scene of each layer. **Clients**: every connection to the renderer, with **Client**, **Channel**, **IP-Address / Port**, **Connected since**, **Commands** and **Owner**. Under the tabs the counts by kind (**External**, **Isolated**, **Shared**, **SharedFixed**, **Preview**, **UDP**). The list above the tabs chooses the refresh: **No Automatic Refresh**, **Every 2 s** (the default) or **Every 5 s**; **Refresh** reads at once. |
| **Video Output** | The renderer's outputs with **Output**, **Kind**, **Enabled**, **State** and **Target**; the selected one's details under the buttons. **Enable / Disable** switches the selected output, **Edit…** sets its options as `key=value` pairs (for example `monitor=DP-2 fullscreen=true`), **Add…** adds an output (a name and its kind: `window`, `srt` or `rtmp`), **Remove** removes it from the renderer's configuration after asking. The full settings are on the [Video Output](#editor-config-video-output) page of the Configuration. |
| **Performance Monitor** | **Current** and **Maximum** frames per second, a table with the frame interval (median, 99th percentile, maximum), the dropped program frames, the late frames of the last 10 seconds, the render thread's CPU time and the GPU time (99th percentile) and the number of control clients; under it a strip that marks each second green, or red when frames were late or dropped. |

The page reads the renderer only while it is shown, and each panel only while it is open:
reading the renderer costs it a little time.

**Alt+C** on the page opens the renderer's console ([Show Commands](#editor-top-bar)).

The page's layout (the open panels, the width of the panel column, the monitor's choices)
is remembered, and kept with each user workspace.

### Leaving On Air and quitting {#editor-onair-quit}

**Workspace** (Esc, Ctrl+Q) takes the renderer off air: its outputs stop and the editor
shows the workspace again. When control programs are connected to the renderer the editor
asks first (**Go off air? *n* control client(s) are connected; the outputs will stop.**).

Quitting the editor while the renderer is on air asks **The renderer is on air (*outputs*,
*n* control clients).**:

| Button | What it does |
|---|---|
| **Quit and keep on air** (the default) | The editor quits; the renderer stays on air with the scenes of its layers. |
| **Go off air and quit** | The renderer goes off air, then the editor quits. |
| **Cancel** | Nothing happens. |

If the renderer's mode is set by its configuration, the editor cannot take it off air:
**Workspace** offers only **Detach** (quit the editor and leave the renderer as it is).

The Post page cannot be opened while the renderer is on air (**Post is not available on
air**), and On Air cannot start while a Post recording runs.

## Post rendering {#editor-post}

**Post** in the top bar (**F10**) opens the Post page: the renderer renders the scene of
the Scene Editor frame by frame into a video file or a sequence of
images. While the page is open the renderer is in post mode: the program output is
frozen. **Post** again, **Back to the workspace** or Esc ends post mode and shows the
workspace (not while recording: stop the recording first).

![The Post page](images/editor-post.png){width=100%}

Every control sends its value to the renderer at once and reads it back; the renderer keeps
the settings. An error (a value the renderer refuses, a missing encoder) is shown in a
banner at the top of the page.

**Templates** (left): named sets of all the settings, kept by the renderer (in the
`post-templates` folder next to its configuration file). Double-click a template to load
it; its name then appears in the title of **Clip Plugin**. **Save** stores the current
settings in the loaded template, **Save As…** asks for a name. The context menu of a
template has **Load**, **Rename** (F2) and **Delete**; Del deletes the selected one.

**Clip Plugin** (middle):

| Field | What it does |
|---|---|
| **Plugin** | **FFmpeg Clip** (a video file), **PNG Sequence**, **JPG Sequence** or **TGA Sequence** (one image per frame). |
| **Container** | For a video file: **QuickTime (.mov)**, **Matroska (.mkv)**, **MPEG-4 (.mp4)**, **AVI (.avi)**, **MXF (.mxf)** or **WebM (.webm)**, as the renderer's FFmpeg offers them. |
| **Codec** | The codecs the container can hold and the renderer can encode: **Apple ProRes (422 HQ / 4444)**, **Avid DNxHR HQ**, **H.264 / AVC**, **H.265 / HEVC**, **AV1**, **VP9**, **MPEG-2**, **Motion JPEG**, **QuickTime Animation**, **PNG (in a clip)**, **FFV1 (lossless)**, **Ut Video (lossless)**, **HuffYUV (lossless)**, **Uncompressed**. Codecs that can store transparency are marked **— alpha**. If no codec is listed, the renderer has no video encoder for the container. |
| **Encoder** | The software encoder or one of the hardware encoders (NVENC, VAAPI, Quick Sync …) that work on the renderer's computer; the tooltip shows the encoder's name. |
| **Quality** | 1 … 100, for FFmpeg clips and JPG sequences. |
| **Bitrate** | In Mbit/s; **Quality based** at 0 (the quality decides the size). |
| **Format** | **Full Frame**, **Interlaced Top** or **Interlaced Bottom** (two fields per frame, the top or the bottom field first). |
| **Frame rate** | The output format's frame rate (read only; with an interlaced format, the frame rate and *interlaced*). |
| **Pixel Format** | **RGB** or **RGBA** (with the key as alpha). RGBA is not offered for a codec or format that cannot store alpha (JPG, for example). |
| **Fill** | With RGBA: **Unshaped (straight)** or **Shaped (premultiplied)** colour. |
| **Resolution** | The size of the frames, at most the output format's size (smaller sizes scale the picture down). |
| **Output Directory** | The folder of the files; **…** chooses one. |
| **File Name** | The file name without extension. A video file gets the container's extension; an image sequence gets one file per frame, `<name>_<frame>.<extension>` with a five-digit frame number. |

The default is `<clip_root>post` / `<base_scene_name>`. The folder and the name may
contain these placeholders (their tooltip shows what they expand to now):

| Placeholder | Becomes |
|---|---|
| `<clip_root>` | The `OBC` folder in your videos folder (`~/Videos/OBC/` on Linux). |
| `<base_scene_name>` | The scene's name (`untitled` for a scene that was never saved). |
| `<absolute_scene_name>` | The scene's folder and name in the database. |
| `<hostname>` | The name of the renderer's computer. |
| `<if0>`, `<if1>`, `<if2>` | The IPv4 addresses of its network interfaces. |

A name that starts with `~/` is in the home folder.

**Post Rendering** (right):

| Part | What it does |
|---|---|
| **Start frame**, **End frame** | The frames of the scene's animation to render; **Duration** shows the number of frames and the time. |
| **Record** | Starts rendering. If the file exists, the editor asks **… already exists. Overwrite it?** first. While recording, the settings cannot be changed. |
| **Stop** | Stops the recording; the frames rendered so far are kept. |
| Progress | The progress bar, **Frame *n* of *m* — *fps* — *s* s left** and the file being written; at the end **Done:** and the file, **Stopped after *n* frames**, or **Error:** and the reason. |
| Preview | The frame being rendered, with its number. |

## Snapshots {#editor-snapshot}

The **Snap** button of the [Scene Editor](#editor-dock-scene-editor) (in the column of
buttons beside the view; its tooltip: *Snap: save a snapshot of the scene to the asset
server*) saves a picture of the
scene as an image in the database.

The image goes into the folder selected in the [Asset View](#editor-asset-view), which
comes to the front. You must be logged in to the asset server and a folder must be
selected; otherwise a message says what is missing.

![The Snapshot window](images/editor-snapshot.png){width=35%}

| Field | What it does |
|---|---|
| **Name** | The name of the image; the scene's name is proposed (**Snapshot** for a new scene). |
| **Folder** | The folder it is saved in. |
| **Size** | **Full**, **Half**, **Quarter** or **Eighth** of the output format's size, or **Custom** with a width and height of your own (1 … 8192). |
| **Format** | **RGB** (the picture over black) or **RGBA (key as alpha)**. |

**OK** renders the Scene Editor's view at that size and saves it as a PNG image into the
folder, as [Import](#editor-import) would. The window remembers the size and format.
