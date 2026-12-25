# OBC Editor: user interface tour {#editor-ui}

OBC Editor is where scenes are built: the containers of a scene, their properties and
plugins, animation, scripts and the assets they use. This chapter walks through the
window; the following chapters explain each part in detail.

## The main window {#editor-main-window}

![OBC Editor with the demo scene simple_vs open](images/editor-main-window.png){width=100%}

The window is made of panels (docks) around the picture of the scene:

* the **top bar** with the main menu, the workspace and the page buttons
  ([The top bar](#editor-top-bar));
* the **Scene Tree** at the top left: the containers of the scene;
* the **Scene Editor** in the middle: the picture of the renderer, with its playback bar;
* the property panels at the right: **Container**, **Camera**, **Light**, **Media** and
  **Scene**, one tab each;
* at the bottom, **Plugins** on the left and the **Asset View** (the database browser) and
  the **Stage** (animation) next to it;
* the **status bar** at the bottom edge.

Every panel can be moved: drag its tab to another place of the window, onto another
panel's tabs, or out of the window to float it. The arrangement is a
[workspace](#editor-workspaces) and is kept when the editor quits.

OBC Editor shows the picture of an **OBC Renderer**. Started from the menu (or with
`--engine spawn`) it starts a renderer of its own, which ends with the editor; it can also
[connect to a renderer](#editor-connect-renderer) that already runs, on this computer or
another one.

## The top bar {#editor-top-bar}

![The top bar](images/editor-top-bar.png){width=100%}

From left to right:

| Element | What it does |
|---|---|
| **Workspace** button | Shows the current workspace. During **On Air** or **Post** it returns to the editor. |
| Cog (**Menu**) | The [main menu](#editor-main-menu). |
| **Import** (F8) | Imports files (images, fonts, 3D models …) into the database: [Importing files](#editor-import). |
| **Archive** (F9) | Exports scenes and other assets into an archive file, or imports one: [Archives](#editor-archive). |
| **Post** (F10) | The Post page: renders the scene to video files ([Post rendering](#editor-post)). Shown when the renderer offers it. |
| **Config** (F12) | The [Configuration](#editor-configuration) window: the settings of the renderer. |
| **On Air** (F11) | The On Air page: the renderer plays the scene on its outputs ([On Air](#editor-onair)). Shown when the renderer offers it; red while on air. |
| Database button (right) | The state of the login to the database. Click it to log in, or, when logged in, for a menu with the user and server, **Log Off** and **Forget Saved Password**. |
| Renderer button | The state of the connection to the renderer (dark red: not connected; the tooltip has the details). Without a connection, a click offers **Retry**, **Start renderer** and **Connect to Renderer…**. |
| Console button (Alt+C) | **Show Commands**: shows the renderer's console window with the commands it receives. |

## The main menu {#editor-main-menu}

The cog button opens the main menu. Its keyboard shortcuts work anywhere in the window.

![The main menu](images/editor-main-menu.png){width=40%}

**File**

| Entry | Key | What it does |
|---|---|---|
| New Scene | Ctrl+N | A new, empty scene. |
| Open Scene… | Ctrl+Shift+O | Chooses a scene in the database and opens it ([Opening scenes](#editor-open-scene)). |
| Recent Scenes | | The scenes opened last; **Clear List** empties it. |
| Save | Ctrl+S | Saves the scene (not for a read-only scene). |
| Save As… | Ctrl+Shift+S | Saves the scene under another name or in another folder ([Saving scenes](#editor-save-scene)). |
| Revert to Saved… | | Throws the changes away and loads the saved scene again. |
| Close Scene | Ctrl+W | Closes the scene shown. |
| Import… | F8 | As the top bar's **Import**. |
| Archive… | F9 | As the top bar's **Archive**. |
| Import Archive… | | Imports an archive file into the database. |

![The File menu](images/editor-menu-file.png){width=35%}

**Edit**

| Entry | Key | What it does |
|---|---|---|
| Undo, Redo | Ctrl+Z, Ctrl+Y | Undoes or redoes the last change of the scene. The [History](#editor-dock-history) panel lists the steps. |
| Cut, Copy, Paste | | The selected containers of the Scene Tree. Paste also works in another open scene. |
| Duplicate | Ctrl+D | A copy of the selected containers next to them. |

![The Edit menu](images/editor-menu-edit.png){width=25%}

**Workspaces and panels**

| Entry | Key | What it does |
|---|---|---|
| Default | Alt+F7 | The default arrangement of the panels. |
| Scripting | Alt+F10 | The default arrangement with the Script Editor and the History raised. |
| User Workspaces | | The workspaces saved with **Save Workspace As…**. |
| Restore Workspace | | The arrangement the editor started with. |
| Revert Workspace | | Back to the Default workspace. |
| Save Workspace As… | | Keeps the current arrangement under a name. |
| Manage Workspaces… | | Deletes saved workspaces. |
| Docks | | Shows or hides each panel. |

![The Docks menu](images/editor-menu-docks.png){width=30%}

**Renderer and program**

| Entry | Key | What it does |
|---|---|---|
| Connect to Renderer… | | [Connecting to a renderer](#editor-connect-renderer). |
| Load Scene by UUID… | Ctrl+Alt+L | Opens a scene by its identifier (UUID) instead of its folder and name. |
| Log Renderer Commands | | Writes every command sent to the renderer, with its answer, to the editor's log (for diagnostics). |
| OBC Manual | F1 | This manual. **F1** opens it at the section of the panel or window that has the keyboard focus. |
| Manual (PDF) | | The manual as a PDF, when the PDF is installed. |
| About OBC Editor… | | The version, the licence and **Check for Updates**. |
| Quit | Alt+Q | Quits; unsaved scenes are offered for saving first. |

## Connecting to a renderer {#editor-connect-renderer}

Which renderer the editor uses is decided when it starts:

* from the menu entry, or with `--engine spawn`, it starts a renderer of its own on free
  ports and shows its picture; that renderer quits with the editor;
* with `--engine <host>[:<port>]` it connects to a renderer that runs already (the
  default port is 6999, the renderer's editor port);
* without either it looks for a renderer on this computer (127.0.0.1:6999, or the address
  **Connect to Renderer…** saved). When one answers, OBC Renderer or Viz Engine, the editor
  names it and asks: **Use Running Renderer** connects to it, **Start New Renderer** starts
  one of its own (on free ports, since the running one holds the standard ports), **Cancel** quits. When none answers, it starts one without
  asking (`--launch` changes this; see the [command-line reference](#command-line-editor)).

**Connect to Renderer…** in the main menu connects to another renderer while the editor
runs: give its host and port; the editor then works with that renderer. When
the connection is lost the renderer button in the top bar turns dark red; its menu tries
again (**Retry**), starts a local renderer (**Start renderer**) or connects elsewhere.

## Workspaces {#editor-workspaces}

A workspace is an arrangement of the panels: which are shown, where, and how large. The
**Workspace** button at the top left shows the current one. **Default** (Alt+F7) is the
arrangement of this chapter's picture; **Scripting** (Alt+F10) raises the Script Editor and
the History. **Save Workspace As…** keeps your own arrangement under a name; it is then in
**User Workspaces** and in **Manage Workspaces…**, where it can be deleted. The On Air
page's layout is saved with the workspace. The editor reopens with the arrangement it had
when it quit; the command-line option `--reset-layout` starts with the default one.

## The status bar {#editor-status-bar}

The status bar shows, from left to right: messages (for a few seconds after an action),
the progress of a scene that is loading, the database login, the kind of picture the
renderer sends (for example a shared GPU surface for a renderer on this computer, or a
video stream for a renderer on another one) and the state of the renderer connection.

## The panels {#editor-docks}

The **Docks** submenu of the main menu shows or hides each panel. **F1** in a panel opens
its section of this manual.

### Scene Tree {#editor-dock-scene-tree}

![Scene Tree](images/editor-dock-scene-tree.png){width=45%}

The containers of the scene as a tree, each with the icons of its properties and plugins
(geometry, material, texture, text, functions …). Select containers here to edit them in
the property panels; drag them to move or copy them; drop plugins from the Plugins panel
or assets from the Asset View on a container to add them. The bar above the tree has
the open scenes, save, undo and redo, search (Ctrl+F) and grouping; the trash deletes
the containers, property icons or Asset View items dropped on it. See [the scene tree](#editor-scene-tree).

### Scene Editor {#editor-dock-scene-editor}

![Scene Editor](images/editor-dock-scene-editor.png){width=100%}

The picture of the renderer: the scene as it will look on air, drawn by the renderer
itself. Click a container in the picture to select it and drag the handles of the
manipulator to move, rotate or scale it; the mouse and keys also navigate the camera. The
buttons on the left choose the camera; the playback bar under the picture plays the
scene's animation ([The playback bar](#editor-stage-playback)).

### Container {#editor-dock-container}

![Container panel](images/editor-dock-container.png){width=45%}

The properties of the selected container: its name, whether it is visible and locked, and
one page per property or plugin — Transformation, Material, Texture, Text, the plugin's
parameters and so on. Click a property icon in the Scene Tree to show its page. Number
fields change when dragged with the mouse; the key buttons next to them add key frames
for animation. See [property editors](#editor-properties).

### Camera {#editor-dock-camera}

![Camera panel](images/editor-dock-camera.png){width=45%}

The cameras of the scene: which one is active, and the position, direction, view type and
field of view of each ([Camera](#editor-props-camera)).

### Light {#editor-dock-light}

![Light panel](images/editor-dock-light.png){width=45%}

The lights of a Legacy (V3) scene: type, colour, position and direction of each. In
Modern (V4) scenes a light is a property of a container ([Light](#editor-props-light)).

### Media {#editor-dock-media}

![Media panel](images/editor-dock-media.png){width=45%}

The scene's media assets: live inputs, clip players, GFX channels and images used as DVE
(a video plane), as a texture or both (Hybrid), each with its settings and the state of
its source ([Media](#editor-props-media)).

### Scene {#editor-dock-scene}

![Scene panel](images/editor-dock-scene.png){width=45%}

The settings of the whole scene: the pipeline (Legacy or Modern), the background
colour, the render sequence, the key render mode, shadows, the environment map and the
other scene-wide values ([Scene settings](#editor-props-scene)).

### Plugins {#editor-dock-plugins}

![Plugins panel](images/editor-dock-plugins.png){width=60%}

Every plugin and built-in property the renderer offers, by kind (Geometry, Container,
Scene, Shader, Image, Built-in, Material) and category, with a search field. Drag a plugin
onto a container in the Scene Tree to add it. See [working with plugins](#editor-plugins).

### Asset View {#editor-dock-asset-view}

![Asset View](images/editor-dock-asset-view.png){width=100%}

The database browser: the folders on the left, their scenes, images, fonts, materials,
geometries and other files on the right, as icons or a list, with tabs that filter by
type, bookmarks and a search. Double-click a scene to open it; drag images, materials and
fonts into the Scene Tree or onto a property. See [the database browser](#editor-asset-view).

### Stage {#editor-dock-stage}

![Stage](images/editor-dock-stage.png){width=100%}

The animation of the scene: directors and the animated properties of the containers on
the left, their key frames on a time line on the right, and the editor of the selected
key frame or director. See [stage and animation](#editor-stage).

### History {#editor-dock-history}

![History](images/editor-dock-history.png){width=45%}

The undo steps of the scene, oldest first. Click a step to go back (or forward) to it.

### Script Editor {#editor-dock-script-editor}

![Script Editor](images/editor-dock-script-editor.png){width=100%}

The scripts of the scene and of the selected container: a code editor with line numbers
and highlighting, the functions, callbacks and symbols of the script, and its compile
status. Changes take effect with **Compile and Run**. See [scripts](#editor-scripts).

### Scene Overview {#editor-dock-scene-overview}

![Scene Overview](images/editor-dock-scene-overview.png){width=45%}

The scene shown and the subscenes it contains.

### Font Management {#editor-dock-font-management}

![Font Management](images/editor-dock-font-management.png){width=100%}

Imports font files into the database (**Import Fonts**: drop files or **Add…**, then
**Import**) and lists every font face the database holds (**Browse Fonts**). See
[Font Management](#editor-assets-fonts).

### Transition Logic {#editor-dock-transition-logic}

![Transition Logic](images/editor-dock-transition-logic.png){width=100%}

Builds and tries out the background scene of a Transition Logic design: its layers, their
states, and the object scenes of its folder. See [Transition Logic](#editor-transition-logic).

### OBC Renderer Preview {#editor-dock-preview}

Shown only when OBC Editor works with a Viz Engine instead of an OBC Renderer: the same
scene drawn by an OBC Renderer next to it, for comparison. It follows every change made
in the editor and changes nothing in the Viz Engine.

### Renderer Console {#editor-dock-renderer-console}

![Renderer Console](images/editor-dock-renderer-console.png){width=100%}

The console of the renderer the editor is connected to, inside the editor: its messages
in colour, filters by level and kind, and an input line that sends a command to the
renderer. Meant for a renderer on another computer; a renderer on this computer has its
own [console window](#renderer-console).
