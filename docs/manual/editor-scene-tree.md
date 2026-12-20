# OBC Editor: the scene tree {#editor-scene-tree}

The **Scene Tree** panel shows the containers of the open scene and is where they are
created, named, moved, grouped and given their properties. Every change is a command to
the renderer and is shown in the Scene Editor at once; [Undo](#editor-tree-clipboard)
takes it back.

![The Scene Tree with the demo scene simple_vs, every branch open](images/editor-tree-expanded.png){width=60%}

The panel has three parts: the bar at the top, the tree, and the bar at the bottom.

**Top bar**, from left to right:

| Element | What it does |
|---|---|
| Open scenes list | The scenes open in the editor; choosing one shows it ([Open scenes](#editor-tree-open-scenes)). |
| Open scenes menu (arrow) | **Close** *scene* and **Close Other Scenes**. |
| **+** / **−** | Expand / collapse the whole tree (Ctrl+O / Ctrl+I). |
| Run / stop scripts | **Compile and run all scripts** of the scene; **Stop all scripts**. |
| Group / Ungroup | Group the selected containers (Ctrl+G); ungroup them (Ctrl+Shift+G). |
| Merge / Split | Merge a group into one geometry (Ctrl+M); split it again (Ctrl+Shift+M). |
| New container | Click: a new container above the selection; drag: a new container where it is dropped. |
| Refresh | Reads the tree from the renderer again. |
| **»** | Shown when the panel is too narrow for all buttons: a menu with the buttons that do not fit. |
| Search (Ctrl+F) | Shows the [search bar](#editor-tree-search). |

**Bottom bar**: **Undo** (Ctrl+Z), **Redo** (Ctrl+Y), **Save scene** (Ctrl+S; a dot on the
icon means unsaved changes; disabled for a read-only scene), **Save scene as…**
(Ctrl+Shift+S), **Close scene** (Ctrl+W), **Show scene in Asset View** (opens the scene's
folder in the [Asset View](#editor-asset-view)) and, at the right, the **trash**: drop
containers, property icons or Asset View items on it to delete them.

## Containers {#editor-tree-containers}

Each row of the tree is one container. Its children are indented under it; the arrow at
the left opens or closes the branch (the open state is saved with the scene). A row shows,
from left to right:

| Part | Meaning |
|---|---|
| Colour strip | The container's colour label (set on the Container page, *Color Label*). |
| Eye | Visible or hidden. Click it to switch; Ctrl+H hides the selected containers, Ctrl+Shift+H shows them. A hidden container's row is grey, its children dimmed. |
| Lock | Locked or not. A locked container cannot be moved or changed in the Scene Editor. Click it to switch; Ctrl+L locks, Ctrl+Shift+L unlocks the selection. |
| Axes icon | The transformation. Click it for the Transformation page. |
| Property icons | One per property or plugin: the geometry, material, texture, text, functions, Alpha, Key, Expert and so on, with the renderer's own picture (for a material, its colour ball; for a geometry, its shape). A merged group shows the merged-geometry icon. |
| **+** | Opens the [Plug-in Overlay](#editor-tree-add-plugins) to add a property. |
| Name | The container's name. |

A click on a property icon selects the container and shows that property's page in the
**Container** panel. Three icons do more: the **script** icon also opens the script in the
[Script Editor](#editor-scripts), the **animation** icon (a gear, on animated containers)
shows the container's channels in the [Stage](#editor-stage), and the axes icon shows the
Transformation page.

A right click on a property icon opens its menu: **Delete** *property* removes it from the
container (as dropping the icon on the trash does).

![The menu of a property icon](images/editor-tree-property-menu.png){width=20%}

New containers are named *group*. **Ctrl+Insert** or the new-container button creates
one above the selected container (at the top of the scene when nothing is selected);
**Create Subcontainer** in the context menu creates one as the first child of the clicked
container; dragging the new-container button into the tree creates one where it is
dropped.

## Selecting, renaming and moving containers {#editor-tree-editing}

**Selecting.** A click on a row selects it; **Ctrl+click** adds or removes a row;
**Shift+click** selects the range from the last clicked row. **Ctrl+A** selects every
container. The first selected container is the *primary* one, whose properties the
Container panel shows. The selection changes when the mouse button is released, not when
it is pressed: a row can be dragged without changing what the property panels show (see
below). Clicking empty space keeps the selection. A right click never changes the
selection.

The arrow keys move the selection up and down the visible rows (Page Up / Page Down a
page, Home / End to the first and last row); Right and Left open and close the selected
branch; **Alt+Right** or **Alt++** opens the whole subtree, **Alt+Left** or **Alt+−**
closes it.

Containers selected in the Scene Editor (by clicking them in the picture) are selected
here too, and their branches open.

**Renaming.** Double-click the name, press **F2**, or choose **Rename Container** in the
context menu, then type the name and press **Enter**; **Escape** or clicking elsewhere
cancels. Names cannot contain `$ / \ @ * ? % " { }`; spaces are stored as `_`. With several
containers selected, a rename started from the context menu renames all of them: a `#` in
the name is replaced by a running number (`item#` gives `item1`, `item2` …).

**Moving and copying.** Drag a row (from its name or its icons' background) to move it; the
selected containers move together when the dragged row is one of them. Where it lands is
shown by a white line:

| Drop on … | Result |
|---|---|
| the upper half of a row | before that container, at its level |
| the lower half of a row | after that container, at its level |
| the space right of a row | as the first child of that container |
| the empty space below the last row | after the last container at the top level |

Hold **Ctrl** while dropping to copy instead of move (a copy can be dropped next to its
original); hold **Alt** to move while keeping the container where it is in the world (its
transformation is recalculated for the new parent). A container cannot be moved into its
own branch.

**Dragging onto a container field.** Some property pages have fields that take a
container — for example a script parameter or a plugin parameter that refers to another
container (*Drop a container from the Scene Tree*). Drag the container's row from the tree
onto the field. Because the selection only changes on release, the page with the field
stays shown while you drag.

**Deleting.** **Delete Container** in the context menu, **Ctrl+Delete**, or dropping the
rows on the trash deletes the selected containers with their children.

### The context menu {#editor-tree-context-menu}

A right click on a row opens its menu; a right click on empty space offers **Paste
CONTAINER** when there is something to paste.

![The context menu of a container with children](images/editor-tree-context-menu.png){width=45%}

| Entry | What it does |
|---|---|
| Rename Container '*name*' | Renames the clicked container (all selected ones when it is part of the selection). |
| Delete Container '*name*' | Deletes the selected containers (the clicked one when nothing is selected). |
| Create Subcontainer | A new container as the first child of the clicked one. |
| Merge Container '*name*' … | The four merge variants ([Grouping, merging and splitting](#editor-tree-group-merge)); enabled for a container with children. |
| Split Container '*name*', … to existing Director | Shown instead of the merge entries on a merged container. |
| Copy, Cut | Puts the selected containers on the clipboard. |
| Paste CONTAINER | Pastes the clipboard ([Copy, paste and duplicate](#editor-tree-clipboard)). Shown when the clipboard holds containers. |
| Duplicate (Ctrl+D) | A copy of each selected container right after it. |
| Add Script | Adds a script to the container and opens it in the Script Editor ([Scripts and subscenes](#editor-tree-scripts)). |
| Add Subscene | Makes the container a subscene host ([Scripts and subscenes](#editor-tree-scripts)). |

## Grouping, merging and splitting {#editor-tree-group-merge}

**Group** (Ctrl+G, or the group button) puts the selected containers into a new container
in place of the first one. **Ungroup** (Ctrl+Shift+G) replaces each selected container that
has children by its children; the container itself is removed.

**Merge** turns a container with children into one container whose geometry is all of its
children's geometry together, which is faster to draw and moves as one piece. The children
disappear from the tree; the container shows the merged-geometry icon. The variants in the
context menu decide what happens to the animation of the children:

| Entry | Animation of the children |
|---|---|
| Merge Container | kept in a new director |
| … to Sub Director | kept in a sub-director of the current director |
| … w/ Actions && Events | as *Merge Container*, with the action channels and events |
| … w/ Actions && Events to Sub Director | as *to Sub Director*, with the action channels and events |

**Split** restores the children of a merged container: **Split Container** puts their
animation into new directors, **Split Container … to existing Director** back into the
directors they came from. Ctrl+M and the merge button use the renderer's default merge mode,
Ctrl+Shift+M and the split button its default split mode; both are shown on the [User
Interface](#editor-config-user-interface) page of the Configuration.

## Adding properties and plugins {#editor-tree-add-plugins}

There are three ways to give a container a property or a plugin:

* drag it from the [Plugins](#editor-dock-plugins) panel onto the container's row — when
  the row is selected together with others, every selected container gets it; dropped on
  the empty space below the last row it creates a new container with it;
* click the **+** of the row (or press the keypad **+**) and choose it in the **Plug-in
  Overlay**;
* drag an asset from the [Asset View](#editor-asset-drag-drop) onto the row.

![The Plug-in Overlay, filtered by "rect"](images/editor-tree-overlay.png){width=60%}

The **Plug-in Overlay** lists everything that can be added to a container in this scene's
pipeline. Type in its search field to filter by name; the arrow keys move the highlight,
**Enter** or a click adds the highlighted entry to the selected containers and closes the
overlay; **Escape** or the close button closes it. **Favorites** are kept between sessions
(right-click an entry for **Add to Favorites** / **Remove from Favorites**); **Recently
Used** lists the last six entries added.

A container has one geometry: adding another replaces it. Adding a property a container
cannot have (for example a classic material to a container of a Modern scene) shows a
message in the status bar instead.

**Assets dropped from the Asset View:**

| Asset | On a row | On the empty space |
|---|---|---|
| Scene | opens the scene | opens the scene |
| Geometry | becomes the container's geometry | a new container for each geometry |
| Image | the container's texture (Legacy) or an image material (Modern) | a new container for each image, named after it |
| Material, material definition | the container's material | — (drop it on a container) |
| Font, font face | the container's font | a new container with a text in that font |

**Copying a property.** Drag a property icon from one row onto another container to copy
that property (a geometry, material, function …) to it. The axes icon copies the whole
transformation. The animation icon can only be dropped on the trash (deleting the
container's animation); its channels are not copied with a drag.

## Copy, paste and duplicate; undo and redo {#editor-tree-clipboard}

**Copy** (Ctrl+C) and **Cut** (Ctrl+X) put the selected containers on the editor's
clipboard; **Paste** (Ctrl+V) inserts them as the first children of the selected container,
or after the last top-level container when nothing is selected. A cut is pasted once (the
containers move); a copy can be pasted many times. The clipboard works between the open
scenes: copy in one scene, switch to another and paste — the containers are copied into
it, with their properties. **Duplicate** (Ctrl+D) puts a copy of each selected container
right after it and selects the copies. The same commands are in the **Edit** menu.

**Undo** (Ctrl+Z) and **Redo** (Ctrl+Y) work anywhere in the window and undo every kind of
change to the scene: tree edits, property changes, animation. The tooltips of the buttons
name the step. The **History** panel lists the steps of the scene, oldest first; click one
to go back (or forward) to it. Its context menu has **Copy Label** and **Clear History…**
(the steps cannot be undone afterwards). When another program is connected to the same
renderer, the panel says that the undo history is shared.

## Searching the tree {#editor-tree-search}

**Ctrl+F** or the search button opens the search bar over the tree. Type a name and press
**Enter**: the first container whose name matches is selected and its branch opened; the
bar shows how many containers match.

![Searching for "noname"](images/editor-tree-search.png){width=60%}

| Control | What it does |
|---|---|
| Match case | Upper and lower case must match. |
| Match the whole name | The name must equal the text, not just contain it. |
| Regular expression | The text is a regular expression. |
| Next, Previous, First, Last | Select the next, previous, first or last match (in tree order). |
| Select all hits | Selects every matching container. |

The search looks at container names only. Click the search button again to hide the bar.

## Open scenes and switching between them {#editor-tree-open-scenes}

OBC Editor keeps several scenes open at the same time. The list at the left of the top
bar shows them; choose one to show it in the Scene Tree, the property panels and the
Scene Editor — it is not loaded again, and unsaved changes of the others are kept. The
arrow next to the list has **Close** *scene* and **Close Other Scenes**; for scenes with
unsaved changes the editor asks whether to save them first. **Close scene** (Ctrl+W, or
the button in the bottom bar) closes the scene shown.

The list marks a scene with unsaved changes with `*`. A scene that another user has
locked or checked out can be opened **read-only** (the editor asks): it is marked
*(read-only)*, can be edited, but can only be saved under another name (**Save As**). A
scene marked *(shared)* is open in another program connected to the same renderer.

The **Scene Overview** panel lists the scene shown and the subscenes in it.
Double-click a subscene host to select its container in the Scene Tree; **Go back to Main
Scene** returns to the scene you were editing.

## Scripts and subscenes in the tree {#editor-tree-scripts}

**Scripts.** **Add Script** in a container's context menu adds a script property to the
container (a script icon on its row) and opens it in the [Script Editor](#editor-scripts).
Clicking the script icon later opens it again and shows the script's parameters in the
Container panel. The top bar's **Compile and run all scripts** compiles every script of the
scene and starts them; **Stop all scripts** stops them. A script can create containers
and fields of its own: fields that take a container are filled by dragging a row onto them
([above](#editor-tree-editing)).

**Subscenes.** **Add Subscene** makes the container a subscene host and opens the
**Subscene** page in the Container panel. Drop a scene from the Asset View on the page's
drop area to show that scene inside this one. The page has:

| Control | What it does |
|---|---|
| Drop area | The scene shown. Its menu: **Clear** (no scene), **Show in Asset View**, **Open Scene** (opens the subscene as a normal scene for editing; re-establish it afterwards). |
| Group / Ungroup | **Ungroup** shows the subscene's containers in the Scene Tree so that they can be edited (they are locked); **Group** folds them back into the host. |
| Save to Database | Writes the edited subscene back to its scene in the database (asks first). With **Unlock containers before saving** the locks set by Ungroup are not saved. |
| Re-establish | Throws the changes away and loads the subscene from the database again (asks first). |
| Requested Format, Active Format | The video format the subscene asks for (set it before assigning a scene) and the one it has. |
| Subscene containers | The containers of the subscene (read-only; ungroup to edit them). |

## Keyboard shortcuts {#editor-tree-shortcuts}

These keys work while the Scene Tree has the keyboard focus (click into it first);
Ctrl+Z, Ctrl+Y, Ctrl+S and Ctrl+Shift+S work anywhere in the window.

| Key | Action |
|---|---|
| Up, Down, Page Up, Page Down, Home, End | Move the selection |
| Right, Left | Open / close the selected branch |
| Alt+Right, Alt++ / Alt+Left, Alt+− | Open / close the whole subtree of the selection |
| Ctrl+O / Ctrl+I | Expand / collapse the whole tree |
| Ctrl+A | Select all containers |
| F2 | Rename the selected container |
| Ctrl+Insert | New container above the selection |
| Ctrl+Delete | Delete the selected containers |
| Ctrl+C, Ctrl+X, Ctrl+V | Copy, cut, paste |
| Ctrl+D | Duplicate |
| Ctrl+G / Ctrl+Shift+G | Group / ungroup |
| Ctrl+M / Ctrl+Shift+M | Merge / split (default modes) |
| Ctrl+H / Ctrl+Shift+H | Hide / show the selected containers |
| Ctrl+L / Ctrl+Shift+L | Lock / unlock the selected containers |
| Keypad + | Plug-in Overlay for the selection |
| Ctrl+F | Search |
| Ctrl+Z / Ctrl+Y | Undo / redo |
| Ctrl+S / Ctrl+Shift+S | Save / save as |

While dragging: **Ctrl** copies, **Alt** moves keeping the world position.
