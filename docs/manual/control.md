# OBC Control {#control}

OBC Control is the operator's program. A **project** holds **actions**, shown as tiles on
tabs; each action sends commands to one or more renderers on their command port: take a
scene on air, start or continue an animation, fill a template, change a text, an image or
a container's visibility, take everything off air. It works with OBC Renderer and with any
renderer that answers the same commands on its command port (Viz Engine compatible).

![OBC Control with a sample project: tiles on the canvas, the Action editor on the right, the Log below](images/control-window.png){width=100%}

The renderers are grouped into **channels**: the *Program* channel gets the actions, an
optional *Preview* channel gets **Preview** (the same action on a preview renderer) and the
edits made while an action is built ([Renderers and channels](#control-renderers-channels)).
The program has two modes: **Builder**, where the project is made and changed, and **On
Air**, where actions only run ([Builder and On Air modes](#control-modes)). Projects are
files (`.obcctl`) or files in [OBC Database](#database) ([Projects](#control-projects)). A
web panel and a REST API let a tablet, a browser, a hardware panel or a script run the
actions too ([Remote access](#control-remote-access)).

## Starting OBC Control {#control-start}

**OBC Control** in the desktop's menu (`obc-control` on the command line, **OBC
Control.app** on macOS) opens the window. At the first start it has one renderer, *Local*
at `127.0.0.1:6100`, in a *Program* channel, so that it works with an OBC Renderer on the
same computer; [Renderers & Channels](#control-renderers-channels) changes that. The window
opens with an empty project of one tab, or with the last project when **Settings → Reopen
Last Project at Start** is on (the default): a file, or a project in OBC Database, for
which it logs in first ([Projects in OBC Database](#control-database-projects)).

Once per start it checks whether a newer release exists, as OBC Editor does, and says so
in the window; nothing is downloaded. The variable `OBC_NO_UPDATE_CHECK` turns the check
off.

### Command line {#control-command-line}

```
obc-control                          # the last project, or an empty one
obc-control show.obcctl              # this project file
obc-control --open-db /Shows/Studio/show --db-host db-host --db-user operator
```

| Option | Meaning |
|---|---|
| `[project]` | A project file (`.obcctl`) to open instead of the last project. |
| `--open-db <path>` | Opens the project at this path of OBC Database, for example `/Shows/Studio/show`. OBC Editor starts OBC Control this way ([below](#control-handoff)). When an OBC Control of the same user and settings runs already, that one opens the project and this start ends at once. |
| `--db-host <host>` | With `--open-db`: the database's host (its naming service). Default: the database of the login settings shared with OBC Editor. |
| `--db-port <port>` | With `--open-db`: the naming service's port (default 19396, or that of the shared settings). |
| `--db-name <name>` | With `--open-db`: the server name to look up (default `VizDbServer`, or that of the shared settings). |
| `--db-user <user>` | With `--open-db`: the user to log in as. The password is never an option: OBC Control uses the remembered password of the shared settings, the variable `OBC_GH_PASSWORD`, or asks in the login window. |
| `--doc-shots <folder>` | Saves the pictures of this chapter into the folder and quits (used to make the manual, with a sample project and a renderer stand-in of its own). |
| `--version`, `--help` | The version; the options. |

| Variable | Meaning |
|---|---|
| `OBC_GH_PASSWORD` | The database password for the automatic login at the start (never stored). |
| `OBC_NO_UPDATE_CHECK` | Set: no check for a newer release. |
| `XDG_CONFIG_HOME` | The folder of the settings file, on every system ([Files and settings](#control-files)). |
| `OBC_MANUAL_DIR` | The folder of the manual that F1 opens, instead of the installed one. |

### Projects handed over by OBC Editor {#control-handoff}

OBC Editor's [Asset View](#editor-asset-view) shows OBC Control projects of the database
with the OBC Control icon. **Open in OBC Control…** (or a double-click) asks *Open "name" in
OBC Control?*; **Yes** hands the project over: a running OBC Control of the same user
comes to the front and opens it (asking first about unsaved changes of its own project),
otherwise the editor starts `obc-control --open-db …` with the database and user it is
logged in with. No password is passed: OBC Control logs in with the remembered password of
the shared login settings or asks for it.

## The window {#control-window}

| Part | Meaning |
|---|---|
| Menu bar | **File**, **Actions**, **Tabs**, **Settings**, **View**, **Help** ([Menus](#control-menus)). |
| Toolbar | **New project**, **Open**, **Save**, **Renderers & Channels**, **New action** (a menu of the action types), the filter and the mode button ([The toolbar](#control-toolbar)). |
| **Actions** and **Playlists** | Two tabs. **Actions**: one tab per tab of the project; on each, the actions' tiles on a grid ([Tabs and the canvas](#control-canvas)). **Playlists**: lists of pages taken one after the other, as in a newsroom rundown ([Playlists](#control-playlists)). |
| **Action editor** | The fields of the selected action (right; Builder mode only, hidden while the Playlists tab is shown) ([The Action editor](#control-action-editor)). |
| **Log** | Every command sent, its renderer and its answer (bottom) ([The log](#control-log)). |
| Status bar | Messages on the left; on the right the REST API, the web panel, the database and one light per renderer ([The status bar](#control-status-bar)). |

The window's title shows the project's file name (or *path (database)*, or *Untitled*), a
`*` while it has unsaved changes and *(On Air)* in On Air mode. The size and place of the
window and of its two docks are kept when it closes.

### Menus {#control-menus}

![File](images/control-menu-file.png){width=32%} ![Actions](images/control-menu-actions.png){width=32%} ![Tabs](images/control-menu-tabs.png){width=28%}

**File**

| Entry | Meaning |
|---|---|
| **New project** (Ctrl+N) | An empty project of one tab, after asking about unsaved changes. Builder mode only. |
| **Open…** (Ctrl+O) | Opens a project file (`*.obcctl`). |
| **Open Recent** | The last ten projects, files and database projects, the latest first, numbered 1–9 for the keyboard; the tooltip shows where each is. A file that no longer exists is removed from the list with a message. **Clear Recent Projects** empties the list. |
| **Save** (Ctrl+S) | Saves the project where it came from: its file, or its file in OBC Database. A new project asks for a file name. |
| **Save As…** (Ctrl+Shift+S) | Saves the project into a file of a new name (`.obcctl` is added when the name has no extension). A database project becomes a local file from then on. |
| **Open from Database…** | Opens a project from OBC Database ([Projects in OBC Database](#control-database-projects)). |
| **Save to Database…** | Saves the project into OBC Database under a folder and name. |
| **Quit** (Ctrl+Q) | Closes the window, after asking about unsaved changes. |

**Actions**

| Entry | Meaning |
|---|---|
| **New action** | A new action of the chosen type on the current tab, at its first free cell; it is selected and the Action editor shows it. Builder mode only. |
| **Duplicate** (Ctrl+D) | A copy of the selected action (with new ids, *copy* added to its name, no shortcut) in the next free cell; in a group, next to it in the group. Builder mode only. |
| **Duplicate as Linked** | A linked copy: it shares its data with the original ([Linked actions](#control-linked)). Not for groups. Builder mode only. |
| **Delete** | Deletes the selected action, a group with its actions, without asking. Builder mode only. |
| **Execute** (Return) | Runs the selected action ([Verbs](#control-verbs)). |
| **Continue** | Continues the selected action (the next part of its animation). |
| **Update** (Ctrl+U) | Sends the selected action's values again without taking anything on or off air. |
| **Out** | Takes the selected action's scene off its layer. |
| **Preview** (F9) | Runs the selected action on the Preview channel. |
| **Clean Up All Channels…** | Empties every layer of every renderer of every channel and frees their memory, after asking ([Program and Preview](#control-preview)). |

**Execute**, **Continue**, **Update**, **Out** and **Preview** are enabled only while a tile is
selected and its action has that verb ([Verbs](#control-verbs)): a Scene Loader has no Update,
a Text action no Continue or Out, a Template whose **On Continue** is *(nothing)* no Continue;
**Preview** also needs a Preview channel. In On Air mode a tile inside a group stands for its
whole group, so the group's verbs count. Continue and Out are in this menu only, not on the
tiles or in the block menu.

**Tabs**

| Entry | Meaning |
|---|---|
| **New tab** | Asks for the name (default *Tab n*) and adds a tab at the end ([Tabs](#control-tabs)). |
| **Rename tab…** | Renames the current tab (a double-click on the tab does the same). |
| **Delete tab** | Deletes the current tab, after asking when it has actions. A project keeps at least one tab: the entry is disabled for the last one. |
| **Sort by name** | Lays the tab's tiles out again in the order of their names, as wide as the tab was. |
| **Sort by type** | The same, by action type first, then by name. |

All entries are for Builder mode. A right-click on a tab offers the same entries for that
tab.

![Settings](images/control-menu-settings.png){width=40%} ![View](images/control-menu-view.png){width=30%} ![Help](images/control-menu-help.png){width=25%}

**Settings**

| Entry | Meaning |
|---|---|
| **Renderers & Channels…** | The renderers and channels ([Renderers and channels](#control-renderers-channels)). |
| **Remote Access (REST API, Web Panel)…** | The REST API and the web panel ([Remote access](#control-remote-access)). |
| **Open Web Panel in Browser** | Opens the web panel's address in the default browser. Enabled while the panel runs. |
| **Playlist Keys…** | The keys of the playlist operations ([Playlist keys](#control-playlist-keys)). |
| **Reopen Last Project at Start** | On (default): the next start opens the project open now. Off: the next start has an empty project. |

**View**

| Entry | Meaning |
|---|---|
| **Action editor** | Shows or hides the Action editor (not in On Air mode, which hides it). |
| **Log** | Shows or hides the Log. |
| **Show Edits on the Renderer** | On (default): changes made in the Action editor are sent at once to the Preview renderer, or to the Program renderer when there is no Preview channel ([Live edits](#control-live-edits)). The same as the check box of the Action editor. |

**Help**

| Entry | Meaning |
|---|---|
| **OBC Manual** (F1) | Opens this chapter in the help viewer. F1 anywhere opens the section of the panel or dialog that has the focus. |
| **Manual (PDF)** | Opens the PDF manual, when it is installed. |
| **About OBC Control…** | The version, the licence and the copyright. |

### The toolbar {#control-toolbar}

| Item | Meaning |
|---|---|
| **New project**, **Open**, **Save** | As in the File menu. |
| **Renderers & Channels** | Opens [Renderers & Channels](#control-renderers-channels). |
| **New action** | The menu of the action types, as **Actions → New action**. Hidden in On Air mode. |
| **Filter by name** | Shows only the tiles whose name contains the text (in every tab; a group stays when one of its actions matches). While a filter is set, tiles cannot be moved or resized. |
| **Builder** / **On Air** | The mode: off = **Builder**, on = **On Air** (red) ([Builder and On Air modes](#control-modes)). |

### The status bar {#control-status-bar}

Messages appear on the left for a few seconds: why a verb failed (*Lower third Execute
failed: …*), *No Preview channel: set one in Renderers & Channels*, *No room there: the
block would cover another one*, the results of database saves. On the right:

| Indicator | Meaning |
|---|---|
| ● **REST :9200** | The REST API runs on that port (green), or could not start (red, *failed*; the tooltip has the reason). The tooltip says on which interfaces it listens and whether a token is required. Hidden while the REST API is off. |
| ● **Web panel** *address* | The web panel runs at that address (green; the text can be selected and copied to type it on a tablet), or could not start (red). Hidden while the panel is off. |
| **Database:** *state* | *offline*, *connecting…*, *not logged in (server)*, *logging in…* or *user@server*. Its menu: **Log In…** (the login window), **Log Off**, and **Forget Saved Password** when a password is remembered. Scene and image fields choose from the database once logged in; paths can always be typed. |
| ● *renderer name* | One light per renderer: green *connected*, blue *connecting*, red *unreachable* (retried every 3 seconds), grey *disabled*. The tooltip shows its address, the last error and its channels. |

### The log {#control-log}

The **Log** lists, one row each, every command OBC Control sends and the renderer's answer:

| Column | Meaning |
|---|---|
| **Time** | When the answer came (hours, minutes, seconds, milliseconds). |
| **Action** | The action that sent it. |
| **Renderer** | The renderer it went to; **REST** or **Web** for calls of the REST API and the web panel. |
| **Command** | The command, as sent (the tooltip shows a long one whole). |
| **Reply** | The renderer's answer; for REST and web calls the HTTP status and error. |

Rows of errors (an `ERROR` answer, a renderer that is not connected, an action that cannot
run and why) are red. The last 5000 rows are kept; the view follows new rows while it is
scrolled to the end. A right-click offers **Clear the log**. The log is not written to a
file.

## Projects {#control-projects}

A project is the tabs with their actions and the place and size of each tile. The renderers
and channels are not in the project: they are settings of the computer, so that one project
runs in a studio and in a rehearsal room with different renderers.

* **File → Save** writes a project file, `name.obcctl`; **Open…** and **Open Recent** open
  one. The file is replaced safely (a crash during the save leaves the old file).
* **Save to Database…** and **Open from Database…** keep projects in OBC Database, where
  every OBC Control and OBC Editor logged in to it can see them
  ([below](#control-database-projects)).
* **Save the changes to the project?** (**Save**, **Discard**, **Cancel**) comes before
  anything replaces a changed project: New, Open, a recent project, a project from the
  database or from OBC Editor, Quit.

### Projects in OBC Database {#control-database-projects}

OBC Control logs in to the database with the login window and settings of OBC Editor
([the login window](#editor-login)): the same server, user and remembered password. A
project is a file of its own type, *OBC Control Project*, in any folder of the database.

**Open from Database…** logs in when needed and opens the picker on the files of that type
([Choosing from the database](#control-asset-picker)); the status line shows who saved the
selected project last and when. A database where no project was saved yet says *No OBC
Control project has been saved to this database yet.*

**Save to Database…** opens the same picker with a **Name** field (the project's name, spaces
as underscores) and saves into the chosen folder. The first project saved to a database
registers the file type, which needs a user with administrator rights once. When a project
of that name is in the folder already, it asks *A project named "…" is already in … (saved
by …). Replace it?*.

From then on **Save** (Ctrl+S) saves to the same file of the database. When somebody else
saved that file since it was opened here, Save asks *… was changed in the database since you
opened it (saved by …). Save over those changes?*; **Cancel** keeps both. No lock is held
while a project is open, so that a project can stay open for a whole show on several
computers.

### Logging in to the database {#control-database-login}

At the start OBC Control logs in by itself when a password is remembered (or the variable
`OBC_GH_PASSWORD` is set). Otherwise it asks when something needs the database: **Open
from Database…**, **Save to Database…**, the **…** buttons of scene and image fields, a
database project reopened at the start, `--open-db` and a project handed over by OBC
Editor. **Log In…** in the menu of the **Database:** indicator of the status bar logs in at
any time; **Log Off** ends the session and **Forget Saved Password** removes a remembered
password.

The login window is OBC Editor's (**Asset Server Login**, [the login window](#editor-login)):
**Server:** (the host and the naming port, 19396 for OBC Database), **Server name:**,
**User:**, **Password:** and **Remember password**. The settings are shared with OBC
Editor: a server, user and password remembered in one program are used by the other.

* With `--open-db` or a project handed over by OBC Editor, the window shows that database and
  user; the remembered password is filled in only when it belongs to that same server and
  user.
* When no password is remembered, the variable `OBC_GH_PASSWORD` fills the field (it is
  stored only when **Remember password** is ticked).
* A failed login shows the reason in the window. **Work Offline** (or closing the window)
  cancels what needed the database; nothing else changes.

### Choosing from the database {#control-asset-picker}

The picker of OBC Control lists the folders of the database on the left and the files of
one type (scenes, images or projects) of the selected folder on the right.

| Item | Meaning |
|---|---|
| Filter | Typing narrows the files of the folder by name; **Enter** searches the whole database instead (the list then shows the results; clearing the filter goes back to the folder). |
| Folder tree | The folders of the database, as in OBC Editor's Asset View. |
| File list | The scenes, images or projects of the folder. A double-click chooses one. |
| **Name** | Save to Database only: the project's name in the chosen folder. |
| Status line | What is being read, the number of files shown, the selected project's last save, or why nothing can be chosen (*Not logged in to the database.*, *Choose a folder.*). |
| **OK**, **Cancel** | Choose the selected file (or save under the name), or close. |

The chosen path is written as `/folder/…/name`; a search result whose folder cannot be read
is written as its `<uuid>`.

### The project file {#control-project-file}

A project file is JSON text:

```
{
    "format": "obc-control-project",
    "version": 1,
    "tabs": [
        {
            "name": "Show",
            "actions": [
                {
                    "id": "b78852b0-1e30-425c-be34-414c7fcb7ec1",
                    "name": "Opener",
                    "type": "sceneLoader",
                    "colour": "#2f6fb3",
                    "delay": 0,
                    "shortcut": "Ctrl+1",
                    "tooltip": "The show's opening sequence",
                    "channel": "",
                    "data": {"scene": "/Shows/Studio/Opener", "layer": "MAIN_LAYER", "mode": "take", "resetStage": false},
                    "layout": {"col": 0, "row": 0, "cols": 1, "rows": 1}
                }
            ]
        }
    ],
    "playlists": [],
    "settings": {}
}
```

| Key | Meaning |
|---|---|
| `format`, `version` | Always `obc-control-project`; the format's version (1). A file of a newer version opens; what this version does not know is kept. |
| `tabs` | The tabs in order, each with its `name` and `actions`. |
| `id` | The action's identifier (a UUID); REST calls may use it. |
| `name`, `colour`, `delay`, `shortcut`, `tooltip`, `channel`, `titleSize` | The common fields of the [Action editor](#control-action-editor) (`delay` in milliseconds; `channel` empty = Program; `titleSize` `large` or `xlarge`, absent = normal). |
| `type` | `sceneLoader`, `sceneOut`, `template`, `director`, `visibility`, `transformation`, `text`, `image`, `alpha`, `omo`, `camera`, `cleanupRenderer`, `tlInit` (Initialize Transition Logic), `command` or `group`. |
| `link` | The link of [linked actions](#control-linked) (absent when not linked). |
| `data` | The fields of the type; a group's actions are in `data.children`. |
| `layout` | The tile's cell and size on the grid (for a group's action: on the group's inner grid). |
| `playlists` | The [playlists](#control-playlists), written only when there is one: each with `id`, `name`, `cursor` (the page id of the cursor), `advance` (Advance after Take), `pages`, `groups` (`id`, `name`, `collapsed`), `sort` (`column`: empty, `number`, `description`, `template`, `layer` or `duration`; `descending`) and `carousel` (`duration` in seconds, `loop`); a page has `id`, `number`, `description`, `channel` (empty = Program), `group` (its group's id, when it has one), `duration` (seconds in the carousel, when set) and `data` (the fields of a Template action: scene, fields, values, Transition Logic). The pages are in their stored order; a group's pages follow each other. |

Keys that this version does not know, anywhere in the file, are kept and written back on
save, so that a project made by a newer OBC Control survives a save by an older one. An
action of a type this version does not know is kept unchanged, shown as *not supported* and
never run.

## Renderers and channels {#control-renderers-channels}

**Settings → Renderers & Channels…** (or the toolbar button) lists the renderers OBC Control
talks to and groups them into channels. These are settings of the computer and the user,
not of the project.

![Renderers & Channels: two renderers in the Program channel, one in the Preview channel](images/control-renderers.png){width=80%}

**Renderers** (the command port, 6100 by default):

| Column | Meaning |
|---|---|
| **Name** | The renderer's name in the status bar, the log and the channels. Empty: its host. |
| **Host** | The host name or address of the computer that runs it. |
| **Port** | Its command port (OBC Renderer's `--port`, 6100 by default; a second renderer on one computer 6110, a third 6120 …; [several instances](#renderer-instances)). |
| **Enabled** | Off: OBC Control does not connect to it and sends it nothing; its light is grey. |

**+** adds a renderer (*Renderer n*, `127.0.0.1:6100`), the bin removes the selected one
(and from its channels).

**Channels** (every renderer of a channel receives its commands):

| Column | Meaning |
|---|---|
| **Name** | The channel's name, chosen in the actions' **Channel** field. Names are unique; a channel without a name is dropped on OK. |
| **Role** | **Program**: the channel of every action that names no other channel. **Preview**: the channel of **Preview** and of live edits. **—**: a channel of its own that actions choose by name (for example a second output). One channel has the Program role and at most one the Preview role: choosing a role takes it from the channel that had it. |
| **Renderers of the channel** | The renderers that receive the selected channel's commands, ticked. A renderer may be in several channels; a channel may have several renderers (a main and a backup renderer get the same commands). |

**+** adds a channel, the bin removes the selected one. **OK** refuses a list of channels
without a Program channel (*One channel needs the Program role.*). The changes apply at once:
renderers whose address did not change keep their connection and what they were sending.

**Connections.** OBC Control keeps one connection to each enabled renderer and connects
again every 3 seconds when it is lost or cannot be made (a connection attempt gives up after
3 seconds). Each renderer receives the commands of one action after the other, each command
after the answer to the previous one, so that actions fired quickly never mix their
commands. An answer starting with `ERROR` stops that action's remaining commands on that
renderer; an answer that does not come in 30 seconds counts as an error. An action sent to a
channel whose renderers are all disabled or not connected fails at once (*channel … has no
enabled renderer*, *… is not connected*).

## Tabs and the canvas {#control-canvas}

Each tab is a canvas: a grid of cells (172 × 96 pixels) where every action is a tile at a
cell, one or more cells wide and high. Empty cells are allowed; the canvas grows and
scrolls as needed.

![Tiles in their states: on air (red), in error (yellow), previewed (PVW), a linked copy, a group with three actions, tile fields](images/control-tiles.png){width=100%}

A tile shows:

| Part | Meaning |
|---|---|
| Colour strip | The action's colour, its type icon and its name (normal, large or extra large, the editor's **Title**). A linked copy has a chain icon; an action inside a group its place in the group's order (1, 2 …); a group that is too small for its actions a *+n* badge (the number hidden). |
| State line | What the action does (*Scene Loader*, *Text · $Ticker$Text*, *Out · all layers* …) while idle, or its state on the Program channel (below). |
| **PVW** | The action's state on the Preview channel: green on air, yellow error, blue sending. |
| Shortcut | The action's own key. |
| Operation icon | A Director's operation (start, stop, continue, reverse, go to, show). |
| Tile fields | Editors of the values chosen for the tile ([Tile fields](#control-tile-fields)); they can be changed On Air too. |
| Border | Red: on air. Yellow: error. Blue: sending. Dashed: selected. |

**States** (per channel):

| State | Meaning |
|---|---|
| Idle | Nothing sent, or the last verb succeeded and the action holds no layer. |
| *sending…* | A verb is under way (its delay, or commands waiting for answers). |
| **ON AIR** | The action's scene is on its layer: its last take (Scene Loader, Template with **Load the scene on Execute**) succeeded on every renderer of the channel. It ends when another action takes that layer, or an Out, Scene Out or Cleanup empties it. A template shows its scene's name too. A group is on air when one of its actions took a layer. |
| **ERROR** | The last verb failed; the tooltip says why (the renderer's answer, *not connected* …). The next successful verb clears it. |

The tooltip of a tile shows its own tooltip, *Click: Execute · Ctrl+click: Preview* and the
last error.

**Mouse.**

| Action | Meaning |
|---|---|
| Click on the tile's body | **Execute**. On a group's first row: the whole group. |
| Ctrl+click on the body | **Preview** (with a Preview channel). |
| Click on the colour strip or the tile fields | Selects the tile without running it. |
| Double-click | Opens the action in the Action editor (Builder mode). |
| Right-click | The block menu (Builder mode; below). |
| Drag (strip or body) | Builder mode: moves the tile to another cell. The tile follows the mouse; the outline shows the cell it will take, red where it would cover another tile (the drop is then refused and the tile glides back). Dropped on a free cell of a group's inner grid it moves into the group; dragged out of the group onto the canvas it leaves the group. Near an edge the canvas scrolls. Esc cancels. |
| Drag the corner handle | Builder mode: resizes the tile in cells, refused where it would cover another tile. |

**The block menu** (right-click, Builder mode):

![The block menu of a group](images/control-block-menu.png){width=30%}

| Entry | Meaning |
|---|---|
| **Execute**, **Update**, **Preview** | Run the verb on this action (the verbs it has). |
| **Edit** | Shows the action in the Action editor. |
| **Size…** | A dialog for the tile's size in columns and rows (1–64). A group shows its actions below its own first row; those that do not fit are hidden (and still run). Refused where the tile would cover another one: move the tiles next to it first. |
| **Duplicate**, **Duplicate as linked**, **Unlink**, **Delete** | As in the Actions menu; **Unlink** for a linked copy ([Linked actions](#control-linked)). |
| **Move out of group** | For an action in a group: moves it to the first free cell of the tab. |
| **Move into group** | The groups of the project (any depth): moves the action into the chosen group, at its first free cell (the group grows when it is full). |
| **New action** | A new action of a type on this tab. |

**Keyboard** (with the canvas focused): the arrow keys select the next tile in reading order
(Left, Right) or the nearest one above or below (Up, Down); Home and End the first and the
last; Return and Enter Execute, Ctrl+U Update, F9 Preview; Delete deletes the selected
action (Builder mode). See [Keyboard shortcuts](#control-shortcuts).

### Tabs {#control-tabs}

A project has one tab or more; each tab is a canvas of its own, and the tab bar above the
canvas switches between them. **Tabs → New tab** (or **New tab** in the right-click menu of
the tab bar) opens the **New tab** window: type the **Name** (*Tab n* is offered) and press
**OK**; the tab is added at the end and shown. **Rename tab…**, a double-click on a tab or
**Rename…** in its right-click menu opens the **Rename tab** window with the tab's name. An
empty name changes nothing; **Cancel** neither. The tabs are saved with the project, in
their order; actions do not move between tabs, but [linked copies](#control-linked) can be
on several. Adding, renaming, deleting and sorting tabs is for Builder mode only.

## Actions {#control-actions}

An action is one tile: a type, its fields, and the channel its commands go to. The types,
in the order of the New action menus:

| Type | What it does | Verbs |
|---|---|---|
| **Scene Loader** | Puts a scene on a layer and starts it, or shows its first frame. | Execute, Continue, Out |
| **Scene Out** | Takes the scene off a layer, or off all three. | Execute |
| **Template** | Fills the fields of a template scene and takes it on air; a [Transition Logic template](#control-tl-templates) goes into a layer of its master scene. | Execute, Continue, Update, Out |
| **Director** | Runs an animation director: start, stop, continue, reverse, go to, show a time. | Execute, Continue |
| **Visibility** | Shows, hides or toggles a container. | Execute (On / Off: Continue too) |
| **Transformation** | Sets a container's position, rotation and scaling. | Execute, Update |
| **Text** | Sets a container's text. | Execute, Update |
| **Image** | Sets a container's texture image. | Execute, Update |
| **Alpha** | Sets a container's Alpha value. | Execute, Update |
| **Omo** | Chooses the visible child of a container's Omo. | Execute, Update |
| **Camera** | Switches the camera of a layer. | Execute |
| **Cleanup Renderer** | Empties all layers and frees the renderers' memory. | Execute |
| **Initialize Transition Logic** | Puts a Transition Logic master on the renderers and every layer of it to its out state. | Execute |
| **Command** | Sends commands typed by the user. | Execute |
| **Action Group** | Runs its actions in order. | Every verb one of its actions has |

Every action that has Execute has **Preview** too.

### Verbs {#control-verbs}

| Verb | Meaning |
|---|---|
| **Execute** | Runs the action on its channel (Program unless the action names another), after its **Delay**. |
| **Continue** | The next step: continues the stage (Scene Loader), the director (Director), the template's **On Continue** operation, or hides (Visibility On / Off). |
| **Update** | Sends the action's values again without loading or starting anything: the template's field values, the container action's value. |
| **Out** | Takes the action's scene off its layer (Scene Loader, Template). |
| **Preview** | Execute on the Preview channel, whatever channel the action names. |

A verb answers when every renderer of the channel answered. In On Air mode a click or key
on an action inside a group runs its whole top-level group ([Builder and On Air
modes](#control-modes)).

**Paths.** Scenes and images are written as their path in the database: `folder/name`,
`/folder/name` or with the type, `SCENE*folder/name`, `IMAGE*folder/name`; a `<uuid>` (and
for scenes a `#handle`) is sent as it is. Containers are written as their name path from the
scene's root, `$Group$Title` (also accepted: `Group/Title`, `Group$Title`); a single name finds
the first container of that name. Names with blanks, `$`, `*` or `"` cannot be addressed.
Arguments with blanks are sent in double quotes.

Below, `<L>` is the action's layer (`FRONT_LAYER`, `MAIN_LAYER`, `BACK_LAYER`) and `<C>`
the container, `RENDERER*<L>*TREE*$Group$Title`.

### Scene Loader {#control-action-scene-loader}

![Scene Loader](images/control-editor-scene-loader.png){width=55%}

| Field | Meaning |
|---|---|
| **Scene** | The scene. **…** chooses it in the database ([the picker](#control-asset-picker)); with other Scene Loaders and templates in the project it offers their scenes too. |
| **Layer** | **Front**, **Main** (default) or **Back**. |
| **Mode** | **Take (load and start)**: the scene goes on the layer and its stage starts. **Load (show the first frame)**: the scene goes on the layer at the stage's start, not running (start it later with Continue or a Director). |
| **Reset the stage before starting** | Take only: the stage goes to its start before it starts (otherwise a scene that was on air continues from where it is). |

| Verb | Commands |
|---|---|
| Execute | `RENDERER*<L> SET_OBJECT SCENE*<scene>`, then Take: (`RENDERER*<L>*STAGE SHOW 0` when resetting) `RENDERER*<L>*STAGE START`; Load: `RENDERER*<L>*STAGE SHOW 0`. |
| Continue | `RENDERER*<L>*STAGE CONTINUE` |
| Out | `RENDERER*<L> SET_OBJECT "NULL"` |

### Scene Out {#control-action-scene-out}

![Scene Out](images/control-editor-scene-out.png){width=55%}

| Field | Meaning |
|---|---|
| **Layer** | The layer to empty. |
| **All layers (front, main and back)** | Empties all three. |

Execute sends `RENDERER*<L> SET_OBJECT "NULL"` for the layer (or each of the three). The
scenes stay in the renderer's memory: the next take of them is fast.

### Template {#control-action-template}

A template is a scene with a **ControlObject** container: its fields (texts, numbers,
images …) are filled by OBC Control ([the Control plugins](#plugins)). The editor builds the
form of the fields by itself ([Templates and their fields](#control-templates)).

![Template, with the fields read from the scene](images/control-editor-template.png){width=55%}

| Field | Meaning |
|---|---|
| **Scene** | The template scene. **…** chooses it in the database. |
| **Layer** | The layer it goes on (default Main). |
| **ControlObject** | The container that holds the ControlObject function, as a name path. Empty: **Read fields** finds the first container that has one. **Pick…** chooses it from the scene's tree (the containers with a ControlObject in bold) and reads its fields at once. Choosing a **Scene** (from the database, a suggestion, or typing it and pressing Enter) empties this field and reads the fields of the scene's first ControlObject at once. |
| **Load the scene on Execute** | On (default): Execute puts the scene on the layer before filling the fields. Off: Execute fills the fields of the scene already on the layer. |
| **Director** | The director the two operations below run on: a director of the template scene, a typed name, or empty for the whole stage. **Refresh** reads the template scene's directors from the Preview renderer (else Program) without putting the scene on a layer, as for the [Director action](#control-action-director); the status line says how many were found or why not, and the tooltip of each shows its stops and tags. |
| **On Execute** | What runs after the fields are filled: *(nothing)*, **START** (default), **CONTINUE**, **STOP**, **START REVERSE**, **CONTINUE REVERSE**. |
| **On Continue** | What Continue runs (default **CONTINUE**); *(nothing)* = no Continue. |
| **Read fields** | Reads the fields and their current values from the scene ([below](#control-templates)). |
| **Fields** | One row per field: its editor and the **Tile** check box. |

| Verb | Commands |
|---|---|
| Execute | `RENDERER*<L> SET_OBJECT SCENE*<scene>` (with Load), then for each field with a value `<CO>*in SET ON <field> SET <value>` and `<CO>*error GET` (a non-empty answer is an error and stops), then the **On Execute** operation, `RENDERER*<L>*STAGE[*DIRECTOR*<director>] START`. `<CO>` is `RENDERER*<L>*TREE*$…*FUNCTION*ControlObject`. |
| Update | The field commands only. Fails when no field has a value. |
| Continue | The **On Continue** operation. |
| Out | `RENDERER*<L> SET_OBJECT "NULL"` |

### Transition Logic templates {#control-tl-templates}

A template whose ControlObject is in **Transition Logic** mode ([the editor's Transition
Logic](#editor-transition-logic)) is an *object scene*: it does not take the whole layer but
goes into a layer of a **master** scene, the background scene that holds the Transition Logic
layers (each a container with the [Toggle](#plugin-toggle) plugin and a director of the
same name, whose stops are the layer's states; `O` is out). Several object scenes can be on
air at once in different layers of one master, and taking a second object into a layer
animates from the state of the first one to its own, as Viz Trio and Viz Arc do.

![A Transition Logic template](images/control-editor-tl-template.png){width=55%}

**Read fields** finds it by itself: when the ControlObject's *Transition Logic* is on, it
reads the ControlObject's **layer**, **state** and **background** (the master's name; empty =
`default`, in the object scene's folder), then reads the master's layers and the layer
director's states (on the Preview renderer, else Program; nothing goes on air). The editor
then shows a line *Transition Logic: layer …, state …, master …* instead of **Layer**, **Load
the scene on Execute**, **Director**, **On Execute** and **On Continue**, which do not apply.
The line is amber when something does not fit: a layer the master does not have, a state the
layer director does not have, or a state that cannot be reached from `O` directly (a take
animates only between neighbouring stops, see below). Each field also remembers the container
it fills (its name path in the object scene): a field that has none is named in the line.

| Verb | What is sent (to every renderer of the channel) |
|---|---|
| Execute | When the renderer does not have the master yet: `RENDERER*MAIN_LAYER SET_OBJECT SCENE*<master>`, `RENDERER*MAIN_LAYER*TREE GET_EX 1 1 0 1`, and for every Toggle layer `#<t>*FUNCTION*Toggle*reset INVOKE` and `RENDERER*MAIN_LAYER*STAGE*DIRECTOR*$<layer> SHOW $O`. Then `RENDERER*MAIN_LAYER*TREE*$<layer>*FUNCTION*Toggle*object SET SCENE*/<folder>/<object>`; with field values the loaded copy's tree (`…TREE GET_EX 1 1 0 1`, `#<other>*SUBSCENE*TREE GET`) and one `#<container>*<property> SET <value>` per field; last `RENDERER*MAIN_LAYER*STAGE*DIRECTOR*$<layer> GOTO_TRIO $<from> $<to>`, or when the layer is already in that state `… SHOW $<state>` and `…*FUNCTION*Toggle*switch INVOKE`. |
| Continue | `RENDERER*MAIN_LAYER*TREE*$<layer>*FUNCTION*Toggle*continue INVOKE` |
| Update | The field part on the visible copy (`current`): the tree, `#<current>*SUBSCENE*TREE GET`, the SETs. Nothing moves. |
| Out | `…*FUNCTION*Toggle*object SET ` (the empty object) and the animation to `O`. |

The fields of a loaded object are set directly on its containers, never through the
ControlObject, because the copy in the master is not a scene of its own.

**Filter Continues.** When the object scene's ControlObject has **Filter Continues** on
([the editor's Transition Logic](#editor-transition-logic)), Read fields says *continues
filtered* in the Transition Logic line. While such an object is the one in its layer (on a
channel), **Continue** of any template or page of that layer is not sent: Toggle would not
continue the object anyway, so OBC Control refuses it with *the object on Transition Logic
layer … filters continues (Filter Continues)* in the log and the status bar, and the
**Continue** button of such a page is off. Taking another object into the layer, Out or
Initialize ends it. Take and Out are not changed (the switch and the out animation are
Toggle's).

**States.** OBC Control keeps, per renderer, the master it loaded and the state of every
layer: the next take animates from there. Two takes into the same layer animate from the
first state to the second; states that are not neighbouring stops of the layer director (a tag
or a pause between them separates them too) cannot animate, and such a take is refused
before anything is sent (*layer … has no animation from … to …*). A tile is **ON AIR** while its
object is the one in its layer; taking another object into that layer, Out, or anything that
loads or empties the main layer (a Scene Loader on it, Scene Out, Cleanup Renderer) ends it. After such a load
the next Transition Logic take loads the master again. The master always goes on the main
layer. Transition Logic templates are not sent as [live edits](#control-live-edits).

#### Initialize Transition Logic {#control-action-tl-init}

![Initialize Transition Logic](images/control-editor-tl-init.png){width=55%}

**Master scene**: the master. Execute puts it on the main layer of every renderer of the
channel and every Transition Logic layer to `O` without animation (the first two lines of the
Execute above); every template of that master is then off air, and the next takes animate
from `O`. Use it before a show, or when the renderers were changed by something else.

### Director {#control-action-director}

![Director, going from one stop point to another](images/control-editor-director.png){width=55%}

| Field | Meaning |
|---|---|
| **Layer** | The layer whose scene has the director. |
| **Scene** | Where the director names are read from (not sent on Execute): a scene, loaded into the renderer's memory without putting it on a layer, or, empty, the scene on the layer. **…** offers the project's scenes and the database. |
| **Refresh** | Reads the scene's directors, their stop points and tags from the Preview renderer (else Program). The status line says how many were found, or why not (*Nothing is on the main layer of …*). |
| **Director** | A director of the scene (Refresh lists them; the tooltip shows its stops and tags), a typed name, or empty for the whole stage. A sub-director is written `$Parent$Child`. |
| **Operation** | **START**, **CONTINUE**, **STOP**, **START REVERSE**, **CONTINUE REVERSE**, **GOTO**, **SHOW**. |
| **Go to** | GOTO: from which stop point or tag to which (listed after Refresh, or typed). |
| **Time** | SHOW: the time in seconds to show. |

| Verb | Commands |
|---|---|
| Execute | `RENDERER*<L>*STAGE[*DIRECTOR*<director>] <operation>`; GOTO `… GOTO <from> <to>`; SHOW `… SHOW <time>`. |
| Continue | `RENDERER*<L>*STAGE[*DIRECTOR*<director>] CONTINUE` |

### Container actions: Visibility, Transformation, Text, Image, Alpha, Omo {#control-action-container}

These change one container of the scene on a layer. They share the first rows:

![Transformation](images/control-editor-container.png){width=55%}

| Field | Meaning |
|---|---|
| **Layer** | The layer whose scene has the container. |
| **Scene** | Where **Pick…** reads the tree from (not sent): a scene, loaded into memory only, or, empty, the scene on the layer. It also limits [live edits](#control-live-edits) to that scene. |
| **Container** | The container's name path, `$Group$Title`. **Pick…** reads the scene's tree from the Preview renderer (else Program) and opens [Pick a container](#control-pick-container). |
| **Show the value on the tile** | Transformation, Text, Image, Alpha, Omo: the tile shows an editor of the value ([Tile fields](#control-tile-fields)). |

Then the value of the type:

| Type | Field | Commands (Execute and Update) |
|---|---|---|
| Visibility | **Mode**: **On**, **Off**, **Toggle**, **On / Off (Execute on, Continue off)** | On `<C>*ACTIVE SET 1`; Off `<C>*ACTIVE SET 0`; Toggle asks `<C>*ACTIVE GET` and sets the other state; On / Off: Execute `SET 1`, Continue `SET 0`. No Update. |
| Transformation | **Position**, **Rotation**, **Scaling**: X, Y, Z each, and a check box that sends that row | `<C>*TRANSFORMATION*POSITION SET x y z`, `…*ROTATION SET …`, `…*SCALING SET …` for the rows ticked (Position by default). |
| Text | **Text** (several lines) | Asks `<C>*GEOM*OBJECT_TYPE GET`; a Modern text gets `<C>*GEOM*UTF8_TEXT SET <text>`, a Legacy text `<C>*GEOM*TEXT SET <text>`. The text is sent as typed. A container without a text is an error. |
| Image | **Image** (… chooses it in the database) | `<C>*TEXTURE*IMAGE SET IMAGE*<image>` |
| Alpha | **Alpha** (0–100) | `<C>*ALPHA*ALPHA SET <value>`; the container needs the Alpha function. |
| Omo | **Visible container** (0 = the first child) | `<C>*FUNCTION*Omo*vis_con SET <n>`; the container needs the Omo function. |

![Text, its value shown on the tile](images/control-editor-text.png){width=55%}

### Camera {#control-action-camera}

![Camera](images/control-editor-camera.png){width=55%}

| Field | Meaning |
|---|---|
| **Layer** | The layer whose scene switches camera. |
| **Camera** | 1–16. |
| **Show the value on the tile** | The tile shows the camera number to change it there. |

Execute sends `RENDERER*<L>*CURRENT_CAMERA SET <n>`.

### Cleanup Renderer {#control-action-cleanup}

![Cleanup Renderer](images/control-editor-cleanup.png){width=55%}

Execute empties the front, main and back layers of every renderer of the action's channel at
once, without a question, and removes the scenes, geometries, materials, images and fonts
that no layer uses from the renderers' memory. Every change made to the scenes is gone: the
next take reads them from the database again. The commands, in order:

```
RENDERER*FRONT_LAYER SET_OBJECT "NULL"
RENDERER*MAIN_LAYER SET_OBJECT "NULL"
RENDERER*BACK_LAYER SET_OBJECT "NULL"
SCENE CLEANUP
GEOM CLEANUP
MATERIAL CLEANUP
IMAGE CLEANUP
FONT CLEANUP
SCENE CACHE_CLEANUP
```

**Actions → Clean Up All Channels…** does the same on every channel, after a question.

### Command {#control-action-command}

![Command](images/control-editor-command.png){width=55%}

**Commands**: one command per line, sent in order, each after the answer to the previous one.
An `ERROR` answer stops the rest. Empty lines are skipped. The commands are those of the
renderer's [command port](#renderer-command-port), for example
`RENDERER*MAIN_LAYER*STAGE*DIRECTOR*Default START`.

### Action Group {#control-action-group}

A group runs its actions in order: each one after its own **Delay**, counted from the start of
the previous one (the group's own Delay comes first). The group waits for all of them; it
fails when one of them fails, and the others still run. A verb runs on those of its actions
that have it (Continue continues those that can continue …).

![Action Group: its actions, and the selected one below](images/control-editor-group.png){width=55%}

| Item | Meaning |
|---|---|
| Actions of the group | The actions in their order. Drag to reorder, or use the arrows. |
| **Add** | A new action of the chosen type at the end of the group. |
| **Add existing…** | Moves or copies actions of the project into the group (below). |
| Up, down arrows | Move the selected action earlier or later. |
| Bin | Deletes the selected action from the project, after asking (**Move out of group** in the block menu keeps it). |
| **Child** | The selected action's own fields, as in the Action editor. Its **Channel** *(as the group)* follows the group's; it has no shortcut of its own. |

**Add existing…** lists the other actions of the project (*name (type, tab …)*); choose one
or more and **Move into the group (the tile leaves its tab)** or **Copy into the group (the
action stays where it is)**.

On the canvas the group's first row is its own tile; its actions sit on the cells below
it, and can be dragged in and out. In Builder mode a click on an action inside the group
runs that action alone; in On Air mode (and on the web panel) it runs the whole group.
Groups may contain groups.

### Linked actions {#control-linked}

**Duplicate as Linked** makes a copy that stays the same as the original: the name, type,
fields, delay, channel, colour and tooltip of all linked copies change together, in every
tab and group. Each copy keeps its own place and size, shortcut, title size and the choice
of tile fields. A linked copy shows a chain icon on its tile, and the Action editor shows
*Linked with n others* with an **Unlink** button that makes it independent (the block menu
has **Unlink** too). Groups cannot be linked (link their actions instead). When the last
other copy is deleted, the one left is no longer linked.

## The Action editor {#control-action-editor}

The **Action editor** dock shows the selected action. Every change is written into the
project at once (and shown on the renderer with [live edits](#control-live-edits)); there is
no Apply button. In On Air mode the editor is hidden. Every action has these fields first:

| Field | Meaning |
|---|---|
| **Linked with n others**, **Unlink** | Shown for a [linked copy](#control-linked). |
| **Name** | The tile's name; REST calls may use it. |
| **Type** | The action's type. Changing it keeps the name, delay, shortcut, tooltip, channel and, where the new type has them, the layer, container and scene. |
| **Delay** | Milliseconds to wait before Execute or Preview sends anything (in a group: after the previous action's start). |
| **Channel** | **(Program)** or a channel by name. Preview always goes to the Preview channel. A channel that no longer exists shows *(missing)*, and the action fails until another is chosen. |
| **Colour** | The colour of the tile's strip (a colour dialog). |
| **Title** | The size of the name on the tile: **Normal**, **Large**, **Extra large**. |
| **Shortcut** | One key or key combination that runs Execute anywhere in the window ([Keyboard shortcuts](#control-shortcuts)); the cross clears it. Not for actions inside a group. |
| **Tooltip** | The tile's tooltip. |
| **Size** | The tile's size in columns and rows (refused where it would cover another tile). |

Numbers can be typed, or changed by pressing in the field and moving the mouse (right or up
raises, left or down lowers; Ctrl in steps of 0.1, Shift+Ctrl 0.01, Alt 10, Shift+Alt 100).

### Live edits {#control-live-edits}

For Visibility, Transformation, Text, Image, Alpha, Omo, Camera and Template actions the
editor has:

| Item | Meaning |
|---|---|
| **Show edits on the renderer** | On (default): each change of the action's values is sent at once (150 ms after the last change) to the Preview channel's renderers, or to Program when there is no Preview channel, so that the scene on the layer shows it. It sends Update (Execute for Visibility and Camera; nothing for Toggle). The same switch as **View → Show Edits on the Renderer**. |
| **Reset to scene values** | Sets the values back to what the scene had before this action changed it, and sends them. Before its first change an action reads those values with GET; a Template takes them from **Read fields**. |
| Status line | Why an edit was not shown, for example that the action's scene is not on the layer. |

Nothing is ever loaded by a live edit: when the action has a **Scene**, its edits are sent
only while that scene is on the layer (asked with `RENDERER*<L> GET_OBJECT_LOCATION_PATH`).
Live edits are written to the log but never change a tile's state.

### Pick a container {#control-pick-container}

**Pick…** reads the tree of the scene (the **Scene** field's scene loaded into the renderer's
memory, or the scene on the layer) from the Preview renderer, else from Program, and shows
it:

![Pick a container](images/control-pick-container.png){width=50%}

| Item | Meaning |
|---|---|
| Header | Which scene's tree, read from which renderer. |
| **Filter by name** | Shows the containers whose name contains the text (with their parents). |
| **Container** | The tree; a container with a geometry has the geometry icon. For a Template the containers with a ControlObject are bold. The tooltip shows the name path. |
| **Functions** | The container's functions (Alpha, Omo, ControlObject …). |
| **OK** | Writes the selected container's name path into the field (a double-click does the same). |

Pick… and **Refresh** of the Director need a connected renderer in the Preview or Program
channel: *no renderer of the Preview or Program channel is connected* otherwise.

## Templates and their fields {#control-templates}

**Read fields** of a Template action loads the template scene into the Preview renderer's
memory (else Program's; no layer is touched), finds its ControlObject, asks it for the list
of its fields and for each field's current value, and builds the form. The status line says
*3 fields of $LowerThird read from Preview 1* or why not. Values typed before stay for
fields that are still there; new fields take the scene's values, which are also kept for
**Reset to scene values**. Read fields again after the template scene changed.

Each field gets an editor of its type:

| Field type | Editor |
|---|---|
| `text` | A line; at most the field's number of characters; upper case only when the field asks for it. |
| `richtext` | Several lines (on a tile: Enter is a new line, Ctrl+Enter commits). |
| `integer` | A whole number within the field's minimum and maximum. |
| `float` | A number within the field's minimum and maximum. |
| `duplet`, `triplet` | Two or three numbers. |
| `image` | An image path, with **…** for the database. |
| `geom`, `material` | An object's path (`GEOM*folder/name`, `MATERIAL*folder/name`). |
| other types | A line, sent as typed. |

| Item | Meaning |
|---|---|
| Label | The field's description from the scene. A right-click → **Rename label…** opens the **Field label** window, which gives the field a label of the project's own (empty: back to the description); the tooltip shows the field's id, type and limit. |
| **Tile** | Shows this field on the action's tile. A new template shows its first three fields. |

Values are sent on Execute (with the scene, before the operation) and on Update (alone).
Fields left untouched since Read fields are sent too, with the scene's value.

### Tile fields {#control-tile-fields}

The values chosen with **Tile** (templates) or **Show the value on the tile** (Text, Image,
Alpha, Omo, Camera, Transformation) are editors on the tile itself, in a compact form, as
many as fit in the tile (make it taller for more). They can be changed in Builder and in On
Air mode: the value is stored in the project (it becomes unsaved) and used by the next
Execute or Update, and shown on the renderer as a [live edit](#control-live-edits). **Enter**
in a template's tile field sends Update at once when that template, or its group, is on
air; otherwise Enter only stores. Keys typed into a tile field belong to the field (Enter,
Space and Delete do not run the action).

## Builder and On Air modes {#control-modes}

The button at the right end of the toolbar switches the mode:

| Mode | Meaning |
|---|---|
| **Builder** | Everything can be made and changed: new actions, the Action editor, moving and resizing tiles, tabs, the block menu, double-clicks. A click on an action inside a group runs that action alone. |
| **On Air** (red button, *(On Air)* in the title) | Actions only run. The Action editor is hidden (it comes back as it was when leaving On Air), the New action button is gone, and New project, New action, Duplicate, Delete, the Tabs menu, the block menu, double-clicks, dragging and resizing are off. Only the values of [tile fields](#control-tile-fields) can change. A click or a key on an action inside a group runs its whole top-level group. |

![On Air mode](images/control-window-onair.png){width=100%}

The mode is kept when OBC Control closes. Opening and saving projects stays possible in On
Air mode. The web panel always works as On Air, whatever the window's mode.

## Program and Preview {#control-preview}

Every action goes to its channel, the Program channel unless its **Channel** field names
another. With a Preview channel:

* **Preview** (Ctrl+click, F9, the menus, the web panel) runs Execute on the Preview channel;
  the tile's **PVW** shows the result there. Program is not touched.
* [Live edits](#control-live-edits), **Refresh** of the Director, **Pick…** and **Read
  fields** use the Preview renderer (its first connected renderer), so that building
  actions never disturbs Program.

Without a Preview channel, Preview is not offered (*No Preview channel: set one in
Renderers & Channels*), and the editor's reads and live edits use the Program renderer: build
the project while nothing is on air, or set up a Preview channel.

**Clean Up All Channels…** (Actions menu, and the web panel) asks *Empty every layer of every
renderer of … and remove the unused scenes, images and other data from their memory?*;
**Yes** runs [Cleanup Renderer](#control-action-cleanup) on every channel: what is on air
goes off air at once.

## Playlists {#control-playlists}

The **Playlists** tab, next to **Actions**, holds lists of **pages** to be taken on air one
after the other, as the page list and playlists of Viz Trio do. A page is a template with its
own values: the same scene can be on many pages, each with another name or headline.
Plain templates and [Transition Logic templates](#control-tl-templates) can be mixed. A project
has any number of playlists; they are saved in the project.

![The Playlists tab: two Transition Logic layers and a plain lower third on air, the next page read on Preview](images/control-playlists.png){width=100%}

| Part | Meaning |
|---|---|
| **Playlist** | The playlist shown. **New playlist** adds one (it asks for the name), **Rename…** renames it, **Delete** deletes it with its pages after asking. |
| **Carousel: each page**, **Loop** | The [carousel](#control-playlist-carousel)'s time per page (for pages without their own **Duration**) and whether it starts again after the last page. |
| Operations | **Read**, **Take**, **Continue**, **Update**, **Take Out**, **Take Out All**, **Initialize** (below), **Carousel** with its state, and **Advance after Take**. |
| The page list | One row per page: the cursor (an arrow), **Page** (its number), **Description**, **Fields** (the page's field values in the template's order, separated by `|`), **Template** (the scene's name), **Layer** (a Transition Logic page: its layer and state; else the renderer layer), **Program** (*ON AIR*, *sending…*, *ERROR* with the answer as the tooltip), **Preview** (*PVW*) and **Duration** (the carousel's time for the page; grey = the playlist's). [Groups](#control-playlist-groups) are rows with their pages below them. A click on a column header sorts the list ([Sorting](#control-playlist-sorting)). On Air the page editor on the right is hidden and the list takes the whole width. |
| **New page**, **Duplicate**, **Delete**, **Group**, **Sort**, the arrows | **New page** adds an **Empty page** (choose its scene in the page editor) or a page with one of the **scenes already on this playlist**, each listed once (it copies the template settings, fields and values of the first page with that scene; its description is the scene's name) after the selected page (in its group), with the next free number (the largest number + 1, else 1000). **Duplicate** copies the page after it with the next number. **Delete** (also the Delete key) removes the selected pages, asking first when one is on air. **Group** puts the selected pages into a new group. **Sort** stores a sorted order or shows the stored order again. The arrows (also Ctrl+Up / Ctrl+Down, or a drag) move the page.  After a read, the page's **Description** is set to the ControlObject's own description (its *Description* parameter) when it has one. |
| The layers bar | The Transition Logic layers on air per channel: *layer: state (page)*. |
| The page editor | Right: the selected page (below). |

**The cursor** is the selected row: the operations act on it. A double-click on a row is
**Read**. Shift+click and Ctrl+click select several pages (for Delete, Cut, Copy and Group); the
cursor is the row clicked last. The right-click menu has the operations and every editing
command of this section.

| Operation | Key | What it does |
|---|---|---|
| **Read** | F9 | The page on the Preview channel (Preview of its template). Needs a Preview channel. |
| **Take** | F10 | The page on air on its channel (Execute). With **Advance after Take** (on by default) the cursor then moves to the next page, which is read on Preview, so that the next Take is ready. |
| **Continue** | F11 | Continue of the page: the next part of its animation (a Transition Logic page: its layer's Toggle `continue`; not while the object on that layer has *Filter Continues*, see [Transition Logic templates](#control-tl-templates)). |
| **Update** | Ctrl+U | Sends the page's values to the page on air, without animation. |
| **Take Out** | F12 | The page off air (a Transition Logic page: its layer animates to `O`). |
| **Take Out All** | Shift+F12 | Every page of the playlist that is on air goes off air; each Transition Logic layer once. It also stops the playlist's carousel. |
| **Initialize** | – | [Initialize Transition Logic](#control-action-tl-init) for every master the playlist's pages use, on Program and Preview. |
| Next / previous page | Down / Up | Moves the cursor (in the page list), in the order shown (sorted when the list is sorted; into a closed group, which opens). |
| **Carousel** | – | Starts or stops the [carousel](#control-playlist-carousel). |

Pages and actions share the renderers: a Transition Logic page and a Transition Logic
template of the Actions tab that go into the same layer follow each other, and the layer's
state is one per renderer. A page has its own states (its own *ON AIR* and *PVW*).

### Groups {#control-playlist-groups}

Pages can be put into **groups**, as in Viz Trio's page list: a group is a row with its pages
below it, which can be closed and opened with the arrow before it (the state is saved with
the project).

| Command | What it does |
|---|---|
| **New Group** (Ctrl+G, the **Group** button) | Asks for a name and puts the selected pages into a new group, where the first of them was. Without a selected page the group is empty; empty groups are shown at the end of the list. |
| **Move to Group** | Moves the selected pages into a group (at its end) or, with **No Group**, out of their group (right after it). A drag does the same: drop a page on a group row (into it, at its end), between the pages of a group, or between rows outside groups. A group row can be dragged too: the group moves with its pages. |
| **Rename Group…** | Renames the selected group. |
| **Delete Group** (Delete on a group row) | Removes the group; its pages stay in the list, where they were. |
| Ctrl+Up / Ctrl+Down | At the top or bottom of a group a page leaves the group; next to a group it goes into it. |

A group has one level (no groups in groups). Groups are not taken as a whole: Take, Read and the
other operations act on pages; a group row selected has no page operation. A group can run as a
[carousel](#control-playlist-carousel). New pages and pasted pages go into the group of the
selected page.

### Sorting {#control-playlist-sorting}

A click on the header of **Page**, **Description**, **Template**, **Layer** or **Duration** shows
the list sorted by that column; a second click sorts it the other way round, a third click shows
the stored order again. The arrow in the header shows the column. Page numbers sort by their
value (`999` before `1000`), texts without regard to case. Groups stay together: their pages are
sorted within the group, and a group takes its place by its first page.

Sorting only changes what is shown: the playlist keeps its order. While the list is sorted, the
cursor keys, **Advance after Take** and the carousel go down the list as it is shown; pages
cannot be dragged or moved with the arrows then. **Sort → Sort Playlist By** puts the pages into
the order of a column (ascending or descending) for good and shows the stored order again;
**Sort → Show Stored Order** is the third click. The sort column is saved with the playlist.

### Cut, copy and paste {#control-playlist-clipboard}

**Cut** (Ctrl+X), **Copy** (Ctrl+C) and **Paste** (Ctrl+V) work on the selected pages, or a
selected group with its pages, in the page list. Paste puts them after the selected page (in
its group), at the end of a selected group row, or at the end of the playlist; a pasted group
goes after the group it lands in. Pasted pages are new pages: they get new identities and the
next free numbers of the playlist they are pasted into, so pages can be copied within a
playlist and from one playlist to another (also of another project opened later in the same
session). Copy also works in On Air mode; Cut and Paste do not.

### The carousel {#control-playlist-carousel}

![The carousel of the group *Name straps* running, the list sorted by Description](images/control-playlist-carousel.png){width=100%}

The **carousel** takes the pages one after another without an operator, as Viz Trio's playlist
plays a carousel: **Carousel** takes the first page, waits the page's **Duration** (in the page
editor; empty = the playlist's **Carousel: each page**, 5 s for a new playlist), then takes the
next page, and so on in the order shown. With **Loop** it starts again with the first page after
the last one; without it, it ends after the last page's time. With a group row selected it
runs over that group's pages only. It starts at the cursor when the cursor is on one of its
pages, else at the first one.

While it runs, the button reads **Stop Carousel** and *CAROUSEL* next to it shows the page on
air and the seconds until the next take; the cursor follows the page taken. **Stop Carousel**
stops it and leaves the page on air; **Take Out All** stops it too and takes everything off
air. A take that fails stops the carousel, with the reason in the status bar. Pages that
cannot be taken (a template without Execute) are left out. Each take is the page's
**Take** (without Advance after Take): pages on another layer stay on air (a Transition Logic
page animates its layer from the previous page's state, so a carousel of pages on one layer
cycles through its states). The carousel's time and Loop are saved with the playlist; a
running carousel is not (it stops when another project is opened).

### The page editor {#control-page-editor}

| Field | Meaning |
|---|---|
| **Page** | The page's number: any text, unique numbers are easier to call up. |
| **Description** | What the page shows, for the list. |
| **Channel** | **Program (default)** or another channel of [Renderers & Channels](#control-renderers-channels). Read always uses the Preview channel. |
| **Duration** | How long the [carousel](#control-playlist-carousel) shows the page; **Playlist default** = the playlist's time. |
| Scene, ControlObject, **Read fields**, the rest | As for a [Template](#control-action-template) action; a Transition Logic page shows its line. |
| **Fields** | The page's values, with the editors of [the fields](#control-templates). Changes are stored at once; **Update** (Ctrl+U) sends them to the page on air. |

In On Air mode the pages run and their values can still be changed (Update sends them);
playlists and pages cannot be added, deleted, moved or renumbered, and the template part
cannot be changed.

### Playlist keys {#control-playlist-keys}

![Settings → Playlist Keys…](images/control-playlist-keys.png){width=35%}

**Settings → Playlist Keys…** sets one key per operation (click a field and press the key; the
cross clears it). Under **Page list** are the editing keys: **Cut** (Ctrl+X), **Copy** (Ctrl+C),
**Paste** (Ctrl+V), **New Group** (Ctrl+G), which work in the page list, and **Start / Stop
Carousel** (no key by default), which works on the whole tab. **Restore Defaults** puts back the
default keys. The keys work
while the Playlists tab is shown; Next and Previous page work in the page list, so that the
arrow keys of the page editor's fields stay theirs. The Actions tab keeps its own keys (Return,
Ctrl+U, F9 for the selected tile).

## Keyboard shortcuts {#control-shortcuts}

| Key | Meaning |
|---|---|
| An action's **Shortcut** | Execute of that action, anywhere in the window (a top-level action; in On Air mode a group's shortcut runs the group). One key, one action: a duplicate gets no shortcut. |
| Return, Enter | Execute of the selected action (canvas focused). |
| Ctrl+U | Update of the selected action. |
| F9 | Preview of the selected action. |
| Delete | Deletes the selected action (Builder mode). |
| Left, Right | The previous or next tile in reading order (rows, then columns; a group before its actions). |
| Up, Down | The nearest tile in a row above or below. |
| Home, End | The first, the last tile. |
| Esc | Cancels a drag or resize under way. |
| Ctrl+N, Ctrl+O, Ctrl+S, Ctrl+Shift+S, Ctrl+Q | New project, Open, Save, Save As, Quit. |
| Ctrl+D | Duplicate. |
| Enter in a tile field | Stores the value; Update when the template is on air. Ctrl+Enter in a field of several lines. |
| F1 | The manual at the section of the panel or dialog in focus. |
| F9, F10, F11, Ctrl+U, F12, Shift+F12, Up, Down | On the Playlists tab: Read, Take, Continue, Update, Take Out, Take Out All, previous and next page ([Playlists](#control-playlists); configurable). |
| Ctrl+X, Ctrl+C, Ctrl+V, Ctrl+G, Delete, Ctrl+Up, Ctrl+Down | In the page list: Cut, Copy, Paste, New Group, Delete, move the page ([Groups](#control-playlist-groups), [Cut, copy and paste](#control-playlist-clipboard); the first four configurable). |

Avoid action shortcuts that the window uses (Return, Ctrl+U, F9, F1, Ctrl+N …): the window's
key comes first.

## Remote access: REST API and web panel {#control-remote-access}

**Settings → Remote Access (REST API, Web Panel)…** sets up one small web server inside OBC
Control. It serves the **REST API** (for scripts, hardware panels such as Bitfocus Companion,
other programs) and the **web panel** (the project in a browser, for a tablet or a second
operator). Both are off by default. The server runs while OBC Control runs and either is
on; they always act on the project open in the window.

![Remote Access](images/control-remote-access.png){width=60%}

| Field | Meaning |
|---|---|
| **Port** | The port of both (default 9200). |
| **Listen on** | **This computer only (127.0.0.1)** (default) or **All network interfaces** (other computers and tablets can reach it). |
| **Enable the REST API** | Serves `/api/…` ([REST API reference](#control-rest-api)). Off: those addresses answer 404. |
| **Bearer token** | Empty: no token is needed. Set (type one, or **Generate** a random one): every REST call needs the header `Authorization: Bearer <token>`. The token is kept in the settings file as typed. |
| Example | A `curl` command for the current settings. |
| **Enable the web panel** | Serves the web panel at `/panel/` ([below](#control-web-panel)). |
| **Password protection** | The web panel asks for a password first. |
| **New password**, **Repeat** | The web panel's password. Only a salted hash of it is stored (PBKDF2-SHA256), never the password. With a password set, leave both empty to keep it. OK is disabled while the two differ or no password is set. |
| Address | Where the web panel is: `http://127.0.0.1:9200/panel/`, or this computer's address with all interfaces. |
| State | *Running on port …*, or why the server is not running (for example the port is used by another program). |

With all interfaces, anyone on the network who reaches the port can run actions: set a
token and a password, and keep the port to the studio network. The server speaks plain HTTP
(no encryption). Changing the port or the interfaces restarts the server; a new token or
password applies to the next request; a new password ends every web panel session.

### The web panel {#control-web-panel}

The web panel shows the project open in the window to any browser that reaches it (a
tablet, a phone, another computer): **Settings → Open Web Panel in Browser**, or the address
in the status bar. It works like the window in On Air mode: actions run, nothing of the
project can be changed but the values of tile fields.

![The web panel in a browser, the tile "Lower third" selected](images/control-web-panel.png){width=100%}

| Item | Meaning |
|---|---|
| Title bar | The project's name, **ON AIR** (the panel only runs actions), the connection (*live*, *reconnecting…*), the filter, **Clean Up All Channels** (asks first), **Log out** (with a password). |
| Tabs | The project's tabs. |
| Verb bar | The selected tile's name and **Execute**, **Continue**, **Update**, **Out**, **Preview** (the verbs it has). For an action inside a group: *runs its group …*. |
| Tiles | As in the window: states, PVW, shortcuts, tile fields. |

| Gesture or key | Meaning |
|---|---|
| Tap (click) on a tile | Execute; on an action inside a group, its whole group. Ctrl+click: Preview. |
| Tap on the name, long press, right-click | Selects the tile (for the verb bar). |
| Tile field | Changes the value in the window's project too (and on the renderer as a live edit); Enter sends Update while the template is on air. |
| Enter, F9, Ctrl+U, Esc | Execute, Preview, Update of the selected tile; Esc deselects. |
| An action's shortcut | Execute of that top-level action. |

Every change of the project in the window (and the window's mode) reaches the open panels
at once. With **Password protection** the panel shows a login page first; a login lasts 12
hours from the last use, and after five wrong passwords from one address (or twenty in
total) within a minute further attempts wait. Executions, field changes, cleanups and logins
from the panel are written to the [log](#control-log) as *Web*.

#### Playlists on the web panel {#control-web-playlists}

The title bar has two buttons, **Actions** and **Playlists**. **Playlists** shows the project's [playlists](#control-playlists) for taking
pages on air from the browser, as the Playlists tab of the window does; pages cannot be added,
deleted, moved or edited there.

![The web panel's Playlists view: two pages on air, the cursor on the next page, read on Preview](images/control-web-playlists.png){width=100%}

| Item | Meaning |
|---|---|
| Playlist | Chooses the playlist shown. |
| **Advance after Take: on / off** | Whether Take moves the cursor to the next page (set in the window). |
| **Read**, **Take**, **Continue**, **Update**, **Take Out** | On the cursor page; enabled as the page has them (Read needs a Preview channel). |
| **Take Out All**, **Initialize** | Every page of the playlist that is on air goes off air; the Transition Logic master scenes of the playlist are loaded with every layer at `O` (enabled with a Transition Logic page). |
| Page list | Cursor (arrow), **Page** (number), **Description**, **Template**, **Layer** (Transition Logic layer · state, else the renderer layer), **Program** (*ON AIR*, *sending…*, *ERROR* with the renderer's answer as tooltip), **Preview** (*PVW*). |

| Gesture or key | Meaning |
|---|---|
| Tap (click) on a row | Moves the cursor to that page (also in the window). |
| Double-click on a row | Read. |
| F9, F10, F11, Ctrl+U, F12, Shift+F12 | Read, Take, Continue, Update, Take Out, Take Out All (the window's default keys; some browsers keep F11 for full screen). |
| Up, Down | Previous, next page. |

The filter in the title bar filters the pages by number, description or template. States and
the cursor follow the window and other browsers: a page's state change at once, a cursor moved
in the window within two seconds. Operations and cursor moves from the panel are written to
the [log](#control-log) as *Web* with the playlist's name. Pages' field values are edited in
the window (or over REST), not on the panel.

## REST API reference {#control-rest-api}

The REST API answers on `http://<host>:<port>/api/…` (default `http://127.0.0.1:9200`) with
JSON (`application/json; charset=utf-8`). An action is named in the address by its `id` or by
its exact name, in URL encoding (`Lower%20third`); a name finds the first action of that name
in tab order (each tab's tiles in reading order, a group before its actions, at any depth).
Every call is written to the [log](#control-log) as *REST* with its result.

**Authentication.** Without a token, none. With a **Bearer token** every call needs
`Authorization: Bearer <token>`; otherwise the answer is 401 with
`WWW-Authenticate: Bearer realm="OBC Control"`.

**Errors** are JSON `{"ok": false, "error": "…"}` with these statuses:

| Status | Meaning |
|---|---|
| 400 | A wrong request: an unknown verb, a body that is not a JSON object, a field the action does not have, a value of the wrong kind, `send=` other than `update`. |
| 401 | The bearer token is missing or wrong. |
| 404 | No such address or action (`no action …`); every `/api/` address while the REST API is off (`not found (the REST API is off)`). |
| 405 | The method is not allowed on the address; the `Allow` header names the right one. |
| 409 | The action cannot do it: a verb it does not have (`Scene Loader has no Update`), Preview without a Preview channel, no value fields, no channel. |
| 413 | The body is larger than 1 MiB. |
| 502 | A renderer answered with an error, or the action could not be sent (`Studio 1: ERROR object not found`, `… is not connected`). |
| 503 | OBC Control cannot run actions now. |
| 504 | No answer from the renderers within 120 seconds; the action goes on. |

A verb answers once every renderer of the channel answered (after the action's delay).
Over REST an action runs alone, also an action inside a group in On Air mode. `HEAD` is
answered like `GET`.

### GET /api/status {#control-rest-status}

The program, its version, its mode, the renderers and the channels.

```
curl http://127.0.0.1:9200/api/status
```
```
{"program": "OBC Control", "version": "0.1.16", "mode": "builder",
 "renderers": [{"id": "93a38747-…", "name": "Studio 1", "host": "render-1", "port": 6100,
                "enabled": true, "state": "connected"}, …],
 "channels": [{"name": "Program", "role": "program", "renderers": ["93a38747-…"]},
              {"name": "Preview", "role": "preview", "renderers": ["d540642e-…"]}]}
```

| Key | Meaning |
|---|---|
| `mode` | `builder` or `onair`: the window's mode. |
| `renderers[].state` | `connected`, `connecting`, `unreachable` or `disabled`; `error` has the last error of a renderer that is not connected. |
| `channels[].role` | `program`, `preview` or empty; `renderers` are renderer ids. |

### GET /api/actions {#control-rest-actions}

Every action of the project, at any depth, in tab order.

```
curl http://127.0.0.1:9200/api/actions
```
```
[{"id": "b78852b0-…", "name": "Opener", "type": "sceneLoader", "tab": "Show", "group": null,
  "state": "onair", "previewState": "onair", "verbs": ["execute", "continue", "out", "preview"]}, …]
```

| Key | Meaning |
|---|---|
| `type` | The type word of the [project file](#control-project-file). |
| `tab`, `group` | The tab's name; the id of the group that holds it, or `null`. |
| `state`, `previewState` | `idle`, `sending`, `onair` or `error` on the action's channel and on the Preview channel (`null` without one). |
| `verbs` | The verbs the action has. |

### GET /api/actions/{id or name} {#control-rest-action}

One action as the [project file](#control-project-file) stores it, with `tab`, `group`,
`state`, `previewState`, `verbs` and, after a failure, `stateError`.

```
curl "http://127.0.0.1:9200/api/actions/Lower%20third"
```
```
{"id": "4e23420d-…", "name": "Lower third", "type": "template", "channel": "", "delay": 0,
 "data": {"scene": "/Shows/Studio/LowerThird", "layer": "FRONT_LAYER", "values": {"name": "Speaker One", …}, …},
 "layout": {"col": 3, "row": 0, "cols": 2, "rows": 2}, "tab": "Show", "group": null,
 "state": "onair", "previewState": "idle", "verbs": ["execute", "continue", "update", "out", "preview"]}
```

### POST /api/actions/{id or name}/{verb} {#control-rest-verb}

Runs a verb: `execute`, `continue`, `update`, `out` or `preview`. No body.

```
curl -X POST http://127.0.0.1:9200/api/actions/Opener/execute
```
```
{"ok": true, "error": ""}
```

Errors: 400 for an unknown verb, 404 for an unknown action, 409 for a verb the action does not
have or Preview without a Preview channel, 502 when a renderer answered with an error
(`{"ok": false, "error": "Studio 1: ERROR object not found"}`), 504 after 120 seconds.

### GET /api/actions/{id or name}/fields {#control-rest-fields}

The value fields of an action (a Template's fields; the value of a Text, Image, Alpha,
Omo, Camera or Transformation action) with their values.

```
curl "http://127.0.0.1:9200/api/actions/Lower%20third/fields"
```
```
{"id": "4e23420d-…", "name": "Lower third",
 "fields": [{"id": "name", "type": "text", "description": "Name", "label": "Name", "maxchar": 40,
             "value": "Speaker One", "onTile": true},
            {"id": "style", "type": "integer", "description": "Style", "label": "Style", "min": "0", "max": "2",
             "value": "1", "onTile": false}, …]}
```

| Key | Meaning |
|---|---|
| `id` | The field's id, used by PUT. For the other types: `text`, `image`, `alpha`, `value` (Omo), `camera`, `position`, `rotation`, `scaling`. |
| `type`, `min`, `max`, `maxchar` | The field's type and limits ([Templates and their fields](#control-templates)). |
| `description`, `label` | The scene's description; the label shown (renamed or the description). |
| `value` | The value as text (numbers as typed, triplets `x y z`). |
| `onTile` | Whether the tile shows the field. |

### PUT /api/actions/{id or name}/fields {#control-rest-put-fields}

Stores field values in the project, like a change on a tile (allowed in On Air mode too).
The body is a JSON object `{"field id": value}`; a value is a string, a number, a boolean (`1`
or `0`), `null` (empty) or an array of those (joined with blanks, for triplets). Nothing is
sent unless `?send=update` is given: then Update runs with the new values and the answer
waits for it.

```
curl -X PUT -d '{"name": "Speaker Two", "role": "Guest"}' \
    "http://127.0.0.1:9200/api/actions/Lower%20third/fields?send=update"
```
```
{"ok": true, "error": "", "values": {"name": "Speaker Two", "role": "Guest"}}
```

`values` are the stored values. Errors: 400 for a body that is not an object, an unknown
field (`Lower third has no field x`) or a value of the wrong kind; 409 for an action without
value fields, or `send=update` for an action without Update; 502 and 504 as for verbs (the
values are stored even then).

### POST /api/cleanup {#control-rest-cleanup}

**Clean Up All Channels**, without a question: every layer of every renderer of every channel
is emptied and their memory freed ([Cleanup Renderer](#control-action-cleanup)).

```
curl -X POST http://127.0.0.1:9200/api/cleanup
```
```
{"ok": true, "error": ""}
```

409 when there is no channel; 502 with the errors of the channels that failed.

### Playlists over REST {#control-rest-playlists}

A playlist is named by its `id` or name, a page by its `id` or number (the first page of that
number).

| Address | Meaning |
|---|---|
| `GET /api/playlists` | The playlists: `[{"id", "name", "pages": <count>, "cursor": <page id>}]`. |
| `GET /api/playlists/{playlist}` | `{"id", "name", "cursor", "advance", "pages": [...], "groups", "order", "sort", "carousel"}`; each page with `id`, `number`, `description`, `channel`, `group` (its group's id or empty), `duration` (0 = the playlist's), `template` (the scene), `tl` (`{"layer", "state"}` for a Transition Logic page) or `layer` (the renderer layer of a plain template, such as `MAIN_LAYER`), `state`, `previewState`, `verbs` (the operations it has now) and `stateError`. `pages` is the stored order, `order` the page ids as the list shows them (sorted when it is), `groups` `[{"id", "name", "collapsed", "pages": [ids]}]`, `sort` `{"column", "descending"}`, `carousel` as below. |
| `GET /api/playlists/{playlist}/carousel` | `{"duration", "loop", "running"}`; while it runs also `group`, `page` (on air), `next` and `remaining` (seconds); after it stopped by itself, `stopReason`. |
| `POST /api/playlists/{playlist}/carousel/start` | Starts the carousel; the optional body `{"group": "<id or name>", "page": "<id or number>"}` limits it to a group and names the first page. 404 for an unknown group or page, 409 when no page can be taken. Answers as GET. |
| `POST /api/playlists/{playlist}/carousel/stop` | Stops it (the page on air stays). |
| `POST /api/playlists/{playlist}/{operation}` | `read`, `take`, `continue`, `update`, `out` on the cursor page; `outall`, `initialize`; `next`, `previous` (the cursor only). The answer has the `cursor` after it: `{"ok": true, "error": "", "cursor": "…"}`. |
| `POST /api/playlists/{playlist}/pages/{page}/{operation}` | `read`, `take`, `continue`, `update`, `out` on that page (the cursor moves to it first, as a click on the row). |
| `PUT /api/playlists/{playlist}/cursor` | `{"page": "<id or number>"}` moves the cursor. |
| `GET /api/playlists/{playlist}/pages/{page}/fields` | The page's fields with their values, as for actions. |
| `PUT /api/playlists/{playlist}/pages/{page}/fields` | `{fieldId: value}` stores values; `?send=update` also sends Update. |

```
curl -X POST http://127.0.0.1:9200/api/playlists/Evening%20news/take
```
```
{"ok": true, "error": "", "cursor": "1c0f…"}
```

Statuses as above: 404 for an unknown playlist, page or operation; 409 when the page cannot do
it (no Preview channel for `read`, an empty playlist, `initialize` without a Transition Logic
page); 502 when a renderer answered an error or the take was refused (*… are not neighbours …*).

### The web panel's addresses {#control-web-api}

The web panel uses addresses of its own under `/panel/`, for its page only; scripts should use
the REST API. They need the session cookie of a login when the panel is password protected,
and the header `X-OBC-Panel: 1` on every POST and PUT. With the server on this computer only,
they answer only to the host names `127.0.0.1`, `localhost` and `[::1]`.

| Address | Meaning |
|---|---|
| `GET /panel/`, `GET /panel/login` | The page; the login page (with a password). `/` leads to `/panel/`. |
| `GET /panel/assets/…`, `GET /panel/icons/….svg` | The page's style, scripts and icons. |
| `POST /panel/api/login`, `POST /panel/api/logout` | `{"password": "…"}` → the session cookie (429 with `Retry-After` after too many wrong passwords); ends the session. |
| `GET /panel/api/project` | The tabs, tiles, tile fields and states. |
| `GET /panel/api/events` | Server-sent events: `project` (reload), `state` (a tile's or a page's state), `ping`. |
| `POST /panel/api/actions/{id}/{verb}` | A verb; an action inside a group runs its whole group. |
| `PUT /panel/api/actions/{id}/fields` | Values of the fields shown on the tile only; `?commit=1` is Enter. |
| `POST /panel/api/cleanup` | Clean Up All Channels. |
| `GET /panel/api/playlists`, `GET /panel/api/playlists/{playlist}` | As `GET /api/playlists…` ([Playlists over REST](#control-rest-playlists)). |
| `POST /panel/api/playlists/{playlist}/{operation}`, `POST /panel/api/playlists/{playlist}/pages/{page}/{operation}`, `PUT /panel/api/playlists/{playlist}/cursor` | As the REST API's; a page's `fields` are not offered. |

## Files and settings {#control-files}

OBC Control keeps its settings in the settings file of OBC Editor, group `control`
([where that file is](#editor-settings-files): `~/.config/Integra/OBC Editor.conf` on Linux),
and shares the editor's `assetServer` group for the database login.

| Key | Meaning |
|---|---|
| `engines`, `channels` | The renderers (id, name, host, port, enabled) and channels (name, role, renderers) of [Renderers & Channels](#control-renderers-channels). |
| `rest/enabled`, `rest/port`, `rest/allInterfaces`, `rest/token` | The REST API's settings ([Remote access](#control-remote-access)); the token as typed. |
| `web/enabled`, `web/passwordProtected`, `web/passwordHash` | The web panel's settings; the password's salted hash only. |
| `window/geometry`, `window/state`, `onAir` | The window, its docks, the mode. |
| `liveEdits` | **Show Edits on the Renderer**. |
| `reopenLast` | **Reopen Last Project at Start**. |
| `lastProject`, `lastDatabaseProject`, `lastDatabaseHost`, `lastDatabasePort`, `lastDatabaseName`, `lastDatabaseUser` | The project to reopen: a file, or a database project with its database and user (never a password). |
| `recentProjects` | **Open Recent**. |
| `playlistKeys/<operation>` | [Playlist keys](#control-playlist-keys) that differ from the defaults (`read`, `take`, `continue`, `update`, `out`, `outall`, `initialize`, `next`, `previous`, `cut`, `copy`, `paste`, `group`, `carousel`). |

| File | Meaning |
|---|---|
| `*.obcctl` | Project files ([The project file](#control-project-file)), wherever they are saved. |
| Database files of type *OBC Control Project* | Projects in OBC Database. |

OBC Control writes no log file: the [log](#control-log) is in the window. The web panel's
page is part of the program.

## Troubleshooting {#control-troubleshooting}

| Problem | What to do |
|---|---|
| A renderer's light stays red (*unreachable*) | The renderer is not running, the host or port is wrong (Renderers & Channels), or a firewall closes the command port (6100) between the computers. The tooltip has the error. |
| A tile shows **ERROR** | Its tooltip and the red rows of the Log have the renderer's answer: a scene or image path that does not exist, a container name that is not in the scene on that layer, a container without the Alpha or Omo function … |
| *channel … has no enabled renderer* | The action's channel has no renderer ticked, or all its renderers are disabled. |
| An action's **Channel** shows *(missing)* | The channel was removed or renamed in Renderers & Channels: choose another. |
| Preview is greyed out, *No Preview channel* | Give a channel the Preview role. |
| Edits do not show on the renderer | **Show edits on the renderer** is off, the action's scene is not on the layer of the Preview (or Program) renderer, or no renderer is connected; the editor's status line says which. |
| **Read fields**, **Pick…** or **Refresh** fail | No renderer of the Preview or Program channel is connected, the scene path is wrong, or the scene has no ControlObject (Template). |
| A template's values do not change on air | Enter in a tile field sends Update only while the template is on air; otherwise use Update (Ctrl+U) or Execute. A value the ControlObject refuses is an error in the Log. |
| A tile cannot be moved or resized | On Air mode, a filter is set, or the place is taken (the outline is red). |
| The REST indicator is red, *failed* | Another program uses the port: choose another in Remote Access. |
| The web panel does not open from a tablet | **Listen on** must be **All network interfaces**, the firewall must allow the port, and the address must be the computer's network address (the status bar shows it). |
| `curl` gets 404 *the REST API is off* | Enable the REST API in Remote Access (the web panel alone does not serve `/api/`). |
| `curl` gets 401 | Send `Authorization: Bearer <token>` with the token of Remote Access. |
| Open from Database lists nothing | No OBC Control project was saved to that database yet, or the user lacks the rights to the folder. |
| *… was changed in the database since you opened it* | Somebody saved the project elsewhere: **Save** over it, or **Cancel**, Save As a file, and compare. |
