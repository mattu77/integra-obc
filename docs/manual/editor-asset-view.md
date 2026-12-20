# OBC Editor: the database browser {#editor-asset-view}

The Asset View shows the folders and files of the database (OBC Database or another
compatible asset server): scenes, images, geometries, materials, fonts and the other
assets that scenes use. Scenes are opened and saved here, files from the computer are
imported here, and assets are dragged from here into the scene.

![The Asset View with the demo folder, a scene selected and the properties shown](images/editor-asset-view.png){width=100%}

| Part | What it does |
|---|---|
| **Server** (left, top) | The folder tree of the database. The two buttons in its header are **Recently used folders** and **Bookmarks** ([below](#editor-asset-folders)). |
| **Saved searches** (left, bottom) | Searches kept with **Save current search** ([Searching](#editor-asset-search)). |
| Type tabs | Filter the files by type: **S** Scenes, **G** Geometries, **M** Materials (Classic), **MA** Materials Advanced, **MD** Material Definitions, **I** Images, **F** Fontstyles (Classic), **FF** Font faces, **FL** Font files, **A** Audio, **SB** Substances, **SH** Shaders, **TR** Texture Renderers, **FC** File Collections. Click a tab to show only that type, click it again to show all; Ctrl+click combines several tabs. Tabs of types the server does not know are greyed out. |
| Sort | **Name**, **Modification Date**, **Creation Date** or **Size**, **Ascending** or **Descending**. |
| Properties | **Show properties** (Ctrl+P): the panel on the right with a preview and the selected file's **Name**, **Type**, **Path**, **Owner**, **Size**, **Created**, **Modified**, **Locked by**, **Checked out by**, **Links** (the number of folders it is in) and **UUID**, with a **Copy UUID** button. With several files selected the panel is empty. |
| Search field | **Type string or drop reference…** — see [Searching](#editor-asset-search). |
| Files (middle) | The files of the selected folder as tiles: a thumbnail or the type's icon, the type letter at the bottom right, and at the bottom left a lock (the file is locked, for example a scene open in another editor), a checked-out mark and a link mark (the file is in more than one folder). The tooltip shows the name, type, UUID, modification date and who locked or checked out the file. |
| Footer | **Icon view / list view** (Ctrl+Shift+1 / Ctrl+Shift+2; the list shows the type and date beside each name), the icon size slider (also Ctrl + mouse wheel, Ctrl++ and Ctrl+-), **Filter…** (shows only the files whose name contains the text) and the number of files and of selected files. |

The panel remembers the last folder, the icon size and the view between sessions.

## Logging in {#editor-login}

The editor logs in to the asset server when it starts. Without a stored password (or when
the server cannot be reached) the Asset View shows **Not connected to the asset server.**
with a **Log in…** button, which opens the login window. The asset server menu of the
top bar has the same entry; once logged in it shows **Logged in as** the user and the
server, and offers **Log Off** and **Forget Saved Password**.

![The login window](images/editor-login.png){width=50%}

| Field | Meaning |
|---|---|
| **Server:** | The computer that runs the asset server and the port of its naming service (19396 for OBC Database; see [ports](#installation-ports)). |
| **Server name:** | The name the asset server is registered under. |
| **User:** | The user name. The list offers the users the server knows; a name can also be typed. |
| **Password:** | The user's password. |
| **Remember password (stored obfuscated, not encrypted)** | Keeps the password in the editor's settings so that the next start logs in by itself. Anyone who can read your settings files can recover it. |

**Log In** connects; while it does, the window shows **Connecting…**, and a failure shows
the reason under the fields. **Work Offline** closes the window without a connection:
scenes cannot be opened or saved until you log in. The status bar shows the state of
the connection (**Asset server: offline**, **logging in…** or the user and server).

## Folders, files and bookmarks {#editor-asset-folders}

Click a folder to show its files. **F2** renames the selected folder. The folder tree's
context menu:

![The context menu of a folder](images/editor-asset-view-folder-menu.png){width=25%}

| Entry | What it does |
|---|---|
| **Create Subfolder…** | Asks for a name and creates a folder inside this one. |
| **Rename** (F2) | Renames the folder. |
| **Delete…** | Deletes the folder after asking. Only empty folders can be deleted. |
| **Add to Bookmarks** | Adds the folder to the bookmarks. |
| **Copy Path**, **Copy UUID** | Copies the folder's path or its UUID to the clipboard. |
| **Refresh** | Reads the folder tree from the server again. |

Right-clicking the empty space of the tree offers **Create Root Folder…** and **Refresh**.

**Recently used folders** lists the last 20 folders you opened (**Clear history** empties
the list). **Bookmarks** has **Bookmark current folder** and one submenu per bookmark with
**Go to** and **Remove bookmark**. History and bookmarks are kept on your computer.

**Files.** Click a file to select it; Ctrl+click and Shift+click select more. Double-click
a scene (or press Enter) to open it. Double-clicking a geometry, image or font adds it to
the scene as if it were dropped on the empty space of the Scene Tree (a new container);
for a material or another file that needs a container the status bar says to drop it on
one. The context menu of the files:

![The context menu of a scene](images/editor-asset-view-file-menu.png){width=30%}

| Entry | Key | What it does |
|---|---|---|
| **Open Scene** | Enter | Opens the scene (one scene selected). |
| **Open in OBC Control…** | | For an [OBC Control](#control) project: opens it in OBC Control. |
| **Export…** | Ctrl+E | Writes the selected images, geometries or scenes to files ([Exporting](#editor-asset-export)). |
| **Rename** | F2 | Renames the file (one file, not checked out). |
| **Duplicate** | | Asks for a name (the proposal ends in `_copy`) and copies the file into the same folder. |
| **Delete…** | Del | Removes the selected files from this folder after asking. Only the link in this folder is removed; a file that is in other folders stays there. |
| **Check Out**, **Check In** | Ctrl+O, Ctrl+I | See [Check out and check in](#editor-asset-checkout). |
| **Copy UUID**, **Copy Path** | Ctrl+U, Ctrl+Shift+U | Copies the UUIDs or the paths of the selected files, one per line. |
| **Properties** | Ctrl+P | Shows the properties panel. |
| **Add to Archive** | | Adds the selected files to the archive being built ([Archives](#editor-archive)). |
| **Create New Scene…** | | Asks for a name (`NewScene`), creates an empty scene in this folder and opens it. |
| **New Folder…** | | Asks for a name (`NewFolder`) and creates a folder inside the current one. |
| **Refresh** | F5 | Reads the folder again. |

The file list follows changes that other users make on the server (new, renamed,
deleted, locked files) without a refresh.

## Searching {#editor-asset-search}

Type into the search field and press Enter (Ctrl+F moves the cursor to the field). The
whole database is searched; the files found replace the folder's files, and a bar above
them shows **Freetext:** with the text and the number of results. The back arrow at the
end of the bar (**Back to the folder view**) returns to the folder. Dropping a file from the files onto the search field
searches for its name. The type tabs, the sort and the **Filter…** field also work on the
results.

The gear button next to the field has **Save current search** (adds it to **Saved
searches** on the left; click a saved search to run it again, right-click it for **Remove
saved search**) and **Clear saved searches**. The button after the gear, **Show last search
results**, shows the results of the last search again without searching.

## Opening scenes {#editor-open-scene}

Double-click a scene in the Asset View, drag it onto the Scene Tree or the Scene Editor,
or choose **File ▸ Open Scene…** (Ctrl+Shift+O). The **Open Scene** window shows the
folders on the left and the scenes of the selected folder on the right; double-click a
scene or select it and press **Open**. **File ▸ Recent Scenes** lists the last scenes.

![The Open Scene window](images/editor-open-scene.png){width=55%}

When the current scene has unsaved changes, the editor asks first (**Unsaved Scene**:
*Scene … has changed and is not saved.*):

| Button | What it does |
|---|---|
| **Save** | Saves the scene, then continues (a scene that was never saved asks for a name first). |
| **Ignore** | Keeps the changed scene open in the background (it stays in the list of [open scenes](#editor-tree-open-scenes)) and continues. Offered when another scene replaces the current one. |
| **Discard** | Throws the changes away and continues. |
| **Save All**, **Discard All** | With several changed scenes (for example when quitting): the same for all of them. |
| **Cancel** | Stops; nothing is opened or closed. |

**Locked scenes.** A scene that another user has open or has checked out is locked. The
editor says **Scene is locked** (*The scene is locked by …* or *checked out by …*) and
offers **Open Read-Only**: the scene opens, but it cannot be saved under its name (use
**Save As…**).

## Saving scenes {#editor-save-scene}

**File ▸ Save** (Ctrl+S) writes the scene back to its place in the database. **File ▸ Save
As…** (Ctrl+Shift+S) — and **Save** for a scene that was never saved — opens **Save Scene
As**:

![The Save Scene As window](images/editor-save-scene.png){width=30%}

Choose the folder under **Folder on the asset server:**, type the **Scene name:** and
press **Save**. The line above the name shows the full path. Scenes cannot be stored in
the root of the database (**Select a folder (scenes cannot be stored in the root).**).
When a scene of that name exists, the window asks **… already exists. Overwrite it?**.

If the scene in the database was last written by another program that cannot read
everything OBC writes, saving warns first (**Saving overwrites …** with the reason, then
**Save anyway?**). A scene that is open in another editor at the same time is saved as a
copy: the editor asks *This scene is also open in another client. Save a copy and continue
editing the copy?*. **File ▸ Revert to Saved…** throws all changes away and loads the
saved scene again (it asks first).

## Drag and drop {#editor-asset-drag-drop}

**From the Asset View into the scene.**

| Dropped on | What happens |
|---|---|
| Scene Tree or Scene Editor, a scene | The scene is opened. |
| Scene Tree, a geometry, image, material, material definition or font | Assigned to the container it is dropped on, or (geometries, images and fonts) a new container is made — see [the table in the Scene Tree chapter](#editor-tree-add-plugins). |
| Scene Editor, a geometry, image or font | A new container is made, as for a drop on the empty space of the Scene Tree. |
| A property field | An image or font slot, a material or texture field of the [property editors](#editor-props-common) takes the dropped asset. |
| The GFX channel of the Plugins panel, the Subscene page | The scene becomes the GFX channel's or the subscene's scene. |

A material or material definition dropped on the Scene Editor view is not assigned: drop
it on a container's row of the Scene Tree or on a property. Files the scene cannot use
(for example audio) are refused with a message in the status bar.

**Inside the Asset View.** Dragging files onto a folder of the tree copies them into that
folder; with **Shift** held they are moved. (Creating a second link to the same file is
not available.)

**From the Scene Tree.** Drag a container's material, material definition or geometry
icon onto a folder (or onto the files of the open folder) to store it as an asset; see
[materials](#editor-assets-materials) and [geometries](#editor-assets-geometries).

**From the computer.** Files dragged from the file manager onto a folder or the files are
imported into that folder: images, OBJ geometry, FBX scenes, fonts and `.via` archives
(an archive opens in the [Archive](#editor-archive) window). For images the editor asks
the compression once per file type (**Compression for .png files**), for FBX files the FBX
options (below).

## Importing files {#editor-import}

**File ▸ Import…** (F8, or **Import** in the top bar) opens the **Import** window. Files
are imported into the folder that is open in the Asset View.

![The Import window with an image in the sample folder](images/editor-import.png){width=100%}

| Part | What it does |
|---|---|
| **Type** | What is listed: **Fonts**, **Images**, **Geometries**, **Scenes** or **Archives** (Ctrl+1 … Ctrl+5). |
| Path, refresh | The folder shown; type a path and press Enter, or refresh the list. The list beside it offers the [path aliases](#editor-config-path-aliases). |
| Folder tree | The folders of the computer. |
| File list | The files of the chosen type in that folder: **Objectname** (the name the asset gets — click to change it), **Filename** and **Date**. Select the files to import. |
| **Destination** | The database folder the files go to (the Asset View's current folder). |
| **Compression** | For images: **Select Automatically**, **None**, **DXT1** or **DXT5**. |
| **OBJ: import the textures of the MTL file** | For OBJ files: also imports the images the material file names (shown when the Renderer can do it). |
| **Import**, **Close** | Imports the selected files; while it runs the window shows **Importing … of …** and **Close** becomes **Cancel**. |

Supported files: images (PNG, JPEG, TIFF, BMP, TGA and the other formats the system can
read), geometries (`.obj`), scenes (`.fbx`), fonts (`.ttf`, `.otf`, `.ttc`, `.pfb`) and
archives (`.via`; double-click one to view and import it). Audio files and substances
cannot be imported.

**Name conflicts.** When the folder already has a file of that name, the editor asks
**File already exists**: **Replace**, **Rename** (asks for the new name), **Replace All**,
**Cancel** (skips this file) or **Cancel All**.

**FBX scenes.** For every FBX file the editor asks how to import it:

![The FBX import options](images/editor-import-fbx.png){width=40%}

| Option | Meaning |
|---|---|
| **Renderer** | Makes a **Modern** or a **Legacy** scene. |
| **Import textures** | Imports the images the FBX file uses. |
| **Import vertex skinning** | Imports skinned meshes with their skeleton. Off: skeleton nodes and everything below them are not created. |
| **Convert the file's axis system (Z-up files)** | Turns Z-up files to OBC's Y-up axes. |
| **Convert the file's units** | Scales the file's units to OBC's. |
| **Import vertex colours** | Keeps the vertex colours of the meshes. |
| **Import visibility animation** | Imports animated visibility. |
| **Import all animation takes (one director each)** | Each animation take of the file becomes its own director. |

The **Options** group is shown only when the connected Renderer supports these options.

## Archives {#editor-archive}

An archive (`.via` file) holds scenes with everything they use — images, geometries,
fonts, materials — and their folders, to move them to another database. **File ▸
Archive…** (F9, or **Archive** in the top bar) opens the **Archive** window to build one;
**File ▸ Import Archive…** opens it to import one.

![Building an archive with one scene](images/editor-archive.png){width=65%}

The first list chooses the mode: **Build an archive (export)** or **Import an archive**.
Switching while an archive is being built asks **Discard the archive being built?**.

| Control | What it does |
|---|---|
| View | **Entry Point View** (Ctrl+E): the items that were added and what each uses, as a tree. **Folder View** (Ctrl+O): everything by folder. |
| Filter | **All**, **Scenes**, **Geometries**, **Materials**, **Images**, **Fonts** (Ctrl+1 … Ctrl+6). |
| **Clear** | Empties the archive being built. |
| List | **Item**, **Type** and **Path** of everything in the archive. |

**Building.** Drag scenes, images, geometry, fonts or materials from the Asset View into
the window, or use **Add to Archive** in the Asset View's menu. **Save** asks for the file name (and **… exists. Overwrite it?**), writes
the archive and starts a new, empty one (**Saved …. The archive is empty again.**). Asset
types that cannot be archived are named in a message.

**Importing.** Choose the `.via` file with **Open…** (or drop it on the window, or double-
click it in the Import window). The list shows its contents. **Import Archive** imports
everything, **Import Selected Items** only the selected items. Items
go back to the folders stored in the archive; importing into another folder is not
available. Before anything is written, the **Import Archive** window lists each item with
its **Destination** and **Status**: **new**, **exists — skip**, **exists — replace** or
**unknown — skip**. Change an item's status in its list, or use **Replace all** or **Skip all
existing**; **Import** imports, **Cancel** stops.

The [OBC Database web pages](#database-import-export) can import and export archives too.

## Exporting {#editor-asset-export}

Select files in the Asset View and choose **Export…** (Ctrl+E):

* **Images**: choose a folder (**Select Export Directory**), then the **Image format:**
  (tiff, tif, bmp, sgi, jpg, psd, tga, xpm, hdr or png). When a file of that name exists
  in the folder, the editor asks: **Replace**, **Skip Existing** or **Cancel**.
* **Geometries** are written as OBJ files and **scenes** as FBX files, through the
  connected OBC Renderer. For scenes, **Export … scene(s) to FBX** asks:

![The FBX export options](images/editor-asset-export-fbx.png){width=30%}

| Option | Meaning |
|---|---|
| **Export textures** | Writes the images the scene uses next to the FBX file. |
| **Embed the textures in the FBX file** | Puts the images into the FBX file itself. |
| **Export animation** | Writes the animations. |
| **Export vertex skinning** | Writes skinned meshes with their skeleton. |
| **Write an ASCII file** | A text FBX file instead of a binary one. |

**Export…** is offered only for files that can be exported, and only while a Renderer is
connected.

## Check out and check in {#editor-asset-checkout}

**Check Out** (Ctrl+O) marks the selected files as being worked on by you: other users
see who has them in **Checked out by**, and a checked-out scene opens for them only
read-only ([Locked scenes](#editor-open-scene)). A checked-out file cannot be renamed.
**Check In** (Ctrl+I) gives them free again. The tile of a checked-out file shows the
checked-out mark.
