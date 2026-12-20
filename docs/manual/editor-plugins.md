# OBC Editor: working with plugins {#editor-plugins}

Most of what a container can do beyond its transformation comes from plugins: geometry
plugins draw a shape, container plugins (also called function plugins) change the
container or its children, scene plugins act on the whole scene and shader plugins change
how a Legacy container is drawn. OBC ships about 260 of them; every one is described in
the [plugin reference](#plugins). Plugins are separate files loaded by the renderer, so
third-party plugins can be added ([below](#editor-plugins-installing)).

## The Plugins panel {#editor-plugins-panel}

![The Plugins panel with the Geometry kind and the Default category chosen](images/editor-plugins-panel.png){width=70%}

The **Plugins** panel lists everything that can be added to a container or a scene:

| Part | What it does |
|---|---|
| **Categories** | The categories the plugins belong to (Default, Control, Data, Tools, TextFx …), as in the plugin reference. **All** shows every category. Only categories that hold something are listed. |
| Kind list (top) | Shows one kind only: **All**, **Geometry**, **Container**, **Scene**, **Shader**, **Image** (the media channels: Live, Clip, GFX and Image channels), **Built-in** (properties such as Alpha, Expert, Key, Light, Script, Subscene, Glow, Look-At, Projector, Mask …) or **Material** (the material types of Modern scenes). |
| Icons | One tile per plugin, with its name above the icon. The tooltip shows the name, the plugin's id and its category. |
| **Search…** | Shows only the plugins whose name or id contains the text (upper and lower case alike). It works together with the category and the kind. |

**Legacy and Modern.** The panel lists only what the current scene's pipeline can use
(see [Legacy and Modern scenes](#concepts-scene-versions)). Switching the scene between
**Legacy** and **Modern** changes the list at once:

* classic shader plugins (the *Shader* kind) are listed for Legacy scenes only — except
  **Multi Texture**, which is listed in both but acts only in Legacy scenes;
* classic materials and textures are Legacy, material definitions (the *Material* kind)
  are Modern;
* **2D Ribbon**, **2D Patch** and the built-in **Extrude** are offered in Modern scenes too,
  as OBC extensions; the reference marks them.

**Media channels.** A right click on a Live, Clip, GFX or Image channel tile opens its
menu: **Add as DVE** and **Add as Hybrid** (not for Image channels) add the channel to the
scene's [media assets](#editor-props-media); **Edit in Media Assets** (GFX and Image
channels) opens the channel in that panel. A scene dragged from the Asset View onto the
GFX tile becomes the GFX channel's scene.

## Adding a plugin to a container {#editor-plugins-adding}

Drag a tile from the Plugins panel:

* onto a container's row in the **Scene Tree** — when that row is selected together with
  others, every selected container gets the plugin;
* onto the empty space below the last row — a new container is created with the plugin;
* onto an object in the **Scene Editor** view — the container under the mouse gets it.

The **+** of a Scene Tree row opens the **Plug-in Overlay**, which lists the same plugins
with a search field, favourites and the recently used ones; see
[adding properties and plugins](#editor-tree-add-plugins).

What happens depends on the kind:

* a **geometry** plugin replaces the container's geometry (a container has one);
* a **container** plugin is added next to the container's other plugins — a container can
  have several, each with its own icon in the row;
* a **shader** plugin becomes the container's shader (Legacy scenes);
* a **material** (Modern) replaces the container's material.

A plugin the container cannot take (a classic shader in a Modern scene, for example) is
refused with a message in the status bar. To remove a plugin, right-click its icon in the
Scene Tree and choose **Delete**, or drag the icon onto the trash.

## Plugin editors {#editor-plugins-editors}

![The page of a geometry plugin (Noggi)](images/editor-plugins-page-geometry.png){width=45%}
![The page of a container plugin (Autofollow) with its Active box](images/editor-plugins-page-function.png){width=45%}

Click a plugin's icon in the Scene Tree, or in the icon row of the **Container** panel,
to show its page in the Container panel. The page is made from the parameters the plugin
itself describes, so every plugin — also a third-party one — gets one. The page title is
the plugin's name. **F1** on the page opens the plugin's entry in the
[plugin reference](#plugins) (for a plugin the manual does not describe: this section).

| Part | How it works |
|---|---|
| **Active** | Container and shader plugins have an **Active** box in the page header: off, the plugin stays on the container (with all its values) but does nothing. The dot left of the icon in the Container panel and in the Scene Tree does the same. Geometry plugins have no such box. |
| Labels | As on every page: blue when the value differs from the plugin's default; **click** a blue label to reset the value. Labels indented under another one belong to it. |
| Number | A number field (drag, type, expressions — see [common controls](#editor-props-common)); some numbers have a slider next to the field. |
| On / off | A check box. |
| Colour | A colour bar; click it to choose the colour. |
| Choice | Up to four short choices as segmented buttons, longer or more choices as a list box. |
| List | A list of entries to pick from; some plugins show a list with several columns. |
| Text | A one-line field (also for file and folder names; the tooltip of a file field names the file types) or a box of several lines. |
| Container, image, font | A slot: drop a container from the Scene Tree, or an image or font from the Asset View, onto it; the clear button empties it. |
| Button | Runs an action of the plugin (for example *Init* or *Reset*); the status bar confirms it. |
| **Info** | Read-only values the plugin reports (sizes, counts) are in the collapsed **Info** section at the end. |

Some plugins show or grey out fields depending on other values (a field that matters
only for one mode, for example); the page follows at once. A few plugins originally came
with their own page made in a script; OBC lists their parameters instead and says so
above them: "Simplified editor: this plugin's own page is not available, its parameters
are listed instead." A plugin that describes no parameters shows "This plugin has no
generated editor."

Each change is one undo step and reaches the renderer at once, as with the built-in
properties. A plugin page edits a single container.

## Installing third-party plugins {#editor-plugins-installing}

A plugin is a folder named `<Name>.obcplugin` (a *bundle*) with a `manifest.json`, the
plugin's library for each platform it supports and its icons; see
[Writing plugins](#plugins-sdk). To install one, copy the whole folder into one of the
plugin folders and restart the renderer (close and open the editor; a renderer that runs
on its own must be restarted itself). The renderer loads plugins when it starts, and the
editor lists what the renderer has loaded.

The renderer looks for plugins in these folders, in this order:

1. the folders in the `OBC_PLUGIN_PATH` environment variable (separated by `:`, on
   Windows by `;`); with `OBC_PLUGIN_DEFAULT_DIRS=0` it looks nowhere else;
2. your own plugin folder:
   * Linux: `~/.local/share/Integra/OBC/plugins` (or `$XDG_DATA_HOME/Integra/OBC/plugins`);
   * Windows: `%LOCALAPPDATA%\Integra\OBC\plugins`;
   * macOS: `~/Library/Application Support/Integra/OBC/plugins`;
3. the installation's plugin folder (where the shipped plugins are): `lib/obc/plugins`
   next to the program's `bin` folder on Linux, `plugins` next to the program on Windows,
   `Contents/Resources/plugins` in the application bundle on macOS.

When two folders hold a plugin of the same name, the one found first wins; between equal
places the higher plugin version wins. So a plugin in your own folder replaces a shipped
one of the same name — remove it there to get the shipped one back.

**When a plugin is not loaded.** The renderer's console and log say why. A bundle is
refused when its manifest is invalid, when it was built for another version of the plugin
interface, or when it holds no library for this platform (`linux-x86_64`,
`windows-x86_64`, `macos-arm64`, `macos-x86_64`). A plugin that crashes is put in
quarantine: the renderer switches it off, carries on without it and records it in the
file `plugin-faults.jsonl` of its state folder (Linux `~/.local/state/Integra/OBC`,
Windows `%LOCALAPPDATA%\Integra\OBC`, macOS
`~/Library/Application Support/Integra/OBC/state`), so it is not loaded at the next start
either. A new build of the plugin (a changed library) is tried again; to retry the same
one, delete its line from that file.

**Checking a plugin.** `obc-plugin-check <Name>.obcplugin` (in the
[plugin SDK](#installation-sdk)) checks a bundle before you install it: the manifest, the
library for this platform and what it links to; with `--load` it also loads the plugin
and prints its parameters. See [Writing plugins](#plugins-sdk).
