# OBC Editor: stage and animation {#editor-stage}

Animation in a scene is kept on its stage: directors, the containers they animate
(actors), one channel per animated property and the key frames of each channel
([Concepts](#concepts-animation)). This chapter explains the **Stage** panel, the
**playback bar** under the Scene Editor and the **key buttons** of the property panels.

## The stage {#editor-stage-overview}

![The Stage panel: the camera's Pan channel selected, its key at 10 s in the editor on the right](images/editor-stage-keys.png){width=100%}

The Stage panel has three columns:

1. **The stage tree** (left): directors, under each its actors (containers, cameras,
   lights, the scene), their sub-objects (Alpha, a geometry plugin, a material …) and
   their channels. Each row of the tree is one row of the time line next to it.
2. **The time line** (middle): at the top the **dopesheet** with the key frames of each
   row, below it the **ruler** and the **spline editor** with the value curves of the
   selected channel; a bar above and a bar below.
3. **The object editor** (right): the properties of the last clicked director, actor,
   channel, key frame or event. **i** in the bottom bar (Ctrl+1) shows or hides it.

The splitters between the parts can be dragged; the editor remembers their positions.

**Stage tree bar:** **Expand all**, **Collapse all**, **Add Director** (at the top level, or
under the selected director) and **Add Action Channel** (to the active director).

In the tree, the arrow of a row opens or closes it; **Alt+click** on the arrow opens or
closes the whole branch. The *active* director is shown in bold: it is the one that key
frames are added to and whose time the playback bar shows; clicking a row or a key of a
director makes it active. A director that runs for ever (an infinite loop in one of its
channels) has `∞` after its name. A channel without keys is greyed; deleted channels are
hidden unless **Show Empty Channels** is on (see below). A split position, rotation or
scaling channel has one sub-row per axis (*X*, *Y*, *Z*).

**Top bar of the time line:**

| Element | What it does |
|---|---|
| Add Key Frame | A key at the marker in each selected channel row. |
| Delete key frames | Deletes the selected key frames. |
| Add Stop | A stop point at the marker in the active director. |
| Delete stops / tags | Deletes the selected events. |
| Linear L+R, Smooth L Linear R, Linear L Smooth R, Smooth L+R, Tangential | The interpolation of the selected key frames ([Key frames](#editor-stage-keyframes)). |
| Search keys… | Type a key frame name and press Enter: selects the next key whose name contains it. |
| Stage settings (gear) | **Show Empty Channels**; **Show Key Buttons in the Property Editors** ([Key buttons](#editor-stage-key-buttons)). |

**Bottom bar of the time line:**

| Element | What it does |
|---|---|
| Seconds / Frames / Fields | The unit of the ruler, the time fields and the playback bar (Ctrl+8 / Ctrl+9 / Ctrl+0). |
| Zoom to standard | One second = 200 pixels, around the marker. |
| Zoom to whole spline (Shift+Q) | Shows the keys of the selected channel, time and value. |
| 1, 2, 3 | Which curve of the channel the spline editor edits (X, Y, Z of a position; R, G, B of a colour …). |
| Show Info (Ctrl+I) | The channel name and values in the spline editor. |
| Show Grid | Grid lines in the dopesheet. |
| Snap to Grid (Ctrl+G) | Dragged keys and new stop points snap to the grid; off, they snap to whole fields. |
| grid … f | The grid width in fields. |
| i | Shows or hides the object editor (Ctrl+1). |

**Ctrl+2** shows only the dopesheet, **Ctrl+3** only the spline editor, **Ctrl+4** both.

### Moving in time {#editor-stage-time}

The **marker** — a thin red line, one per director at that director's own time — shows
where the time of each director is; the triangle on the ruler shows the time of the
directors the playback bar acts on. To move it:

* click or drag on the ruler, or on empty space of the dopesheet (scrubbing: the picture
  follows while you drag);
* type a time in the playback bar's time field, or drag the field;
* use the keys below, with the mouse over the Stage panel.

The mouse wheel over the ruler or the dopesheet zooms the time around the pointer;
**Shift+wheel** scrolls the rows; dragging with the middle button pans.

| Key | Action |
|---|---|
| Left, Right | 5 fields back / forward |
| Ctrl+Left, Ctrl+Right | 1 field back / forward |
| Alt+Left, Alt+Right | 1 second back / forward |
| Ctrl+Home, Ctrl+End | The playback bar's directors to their start / end |
| Home, End | Scroll the view to the start / end |
| M | Centre the view on the marker |
| Z or Y, X | Zoom in, zoom out around the marker |
| Enter, Shift+Enter | Play forward, play reverse |
| Space | Stop, or continue when stopped |

## Directors {#editor-stage-directors}

**Add Director** in the stage tree bar or in the menu of the empty tree area creates a
director; the first director of a scene is called *Default*, the next ones *Director*,
*Director1* and so on. With a director selected, the button creates a sub-director under
it. Double-click a director (or press **F2**) to rename it; names are unique in a scene
and spaces become `_`.

![The menu of a director row](images/editor-stage-director-menu.png){width=25%}

The menu of a director row:

| Entry | What it does |
|---|---|
| Rename (F2) | Renames the director. |
| Delete "*name*" (Del) | Deletes the director (asks first when it has channels). |
| Copy Director | A copy of the director with its channels and keys, named *name*\_copy, after it. |
| Add Sub-Director | A director inside this one. |
| Add Action Channel | An action channel in this director ([Stop points and actions](#editor-stage-stop-points)). |
| Move | **Under** *director* (as its sub-director) or **After** *director* (at its level). |
| Scene ▸ currentCamera | A channel that switches the scene's camera. |
| Live, Clip, Gfx | Channels of the live inputs, clip players and GFX channels (*Live1* … *Live32* and so on): position, size, crop, centre, alpha, audio volume, priority; for a clip player also the clip itself. |
| Add Stop at Marker, Add Tag at Marker | An event at the marker. |
| Properties | Shows the object editor. |

The **director editor** (click a director row):

| Field | Meaning |
|---|---|
| Name | The director's name. |
| Offset | When the director starts, in seconds, relative to its parent (the top level: the stage's time 0). Dragging the director's bar in the dopesheet changes it too. |
| Length | The time of its last key frame or event (read-only). |
| Timeline | The director's current time; type a time to go there. |
| Direction | **Normal** or **Reverse**: the direction **Start** runs. |
| Auto Start | The director starts by itself when the scene is loaded. |
| Use System Time | The director's time follows the computer's clock (for clocks). |
| Playback | Go to start, Start, Stop and Continue for this director alone. |

In the dopesheet each director has a bar over its length. Click it to select the director;
**Ctrl+click** selects several; drag a bar to change the offset of the selected directors
(their keys and events move with them).

## Channels and key frames {#editor-stage-keyframes}

### Creating channels and keys {#editor-stage-channels}

The usual way to animate is from the property panels: move the marker to a time, change
a value and click its [key button](#editor-stage-key-buttons), or select a container and
click **Create Keyframe** in the [playback bar](#editor-stage-playback). The channel is
created in the active director when it does not exist yet.

In the Stage itself, the menu of an actor row adds a channel for a property of that
container: **Transformation** ▸ Position, Rotation, Scaling; **Container** ▸ Active (the
visibility), Material; **Alpha**; **Expert** ▸ Line Width; **Light** ▸ Color, Intensity,
Radius, Inner / Outer Cone Angle; **MaterialDefinition** ▸ Base, Ambient, Diffuse, Specular
and Emissive Color, Emissive Intensity, Shininess, Reflectivity, Rotation Angle; for a
camera **Camera** ▸ Position, Pan, Tilt, Twist, Zoom. Only the sub-menus of the properties
the container has are offered; channels that exist already are greyed. **Delete Actor**
removes the actor with all its channels.

The menu of a channel row: **Rename** (action channels only), **Delete Channel** (deletes
its keys; the empty channel is hidden), **Add Key at Marker** (action channels) and **Select
All Keys**. To add keys to ordinary channels, select their rows (Ctrl+click for several)
and click **Add Key Frame** in the top bar: each gets a key with its current value at the
marker.

The **channel editor** (click a channel row):

| Field | Meaning |
|---|---|
| In: Swing In, Loop In, Count In, Infinite In | What the channel does before its first key: swing (play forwards and backwards), loop the keys *Count* times or for ever. |
| Out: Swing Out, Loop Out, Count Out, Infinite Out | The same after its last key. |
| Loop from | Loops start from **Zero** or from the **First Key**. |
| Closed Path, Auto Rearrange | Position channels: the path returns to its first key; key times follow the path length. |
| Speed: Manual, Linear | Position channels: **Manual** locks every key's time; **Linear** unlocks them so that the speed along the path is constant. |
| Path: Smooth, Linear, F-L Linear, F-L Smooth | Position channels: the shape of the path through all keys (F-L: the first and last key differ). |
| Interpolation | Integer channels: interpolate between keys, or jump. |

### Selecting and editing key frames {#editor-stage-keys}

In the dopesheet each key frame is a small square on its channel's row; a line joins keys
with different values. A closed actor row shows a bar over all the keys under it.

| Action | Result |
|---|---|
| Click a key | Selects it (and makes its director active). |
| Ctrl+click | Adds or removes it. |
| Click the line between two keys | Selects both. |
| Click an actor's bar | Selects all the keys under it. |
| Hold **R** or **S** and drag, or Shift+drag from empty space | A rubber band selects the keys and events inside it (Ctrl: adds to the selection). |
| Drag a selected key | Moves every selected key and event (snapped to the grid or to whole fields; a tooltip shows the shift). Escape cancels. |
| Hold **C** and drag | Copies the selected keys instead of moving them. |
| Double-click a key | Shows it in the object editor. |
| Tab | Selects the next key of the current channel. |
| Delete | Deletes the selected keys (or events, or the selected rows). |
| Ctrl+C, Ctrl+V | Copies the selected keys; pastes them at the marker into the selected channels of the same kind, or else into their own channels. Times that already have a key are skipped. |
| Ctrl+R | Reverses the order of the selected keys in time. |

![The menu of a key frame](images/editor-stage-key-menu.png){width=25%}

The menu of a key frame: **Delete Key Frames**, **Copy**, **Paste at Marker**, **Reverse
Order** (two or more keys selected), **Interpolation** (the five presets of the top bar)
and **Properties**.

**Interpolation presets.** *Linear L+R* makes the value change at a constant rate into and
out of the key; *Smooth L+R* eases in and out; the mixed presets set one side each;
*Tangential* gives a smooth curve through the key without stopping at it.

The **key frame editor** (click a key) shows its **Name** (used by the key search and by
scripts), its **Time** (with the time code and buttons to the previous and next key of
the channel) and its value — **Position**, **Rotation** or **Scale** (X, Y, Z), **Value**,
**Color**, or **Color** and **Alpha %** for a material — and the curve **Handles**:

| Field | Meaning |
|---|---|
| Left, Right | **Smooth** or **Linear** on each side of the key (**Jump** on the right: the value jumps at the next key). |
| Angle L, Angle R | The slope of a smooth side. |
| Weight L, Weight R | How far a smooth side reaches. |
| Lock | **S** (single: the sides move independently), **L** (locked: one tangent), **M** (mirror: same angle and weight). |

A position key also has **Distance %** (its place along the path), **Manual Speed** (its
time is fixed; off, it follows the path) and two sets of handles: **Path Handles** (the
shape in space) and **Speed Handles** (the speed along the path). For rotation, scale and
colour keys the handles are those of the curve chosen with **1**, **2**, **3** in the bottom
bar. Key frames of channels the editor cannot edit yet are shown read-only.

### The spline editor {#editor-stage-spline}

The spline editor shows the value of the selected channel over time: the curve chosen
with 1, 2 or 3, the keys as points and the handles of the selected key.

| Action | Result |
|---|---|
| Click a key | Selects it (Ctrl+click: adds or removes). |
| Drag a key | Changes its time and value. |
| Drag a handle | Changes the curve's angle and weight on that side. |
| Hold **Insert** and click | Adds a key with that value at that time. |
| Click elsewhere | Moves the marker. |
| Wheel, Ctrl+wheel | Zoom the time, zoom the values. |
| Middle button drag | Pan. |
| A, S | Zoom the values in, out. |
| D | Resets the handles of the selected keys (Smooth L+R). |
| 1, 2, 3 | Choose the curve. |

## The playback bar {#editor-stage-playback}

The playback bar is the bar under the picture in the Scene Editor. It plays the animation
of the scene shown in the editor.

![The playback bar](images/editor-stage-playback-bar.png){width=100%}

From left to right:

| Element | What it does |
|---|---|
| Main | The layer (Legacy scenes only). |
| Director button | The directors the bar acts on: the active director's name, *User Defined* (several chosen) or *All*. Click it for the director popup: choose directors in its list (Ctrl+click for several), **All**, and **Play**, **Stop**, **Continue**. |
| Lock Selection | Keeps the chosen directors: clicks in the Stage and the popup do not change them. |
| Reverse | While on, Start and Continue run backwards. |
| Go to start | The chosen directors to time 0. |
| Start | Plays from the start (right-click: only the active director). |
| Stop | Stops (right-click: only the active director). |
| Continue | Continues from the current time, past a stop point. |
| Go to end | The chosen directors to their end. |
| Previous key frame | The marker to the previous key of the selected container. |
| − | Back by the jump amount. |
| f / F / s and time field | The active director's time in the Stage's unit; type to go there, drag to scrub. |
| + | Forward by the jump amount. |
| Next key frame | The marker to the next key of the selected container. |
| Create Keyframe | **Set Key** on the selected container (below). |
| Advance | While on, Create Keyframe also moves the marker forward by the jump amount. |
| jump amount (f) | The jump in fields (default 50), kept between sessions. |

Start, Continue and Reverse work when the scene is shown in the Scene Editor and has a
director.

**Create Keyframe (Set Key).** Select a container and press Create Keyframe: the first
time, the editor stores the container's current values as a reference ("Key reference
stored"). Change the container — move it, change its colour, its alpha — and press Create
Keyframe again: a key is set at the marker for every property that changed, in the active
director (a director named *Default* is created when there is none). The status bar says
what was keyed. With **Advance** on, the marker then moves on by the jump amount, ready
for the next pose.

## Key buttons in the property editors {#editor-stage-key-buttons}

Each property that can be animated has a small diamond, the **key button**, at the right
end of its row in the Container, Camera, Light and Scene panels.

![Key buttons of the Transformation page; Scale is animated](images/editor-stage-key-buttons.png){width=70%}

| Diamond | Meaning |
|---|---|
| grey outline | Not animated; a click sets the first key (and creates the channel) in the active director. |
| blue outline | Animated in the active director, no key at the current time. |
| blue, filled | A key at the current time (half filled: some of the row's values have one). |
| faint blue | Animated in another director only; a click keys it in the active director. |
| orange, filled | An *unkeyed change*: the value was changed at a time without a key. Set a key, or the change is lost when the time moves. |

The label of an animated row is shown in the accent colour. The tooltip says which
director animates the property and where.

| Action | Result |
|---|---|
| Click | Sets a key with the current value at the marker. |
| Shift+click | Deletes the key at the marker. |
| Right-click | **Set Key**, **Delete Key at** *time*, **Go to Previous Key**, **Go to Next Key**, **Show in Stage** (selects the channel in the Stage), **Delete Animation of this Property**. |

**Show Key Buttons in the Property Editors** in the Stage's settings menu hides or shows
all key buttons; the choice is kept between sessions.

## Stop points and actions {#editor-stage-stop-points}

**Events** are marks on a director's time line, drawn on its bar:

| Event | Mark | Effect |
|---|---|---|
| Stop | filled triangle, with a line through the director's rows | The director stops when it reaches it; **Continue** goes on from there. |
| Local Stop | open triangle | A stop point of this director. |
| Tag | flag | A named time, for control systems and scripts (go to a tag). |
| Pause | bracket over its length | Kept in the scene; OBC Renderer does not pause at it yet. |
| Next Scene | double triangle | Kept in the scene for control systems that use it. |

To add one: **Add Stop** in the top bar (at the marker, in the active director), **Add
Stop at Marker** or **Add Tag at Marker** in a director's menu, or hold **P** and click on a
director's bar. Events are selected, moved and deleted like key frames. The **event
editor** (click an event) has its **Name**, **Time**, **Type** (Stop, Tag, Local Stop,
Pause, Next Scene), **Length** (for a pause) and **Direction**: **Both**, or only when the
director runs **Normal** or **Reverse**.

Playing stops at every stop point in the direction of play; **Continue** in the playback
bar, the director editor or the director popup (or **Space** in the Stage) runs on to the
next one. A typical scene has an in-animation up to a stop point and an out-animation
after it: an operator takes the scene on air with Start and takes it off with Continue.

**Action channels** send commands when the time passes their keys. **Add Action Channel**
(in the stage tree bar, for the active director, or in a director's menu) creates one;
**Add Key at Marker** in its menu adds a key. The **channel editor** of an action channel
has its **Name** (rename it there, or with **Rename** / F2 in the stage tree) and **Always execute at 0**
(its keys at time 0 also fire when the director starts at 0). The **key editor** of an
action key:

| Field | Meaning |
|---|---|
| Command | The renderer command (or several, one per line) to send. |
| Type | **Command** (a command) or **Task**. |
| Dir | **Both**, or only when the director runs **Normal** or **Reverse**. |

A key fires when the director's time runs over it in a direction its **Dir** allows.

**Button channels** press a button of a function plugin when the director plays over their
keys, for example Toggle's **out** and **switch_in** on a
[Transition Logic](#editor-tl-keys) layer director. Their keys are drawn as triangles
pointing the way the director must play (▶ forward, ◀ backwards, ◆ both); the key editor has
the key's **Time** and **Direction**.
