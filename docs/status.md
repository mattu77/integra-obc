# Milestone notes

What each milestone delivered and how it was checked, oldest first.

## Status (M1)

What works:
- protocol library and tests;
- handshake against the live engine;
- editor creation and window hand-over;
- scene new/load and the scene tree;
- the plugin catalogue, filtered by the scene's render pipeline;
- the dark docking workspace with save and restore.

Known problem: the engine renders the editor, but the frames rarely reach the visible Wine
host window (see `specs/QUESTIONS.md` Q1). Plugin icons from 6998 are unavailable while the
original GUI is connected, because that port accepts one client (Q3).

## Status (M2)

What works, verified against the live asset server 3.1.1 and engine 5.3:
- **Asset server client.** Naming bootstrap with LOCATION_FORWARD, BiDir callbacks and the Receiver listener, login and logoff, users, tree, files, thumbnails, search, HQL, and every write in spec §10.7 with its notifications.
- **Asset View.** Matches the reference layout: tree, type tabs, sort, search, thumbnail grid, filter, status, properties, and live refresh from callbacks.
- **Scenes.** Open from the grid or by drag and drop (shared scenes stay untouched), Save, and Save As into a server folder; the new item appears through the callback refresh.

Not yet: list view with columns, hot folders and location history per type, import/archive, keywords, reference search, a user-settings table shared with the original (Q19), and drops of non-scene assets (M3).

## Status (M3)

Scene Tree editing against the engine (`specs/protocol/scene-tree-commands.md`,
`specs/ui/scene-tree.md`).

**Fixes.**
- `EngineLink` refuses `MAIN EXIT`, `POOLS CLEANUP`, commands that carry an engine `ERROR <…>`
  echo, and NULs (`EngineLink::refusalReason`, unit-tested); `reply::toInt/toHandle/toUuid`
  return nothing for ERROR replies, so they cannot be spliced into locations.
- Names are sent as UTF-8; replies are decoded as UTF-8 with a Latin-1 fallback.
- Fresh engine: RENDERER first (see "Run"); `CONFIG` mode banner.
- Embedded view map watchdog (`specs/arch/render-host.md`, known bug).
- After a scene load: the current camera is edited (`EDITED_OBJECTS SET #S*CAMERA<n>` only for a
  numeric reply); `SET_CAMERA` is never sent to our scene editor.
- Scene Editor post-processing toggle (`SHOW_POSTPROCESSING`), on by default, remembered per
  workspace together with the other view toggles.

**Scene Tree.**
- Model from `TREE GET_EX 1 1 0 1`: path hierarchy, open state, colour labels
  (`CONFIGURATION*TREE_COLORS`), merged rows, `{active lock items…}`, every item kind
  (unknown kinds kept), glued brace groups and double spaces. Re-read (debounced 100 ms) on the
  notifications of spec §2; rows updated in place when the structure is unchanged.
- Rows: expand arrow (synced with `OPEN SET`), label strip, eye/padlock, transformation and
  property icons (engine icons from port 6998 by plugin id or object, e.g. `GEOM*#g`; own SVGs
  otherwise), "+" (Plug-in Overlay), name; hidden subtrees dimmed; selected rows light blue.
- Editing with the spec's exact sequences and undo brackets: create (toolbar, Ctrl+Insert,
  sub-container, dragged new-container button), rename (F2/double-click, Enter commits, focus loss
  cancels, '#' numbering for several), move/reorder/reparent with TOP/BOTTOM/RIGHT drop
  indicators, Ctrl-drop copy, Alt-drop keep-world move, copy/cut/paste, delete (Ctrl+Delete,
  context menu, trash), group/ungroup, merge/split, show/hide, lock/unlock, expand/collapse all
  and per subtree, property icon drag (copy) and trash (delete).
- Drops: plugins, built-ins and material definitions from the Plugins panel and the Plug-in
  Overlay (Favorites, Recently Used, search, arrow keys); Asset View images onto a row
  (image-Phong) or empty space (new container with Rect, scaled to the image); scenes open; plugins
  dropped onto the render view use `EDITOR*N DROP` (throttled) / `DROP -1 -1 ""` / `UNPROJECT`.
- Selection both ways: `EDITED_OBJECTS SET` (primary first); engine picks `EDIT_CONTAINER` /
  `EDIT_NONE` / `REBUILD_SCENETREE_AND_EDIT_CONTAINER` select and reveal rows; "N sel." with
  eye/lock in the Container panel.
- Undo/redo buttons (labels in the tooltips) and Ctrl+Z / Ctrl+Y; search bar (Ctrl+F) with
  match-case / whole-name / regex and next/previous/first/last/all.
- Multi-client: undo instances only for our own scenes and never while another GUI has editor
  windows; shared scenes are never closed or locked.

Open points are in `specs/QUESTIONS.md` (Q22–Q29), among them an engine hang seen after the
first M3 session ended (Q22) and the mitigations taken.

## Status (M4)

Property editors (`specs/protocol/property-commands.md`, `specs/ui/property-editors.md`).

**Common.**
- Widget kit: numeric fields drag the value (step 1, Ctrl 0.1, Shift+Ctrl 0.01, Alt 10,
  Shift+Alt 100 per 4 px), take typed expressions (`5+3*12`, `,` accepted), step with the arrows
  and with the wheel only when focused, show `-` for mixed multi-selection values; labels turn
  blue when a value differs from its default and reset it on click (group labels reset X/Y/Z);
  colour wells with live preview (OK commits, Cancel restores inside the same bracket);
  segmented buttons, dropdowns, collapsible sections (state remembered), asset slots (images and
  fonts from the Asset View, containers from the Scene Tree; right-click Clear).
- Wire forms: C-locale numbers, enum names only (plugin RADIO by index), engine colours 0..1,
  byte colours 0..255 with four values, raw strings verbatim (bare `SET` clears), container
  names sanitised, `CENTER` per axis only, the inverted `ALPHA*ACTIVE` read.
- Undo: one REMEMBER bracket per gesture listing one location per selected container, opened at
  the first real change (no empty brackets), drags coalesced to ≤ 30 SETs/s, re-read at gesture
  end; push buttons are INVOKEd without a bracket.
- Refresh: after our brackets and undo/redo (reply locations), `UNDO_REDO UPDATE`,
  `ICON_CHANGED`, `CONTAINER_EDITOR TRANSFORMATION` / `GUI_REBUILD_CONTAINER`, animator ticks
  (≤ 10/s), and a 500 ms poll while the window is active (big editors every 2 s; never while a
  field is being edited). Fields the engine reports missing are hidden.

**Editors.** Container tab with "N sel.", eye/lock, an icon column in `DATA_EX` order with
on/off dots and the active editor framed; Transformation (Parent/Local/World, Absolute/Relative,
± 45° rotation buttons, S/L/P scaling lock, pivot snap buttons from `BOUNDING_BOX`, rotation
order, container name and colour label, container info); Box Transformation; Alpha; Key; Expert
(V4 and classic); classic Material; Phong and PBR materials with image slots, sampler fields,
texture coordinates and material settings; classic Texture; V4 Light (type change = one
`LIGHT CREATE` step, inner ≤ outer cone); Viz Engine Text and classic Text; generated plugin
pages for every descriptor type (FLOAT, INT, BOOL, COLOR, RADIO, STRING, TEXT, INFO, PUSHBUTTON,
CONTAINER, IMAGE, FONT, FILE, LIST, DROPDOWN, SLIDER_FLOAT; others shown as unsupported), with
SHOW/ENABLED/UPDATE flags and `DYNAMIC_PARAMETER` lists. Camera tab (16 rows: name, lock,
control, visibility, view, copy/paste; click = current camera; one expanded camera with
transform, tracking slots and lens). Light tab (8 rows from `LIGHT*DATA`; expanded light with
colour, transformation, GI, shadow, spot). Scene tab (Global Settings, Rendering with post
processing, Real Time GI). Media: placeholder.

**Fixes.** `LIGHT` from the Plugins panel / overlay is created with
`#c*LIGHT CREATE DirectionalLight` (Q24 answer); the classic texture icon's property is
`TEXTURE` for delete and copy (Q25); the self-test's `EDITED_OBJECTS` check accepts the camera
handle the engine returns (M4-I1).

Not in M4: per-format values, Screen Transformations, stereo, depth of
field, the JavaScript plugin GUIs (a generated page is shown instead), font assignment (M4-G6).
Open points: `specs/QUESTIONS.md`, M4.

## Status (M5)

Stage and animation editors (`specs/protocol/animation-commands.md`, `specs/ui/stage-editor.md`).
OBC draws its own Stage (M5-Q1); it never creates or hosts an engine `DOPESHEET` editor.

**Stage dock.**
- Stage tree: directors (nested, "∞" for infinite ones, the active director in bold), actors
  (containers, cameras, scene lights, scene), sub-objects (Alpha, Expert, geometry plugin, V4
  light) and channels; expand/collapse (Alt = branch), expand/collapse all; empty channels hidden
  unless "Show Empty Channels" (gear menu); action channels read-only.
- Dopesheet: director bars with stop / tag / pause / local stop / next scene marks, actor bars,
  keys (unlocked position keys half height, keys without a known handle dimmed and read-only),
  connecting bars between differing keys, loop / swing continuation bars, the red time marker,
  grid; click = seek, drag on the ruler / empty area = scrub (≤ 30 Hz), click / Ctrl+click /
  Shift- or R-drag rubber band to select keys, drag keys (snapped; C = copy; Esc cancels; one
  bracket), drag a director bar = offset, drag an event = its time, P+click = stop, wheel = zoom
  (1.25 per notch), middle-drag = pan, info tooltips.
- Spline editor: the value curves of the selected channel (current spline 1/2/3, others at
  50 %), handles of selected keys, drag keys (time + value, Shift = one axis), drag handle ends
  (one "Keyframe Handles" bracket, ≤ 30 Hz), INS+click inserts a key, D resets handles, value
  zoom (Ctrl+wheel, A/S). The curve shape is OBC's mapping; it matched the engine's evaluation
  exactly for default handles (M5-Q8).
- Top bar: add key at the marker (selected channels), delete keys, add / delete stops, the five
  interpolation presets, key-name search, settings. Bottom bar: seconds / frames / fields,
  zoom to standard / whole spline, spline 1/2/3, info, grid, snap, grid width, object editor.
- Context menus: director (rename, delete with confirmation, copy, add sub-director, move
  under / after, currentCamera channel, add stop / tag at the marker, properties), actor (delete
  actor, create Transformation / Container / Alpha / Expert / Light / MaterialDefinition /
  camera channels with two keys), channel (delete channel = its keys, select all keys), keys
  (delete, copy, paste at the marker, interpolation).
- Object editor: director (name, offset, length, timeline, direction, auto start, system time,
  start/stop/continue), actor offset, channel (swing / loop in and out, counts, infinite, loop
  from zero, closed path, auto rearrange, speed manual / linear, path handle modes, integer
  interpolation), key frame (name, time with timecode and previous / next, values per class,
  path / speed / value handles), event (name, time, type, pause length, direction).
- Keyboard: Del, Ctrl+C / Ctrl+V, Enter / Shift+Enter (play), Space (stop / continue), ← / →
  (5 fields, Ctrl 1, Alt 1 s), Home / End (+Ctrl moves the marker), M, Z/Y/X, F2, Tab, Ctrl+G,
  Ctrl+I, Ctrl+8/9/0, Ctrl+1/2/3/4, Ctrl+F.

**Playback bar** (Scene Editor): Director popup (tree, All, Play/Stop/Continue), Lock Selection,
Reverse, Go to start, Start, Stop, Continue, Go to end, previous / next key of the selected
container, jump −/+, the frame field (type to seek, drag to scrub), Create Keyframe (Set Key in
a `#S*STAGE` bracket, Advance), jump amount. Director-level commands only; while playing,
`#d*STATUS GET` every 50 ms (a tick is skipped while a batch is out), every 500 ms when idle.

**Key buttons** on every animatable field of the M4 editors (Transformation, Alpha, Expert line
width, classic material, Phong/PBR colours and intensities, V4 light, camera, scene light) and on
FLOAT / SLIDER_FLOAT / INT / RADIO / BOOL / COLOR plugin parameters: hollow grey = not animated,
hollow blue = animated, filled = keyed at the marker, half = partly keyed, faded = animated only
in another director, orange = unkeyed change. Click = set key (creates the channel in the active
director if needed: CREATE_ANIMATION_CHANNEL only after a by-name lookup confirmed there is none;
plugins through `CHANNEL_FORCED`), Shift+click = delete key, right-click = previous / next key,
show in Stage, delete animation. They can be hidden (Stage gear menu).

Not in M5: tween (T), director scaling by its edges, group / ungroup, Director popup slots, tree
drag and drop (move / copy is in the director menu), action channel creation (M5-Q3), split
channels, clip / live / audio tracks, the Ctrl / Shift single / mirror handle drag overrides.
Keys of sub-director channels are read-only (no handle known, M5-I1).
Open points: `specs/QUESTIONS.md`, M5.

## Status (M6)

The rest of the editor (`specs/protocol/editor-commands-m6.md`, `specs/ui/editor-m6.md`).

- **Hazards.** `EngineLink` also refuses mode switches (`MAIN SWITCH_*`, `MAIN ON_AIR`), `MAIN RESTART`,
  post mode and `RENDER_TO_DISK RECORD/STOP`, `CONFIGURATION SAVE/LOAD/RESET`, every
  `CONFIGURATION*… SET` off the whitelist (import / archive path aliases, default import path and type),
  engine-side asset deletes, engine asset-server session changes, `<POOL> PREVIEW` and
  `@UNDOREDO*ENABLED SET`.
- **Undo / History.** History dock (Start + one row per step, redo tail in italics; click / arrow keys jump
  with `@UNDOREDO*STACK GOTO`; Clear History, Copy Label; 1 s poll while visible); Edit menu with the
  next undo / redo labels. One undo instance per scene: a switch PUSHes (history kept), close and
  revert POP.
- **Scenes.** File menu (New Ctrl+N, Open Scene… Ctrl+Shift+O, Recent Scenes, Save, Save As, Revert to
  Saved, Close Ctrl+W, Import F8, Archive F9). Several scenes in memory with the Open Scenes combo at the
  top of the Scene Tree; "Unsaved Scene" prompt (Save / Ignore / Discard / Cancel; one per scene on quit
  with Save All / Discard All); dirty `*` in the titles and a dot on the Save button (`SCENE IS_CHANGED`
  polled every 2 s and after edits); revert = `RELOAD` + `MARK_UNCHANGED` + fresh history; lock check
  before opening (another user's lock or check-out: read-only open, Save disabled); Asset View
  "Create New Scene…".
- **Copy / paste** across open scenes (the clipboard keeps its source scene; empty scenes get the
  helper-container paste), Duplicate (Ctrl+D), Paste in the empty tree area.
- **VizScript editor** dock: Container / Scene script tabs, line numbers, tracepoint gutter, syntax
  highlighting from `KEYWORDS` / `SYMBOLS`, completion, find / replace, F5 / F6 comment, Compile and
  Run (Ctrl+R) / Check / Stop / Revert, error line and column, Functions / Callbacks / Symbols / Debug
  (tracepoint hits) / Help (local script reference), script parameters as a generated page. Add Script
  from the tree's context menu; compile / stop all scripts from the tree toolbar.
- **Subscenes.** Subscene dock: drop a scene, Group / Ungroup, Save to Database (unlocking the
  containers first), Re-establish, formats, the subscene's containers read-only, Open Scene.
- **Scene Overview** dock, **Import** dialog (images and geometry, conflict dialog, path aliases),
  **Archive** dialog (export by drag or Asset View selection; view and import "as is" with an existence
  check per item), **Configuration** dialog (read-only except the whitelist, which asks before writing),
  **Post** and **On Air** information pages (reads only).

Not in M6 and other deviations: `specs/QUESTIONS.md`, "M6 (implementation side)".

## Status (phase 2, codecs)

The asset-format library and tool (`src/codec/`, `tools/obccodec/`); the editor does not use them yet.

Results of `obccodec verify` (2026-10-18):

| sample set | files | framed units: parse / element round trip | container round trip | scenes: decode → encode identical |
|---|---|---|---|---|
| `specs/format/vectors` | 18 blobs, 4 archives | 145 / 145 | 18 of 18 blobs, 4 of 4 archives | 15 of 15 |
| corpus (private) | 201 blobs | 1203 / 1203 | 201 of 201 | 189 of 189 |
| store copy (private) | 1325 blobs, 3 archives | 6320 / 6320 (191 with legacy endings) | 1325 of 1325, 3 of 3 | 335 of 335 |
| our exports (private) | 16 archives | 144 / 144 | 16 of 16 | 14 of 14 |
| the user's 30 archives (read in place, read-only) | 30 archives, 1223 items | 5867 / 5867 (182 with legacy endings) | 30 of 30 rebuilt from records | 267 of 267 |

- Every archive header checksum matches; every blob or item checksum without references matches
  (the 899 that differ all reference other assets, C-V1).
- 46 images use pixel formats outside AD§2.2 (`0x1906`, `0x190A`, `0x8042`, `0x8054`): decoded,
  pixels kept, not converted to QImage (QUESTIONS.md C-I2).
- Live check against engine 5.3: `cv_ct_c4` decoded, container renamed, another moved to
  11 22 33 in both transformation copies, new uuid and name, packed by `obccodec pack` into
  `/vizartist-qt-test`; `ARCHIVE OPEN` listed exactly that item, `ARCHIVE IMPORT` stored it, and
  `SCENE LOAD` + `TREE GET_EX` + `TRANSFORMATION*POSITION GET` showed the new name and position.
  The scene was closed with a request id and the asset deleted afterwards.

Not done: writing new blobs to the asset server (only archives), fonts beyond the element level,
images in other pixel formats and DXT decoding, editor integration.

## Status (phase 2, OBC Renderer R1)

The OBC Renderer library and tool (`src/render/`, `tools/obcrender/`), following `specs/render/`;
the editor does not use it yet. All numbers below are offscreen renders on 2026-10-19 (OpenGL
4.6 core under the offscreen platform and Vulkan through xcb give the same pass/fail table).

Numeric vectors (`tst_render_eval`, no GPU):

| vectors | result |
|---|---|
| `camera.json`, 19 cases | every marker within 0.0002 px of the engine's bound (tolerance 0.5 px) |
| `transform.json`, 13 cases | every child within 0.001 units (all six rotation orders, centre, negative scaling) |
| `animation.json`, 22 cases | 21 within the RA§5 tolerances (float / rotation / scaling ≤ 0.00002, paths ≤ 0.003 units, bool exact); `an_rot2_weights` off by 12° (handle bias, R-A1) |
| `geometry.json`, 118 cases (51 parameter sets) | counts and bounding boxes exact for the 43 sets with a specified layout; 8 reported only: Cylinder3 default and bevelled, Filecard (counts and boxes match, layout fitted), Cube rounded bevel, Cylinder bevel, faceted Cone, Pointer (boxes exact, counts differ), rounded-tip Cone (tip not rounded) |
| `lighting.json`, 8 cases | every sample within ±1/255 (classic lit, unlit, V4 unlit) |

Frames of `specs/render/vectors/manifest-probes.json` (`tst_render_probes`, README §6 tolerances,
edge bands from the per-item id image): **52 of 54 pass** — camera 5/5, scene graph 8/8,
geometry 18/19, materials/lighting 6/6, textures 5/5, animation 5/5, V4 5/6. The two expected
failures: `geo_cyl3_user_t` (Cylinder3 texture coordinates, R-I10) and `m4_pbr_dir` (PBR is out of
R1). The 7 `_w` probes are drawn with the wireframe mode forced (R-I1). `cam_ortho_frustum` passes
the metric but draws through the stored frustum, not the one the engine used (R-C2).

Opt-in private reference set (`OBC_RENDER_REFS`): 232 of 263 probe frames pass (camera 19/19,
scene graph 33/33, materials/lighting 24/24, animation 5/5, textures 19/20, V4 16/18, geometry
111/132, text 5/12); the user's 11 scenes: 2 pass — the others need images from the user's store,
2DRibbon / MultiPanel, function plugins, PBR and post effects (`postfx.md` §3; reported as
"approximate").

Not done: PBR / IBL / post effects, merged geometry (kind 0) and vector shapes (kind 6),
2DRibbon and other plugins outside RP (2DRibbon: see plugins B1 below), classic texture mappings other than LINEAR / VERTEX, the
Expert / key / mask properties, V4 light types, fonts from font assets, the editor preview dock
(QUESTIONS.md R-I19).

## Status (phase 2, OBC Renderer R2a: the V4 look, direct lighting)

`specs/render/v4/` milestone R2a (2026-10-21): the V4 output encoding moved to a GPU pass (`shaders/output.frag`:
the resolved RGBA16F frame → the snapshot's bytes through the same table the CPU read-back used, so the
offscreen renderer, the native view and the program output stay bit-identical; `GLOBALS*GAMMA_CORRECTION`
and the colour limits apply there), PBR direct lighting (Lambert + GGX, Smith in the Schlick-GGX form,
F0 = metallic × base, the measured residual dielectric lobe) and Phong (ambient + Lambert + normalised
Blinn) with directional, point and spot V4 lights (`v4/lights.md`), the texture slots (colour, normal,
roughness, metallic, ambient occlusion, emissive; Phong ambient / diffuse / specular / emissive), emissive
and unlit, and the file form of the lit-material and light parameters in the native backend (`CmdMaterial`,
`specs/format/scene-data.md` §9.6, §11.2). V3 frames are byte-identical to R1 on OpenGL and Vulkan.

Gate (`v4/testing.md` §3.1, `obcrender r2-probes`, `tst_render_v4a` on OpenGL and Vulkan): phong_diff 14/14,
phong_spec 9/9, phong2 3/5, pbr_dir 8/10, pbr_diel 4/4, tex 3/3, lights_plane 13/13, ptsp 13/13 — 67 of 71
frames; the four others are `phong2_env` / `phong2_unlit` (the PBR rectangle shows the environment, R2c) and
`pbr_dir_d_black` / `pbr_dir_graz` (2–4 pixels of the 2-px dielectric highlight over the 8/255 maximum; means
0.6 and 0.17/255). The sphere fits of `v4/materials.md` §1 on our frames agree with the fits on the reference
frames within 0.5 %. Open items and choices: `specs/QUESTIONS.md`, "Implementation notes R2a".

## Status (phase 2, plugins B1)

The plugin host and the 15 batch-1 plugins in `src/render/` (`specs/plugins/`), on 2026-10-19:

| check | result |
|---|---|
| declared parameters vs `descriptors.json` | all 15 classes: names, labels, kinds, defaults, ranges, items |
| numeric probe sets (`vectors/numeric`, 32 sets, V4 and V3) | 4 647 checks within PL§4 (positions 0.01, scalings 0.0001, flags / texts exact, counts exact, boxes 0.01); the 6 failing checks are the ones the spec lists open: Justifier `edges` 0 under rotation (19.958 vs 20, V4 + V3, position and world position) and the 2DRibbon Filled Area counts (282 / 1 vs 132 / 19) |
| vector frames (47, V4, after their cases, plugins live) | 47 / 47 pass (flat ≥ 99 % within 3/255; the counter frame lit: MAE 1.87) |
| saved probe scenes, "as saved" and live, against their last frame | all pass except `tbg_noggi` (the scene was saved after TextBG updated again, QUESTIONS.md PL-I6) |
| private set (`OBC_PLUGIN_REFS`) | 60 / 60 full-size frames pass; 4 886 checks, 77 differ: the never-rebuilt CircleArrange run `carr` (68), the first HideOnEmpty run `hoe` (3), and the 6 open checks above |

The 2DRibbon curve is fitted exactly (natural cubic spline, uniform parameter; QUESTIONS.md
PL-I3); classic shader maths stays a documented guess (V3 frames cannot be taken, PL-Q1).
Census expectation (`specs/plugins/census.md` §3.2, the user's 337 scenes are not in this
repository): with batch 1 the plugin-free scenes go from 224 → 312 as loaded, 157 → 310 animated
and 88 → 303 live; of these the 63 scenes with classic shaders remain "approximate" (inferred
maths), as do scenes with TextBG PARENT targets and system-font text measurements.
`obcrender plugin-report <dir>` counts them on a scene directory.

Performance (`obcrender bench`, 1920 × 1080, plugins live, Vulkan on an RTX A4000, 300 frames;
frame = evaluate + GPU frame, ms mean / p95 / max): every probe scene of `specs/render/vectors`,
`specs/plugins/vectors` and the private plugin set renders in ≤ 1.8 / 6.2 / 6.4 (the animated
counter, re-rasterizing its text each frame); stress copies (`--replicate`): 501 ribbons (85 k
vertices) 9.9 / 10.7 / 18.4, 1 005 Autofollow followers 9.7 / 17.0 / 24.2, 1 206 Grid items
4.2 / 4.8 / 10.3, 301 textured V4 quads 13.5 / 17.5 / 24.3 (GPU-bound overdraw at 8 × MSAA),
51 animated counters 1.4 / 4.4 / 10.0.

## Status (phase 2, GH client)

Our own Graphic Hub client, following `specs/protocol/gh-corba-write.md` (W§n) and the
"[Corrected 2026-10-19]" points of `gh-corba.md`. Editor UI integration is a later milestone.

- **Signatures** (W§1): `Login` (two u16), `ReadFileData` / `WriteFileData` (fragment index,
  framed flag), `GetFileOriginalChecksum` (octet sequence), folder/project pools (mask + size),
  `GetSelectedFilePool` (+ u16), `_v2`, `GetServerVersion(_v2)`, `Logoff`, `CheckOut/In`. Strings
  are sent as UTF-8 and read as UTF-8 with a Latin-1 fallback (W§10); names up to 255 bytes. A
  request whose values do not match its signature is never sent.
- **Reads** (W§3, §4.1): `readFile` (units, attributes, fragments until -3, references, optional
  header and links, cross-checked with `GetTotalByteCount`), `readAssetClosure`, `fileLinks`,
  checksums, modified user, referenced-by counts (mask 0x8000), object types. File sequences run
  one at a time per client and always close what they opened.
- **Writes** (W§5): `createFile` (existence check, client id, attributes, 51 200-byte fragments,
  references in list-2 order, `CloseFile`, `SendUpdateInFolder(256)`; on an error the partial file
  is closed and its only link removed), `overwriteFile` (own lock taken and released if not held,
  stored `VERSION` read and updated, `OpenFileTruncate`, retried once, `SendUpdateInFile(512)`).
  `GhAssetStore` stores and overwrites obccodec items with the W§5.4 `VERSION` records.
- **Locks** (W§6): own-lock set, `listOwnLocks` (`GetNextLockFileID`); `unlockFile` only for locks
  this session took and the hub still lists as its own.
- **Deletes** (W§7): `planDelete` / `executeDelete` / `deleteFileGuarded` with the referenced-by,
  lock and check-out pre-checks, *all links* (selected folder last) and *references* (fixpoint
  over the selection); each file is checked again right before its links go. `deleteFile` (Asset
  View) now runs the same checks. `KillFile` only through `killFileGuarded`, refused for used files.
- **Links, keywords** (W§4.2, §8): `linkFile`, keyword list / add / rename / delete, file keyword
  lists, `SendUpdateInKeywordCollection` (the hub relays it as `UpdateInKeywordCollection`).
- **Session** (W§9): `Logoff` verified; opt-in auto-reconnect (naming + login again, own locks
  re-taken for up to 4 min while the dead session still holds them, `reconnected()` /
  `lockLost()`); a liveness round trip after 150 s without a hub `Ping`.
- **Tests**: `tst_ghvectors` replays every vector 000–141 (requests re-encode byte-identical,
  replies and exceptions decode; G§6 summaries checked with the G§6 reading), `tst_ghfiles` runs
  the create / read / overwrite / lock / delete / link / keyword / closure / reconnect sequences
  and the codec bridge against the fake hub with an in-memory file store, `tst_cdr` the UTF-8
  strings. No live hub needed.
- **Live** (2026-10-19, hub 3.1.1, engine 5.3): every scene of `/obc-v4` with its closure (19
  files up to 100 MB, 82 MB images in one call sequence) read; units byte-identical to the
  store's blobs, `obccodec verify` all OK. Codec-built image, material, geometry and scene
  (3 references) created in `/vizartist-qt-test`, read back identical, overwritten three times
  (events 113/109/114 and the relays as in W§13; a dropped reference also leaves the referenced
  file's referenced-by list), locks, links (UTF-8 link name), delete pre-checks and keywords as specified; the engine
  loaded a fresh and an overwritten client-written scene (`SCENE LOAD`, all references loaded)
  and found a scene by a UTF-8 path. Open points: `specs/QUESTIONS.md`, "Phase 2 GH client
  (implementation side)".

## Status (phase 2, editor integration I1)

The editor runs on either backend (README "Backends"); `specs/native/` is the contract.
- **Backend interface** (`src/engine/CommandBackend`): `EngineLink` / `VizEngineBackend` (all
  engine-only paths: renderer, obchost, window commands, crash-safe teardown, 6998 icons, Wine paths,
  bulk-update guard) and `native::NativeBackend` (in process, NB§1.2 ordering, pushed dirty and
  director state). No licence read anywhere (G1); the start-up scene is closed when replaced unless
  the user edited it (G2, checked live on the engine: no empty scene left behind).
- **Native backend** (`src/native`, library `obcnative`): the command language over a COW scene
  runtime built on obccodec SceneData (handles, tree, properties, materials, lights, cameras,
  stage with directors / channels / keys / events, camera and scene-light animation actors, undo
  with brackets and tree operations), persistence through the editor's hub session (load, reload,
  save, save as, locks, `VERSION` records, content flags), `.via` archives with the NP§5.3 import
  checks, image import, the view commands (NC§24), CPU picking and unprojection, the publisher of
  view deltas. Script commands: see Status (phase 2, VizScript).
- **Native view** (`src/nativeview`): a render thread with its own swapchain (2 frames in flight),
  worker-built mirrors, in-place deltas, overlays in a separate pass, gizmo / picking / navigation /
  drops through the backend. The renderer split (`render::SceneRenderer`) keeps `OffscreenRenderer`
  byte-identical; all 54 probe frames through the view path equal the offscreen frames (52/54 pass,
  as offscreen).
- **Differential harness** (`tests/NativeScriptRunner`, `tests/BlobCompare`): offline, all 10 corpus
  scripts and all 7 corpus blobs match the engine recordings; live (2026-10-19, `OBC_DIFF_LIVE=1`)
  every script against engine 5.3 and natively with the same inputs: 0 differences.
- **Self-tests on the native backend**: tree 30/30, property 81/81, animation 46/46, M6 61/61 (SKIP:
  VizScript, OBJ import, subscene ungroup; VizScript checks pass since phase 2 VizScript).
- **Benchmark** (`obcnative-bench --backend`, real editor traffic, 1920 × 1080, Vulkan, vsync on, 10 s
  per phase): NB-1 meets A6 in P1–P4 (0 missed vsyncs, edit-to-photon p99 ≤ 18 ms, GET p99 ≤ 1.2 ms).
  The generated NB-2 (3000 containers, 20 looping directors, 600 channels, 60 function plugins) and
  NB-3 hold 60 fps at p50 but miss 2–12 vsyncs per 600 frames, with render-thread CPU p99 12–21 ms;
  A6 is not met for them yet (open: per-delta plugin reload, director-stop rebuilds; see
  `specs/QUESTIONS.md` I1-10).

## Status (phase 2, VizScript)

`specs/script/` is the contract (milestone S1; acceptance A1–A17, deviations D1–D6).
- **Interpreter** (`src/script`, library `obcscript`, namespace `obc::vs`, Qt Core only): line
  lexer with the engine's token boundaries, a single-pass compiler (parse, resolve, type check;
  errors at the engine's positions with its messages) to a typed, slot-resolved tree, lowered to
  register bytecode (`Bytecode.*`: unboxed Integer / Double / Boolean registers, jumps, folded
  literals, direct property slots on the model, the tree as the reference: `OBC_SCRIPT_TREE=1`).
  Refcounted copy-on-write values, a fixed value stack, call-depth stop at 200, watchdog (D1).
  Binding tables generated from the public reference (`src/script/data/gensigs.py` →
  `builtins.sig`); value types, `SharedMemory`, `Json`, `StringMap`, `DateTime`, `Matrix` in
  obcscript, the engine classes in `src/native/ScriptObjects.cpp`. Formatting rules F-CSTR /
  F-CAT / map escapes, MSVC NaN spellings, C locale. Holders with the same source share one
  compiled program.
- **Host** (`script/Host`): holders and instances, compile / COMPILE_ALL / load orders, all
  callbacks, parameters (clamping, change callbacks, animated parameters), INVOKE, dynamic calls,
  shared maps with change callbacks, editor tables (KEYWORDS, SYMBOLS, GETCALLBACKS, FUNCTIONS, DATA).
- **Native backend** (`native/ScriptBridge`): the VC rows, persistence (holders, `06B1`, run and
  "compiled" flags, byte-identical round trip), the per-field logic tick (VR§6.1) on a field-rate
  timer while the shown scene has scripts with `OnExecPerField` or parameters, script channels
  (`SCRIPT*INSTANCE` animation), `SendCommand` in process, sandbox (D2). Script value writes
  (transformation, alpha, numeric geometry parameters) reach the view as compact value deltas.
- **Results** (2026-10-19, lizard, gcc RelWithDebInfo): probes 422/422 (q16 = D3, compile only);
  case corpus: the 10 recorded sessions (all 15 cases) and 2 own live checks, 0 differing
  replies, blobs s01/s02 identical field by field; census (A8) 97 scenes / 2574 scripts / 21
  distinct sources: 0 compile failures, statuses and script state byte-identical after a native save,
  6682 load-time values against the engine's read-only recording of 12 user scenes, 0 differences;
  A7 live: the engine loads a native save with the same statuses, parameters and callbacks;
  A10: all nine VR§8.5 rows and both compile targets met; A13: scripts add ≤ 2.4 ms to the largest
  user scene's load; A14 / A15 / A17 unit tests; A16: `--m6-selftest` on the native backend passes
  every script check. A11: NS-1 logic tick p50 0.6–0.7 ms, p99 1.0–1.9 ms, max ≤ 3.1 ms at 50 and
  60 fields/s on a loaded desktop (the process asks for node-local memory, which keeps the
  kernel's NUMA balancing off the interpreter's pages: `NativeBackend::preferLocalMemory`); A12 with
  NS-1 playing: offscreen frame p99 ≤ 11.5 ms, on screen 0 missed vsyncs.
  Open items: `specs/QUESTIONS.md` "Phase 2 VizScript (implementation side)".

## Status (phase 2, video output O1)

`specs/output/` is the contract (milestone O1 of O1–O6; acceptance A1–A8, A12, A13, A15, A17
window). Open items and choices: `specs/QUESTIONS.md` "Phase 2 video output (implementation side)".
- **`obc-renderer`** (`src/renderer`, no Qt Widgets): the native interpreter (`obcnative` +
  `obcscript`) with its asset store (hub login, or `--asset-dir`), the program channel, the 6100
  server, window outputs, configuration file + command line, headless mode, logging with a
  statistics line, SIGTERM/SIGINT (clean stop within 5 s) and SIGHUP (output sections re-applied),
  benchmark mode. Runs without the editor and without Wine.
- **`obcserver`** (`src/server`, Qt Core + Network): framing of PO§2 (`Framing.*`, byte for byte
  as the engine's vectors), sockets on an I/O thread, round-robin execution on the control thread
  (64 commands / 1 ms per client and pass), per-client reply order, asynchronous commands that
  park only their client, back-pressure, connection limit and allow list, id-0 broadcasts (off on
  6100, on for a GUI-channel server: the same core will serve 6999 after the editor/engine split).
  It knows nothing about rendering: a `CommandExecutor` gives the commands their meaning.
- **`obcprogram`** (`src/program`): `ProgramChannel` (render thread, internal clock or a window's
  vblank, three layers, compose pass, output interface of OO§1 with read-back rings, the capture
  consumer, frame tags, statistics ring), `LayerRenderer` (worker-built mirrors, readiness
  warm-up, CUE adoption, evaluation of the next tick on a worker), `ProgramController` (the
  `external` profile and the PO§4 phase-1 commands on the interpreter, layer aliases, hub-path
  scene references, logic ticks driven by the program clock), `ProgramClock` (exact tick times,
  sleep + spin, skip rule, PLL).
- **`obcoutput`** (`src/output`): the window output (windowed / full screen on a chosen monitor,
  1:1 / fit / stretch, key preview, Ctrl+F, closing hides; master with vsync or non-blocking).
- The program frame is composed on the GPU from the layer images with the 8-bit encode of
  `OffscreenRenderer` (a 65536-entry table indexed by the half-float bits) and integer
  premultiplied "over", so it equals the offscreen image bit for bit.
- **Results** (2026-10-20, lizard, gcc RelWithDebInfo). A2: all 23 framing cases byte for byte
  (stub executor and the real controller), plus the OBC-only cases. A3: o01 equals the engine's
  reads (empty program, 44 rows) and its recording (scene on the main layer, 39 rows; one
  contradictory row, QUESTIONS O-I3); every phase-1 row of PO§4 checked; o02–o05 by their hints
  and frame tags. A4: 10 000-command flood + 32 pipelining clients + 1 000 connect/disconnect
  cycles + 32 kB garbage: every client gets exactly its replies in order, `MAIN VERSION` p99
  14 ms while flooded, 0 program frames dropped. A5/A6: text and layer changes land in exactly the
  tagged frame; three layers composite; a layer cleared while another animates shows no black or
  mixed frame. A12: all 45 non-wireframe R1 probe frames are bit-identical to `OffscreenRenderer`
  through the program channel; three layers equal the CPU composition. A13: killed clients, 32 kB
  without NUL, NUL storms, binary junk: no crash, program frames unaffected. A15: configuration
  tests. A17 (window): the window's own swapchain image in 1:1 equals the program frame bit for
  bit (real Vulkan window under a private virtual KWin; the offscreen variant checks the
  composite pass on OpenGL).
  **A7 (1080p60, 10 min each, full-screen window on a virtual 1920 × 1080 KWin output, internal
  clock):** NB-1 interval p99 16.68 ms, max 17.73 ms, 0 dropped, render CPU p99 1.25 ms → PASS.
  NS-1 p99 16.68 / max 17.75 ms, 0 dropped, CPU p99 7.2 ms, **1 late logic tick** in 36 000 →
  gate missed on that single tick. NB-2 p99 18.36 / max 20.09 ms, 0 dropped, 0 late, CPU p99
  16.9 ms → the p99 and CPU gates are missed (render-thread CPU is the limit: mesh / plugin
  evaluation of 3 000 containers, QUESTIONS O-I8). NB-3 p99 16.68 / max 16.74 ms, 0 dropped,
  CPU p99 12.0 ms → interval gate met, CPU gate missed. **A8** (NB-1, 120 s): 1080p50 p99 20.01 /
  max 20.05 ms, 1080p59.94 p99 16.72 / max 16.86 ms, 1080i50 (field rate) p99 20.02 / max
  20.06 ms, 0 dropped → PASS. The virtual compositor's own present cadence is not a vblank;
  the window-clock path (`clock = window:…`) was exercised (master election, PLL, demotion on
  refresh mismatch) but not benchmarked on a real 60.00 Hz monitor (the user's monitors run at
  59.95 Hz and must not be taken over by tests).

```sh
# headless, scenes from a folder of .vdb closures, a scene on the main layer, playing
./build/obc-renderer --headless --port 16100 --asset-dir /path/to/vdbs \
    --load 'main:<6DB62A1C-1186-6F46-8ACA0F20266B1FDB>' --start
# a window (or --fullscreen=DP-3) at 1080p60 with the hub as asset source
OBC_GH_PASSWORD=… ./build/obc-renderer --format 1080P_6000_SMPTE424M --fullscreen=DP-3 --hub Admin@127.0.0.1
./build/obc-renderer --print-config            # the effective configuration (file + command line + defaults)
./build/obc-renderer --help-config             # every key with its default
./build/obc-renderer --list-monitors           # connector names, sizes, refresh rates
```

Command line (OO§6.2; every option overrides the file): `--config <file>`, `--instance <n>`,
`--set <section.key>=<value>`, `--port`, `--listen`, `--format`, `--clock auto|internal|window:<id>`,
`--window[=<monitor>]`, `--fullscreen[=<monitor>]`, `--no-outputs`, `--hub <user>@<host>[:<port>][/<server>]`,
`--offline`, `--asset-dir`, `--load <layer>:<scene>`, `--start`, `--headless`, `--log-level`,
`--log-file`, `--stats`, `--print-config`, `--help-config`, `--list-formats`, `--list-monitors`,
`--version`, `--help`; `--ndi`, `--srt`, `--rtmp`, `--list-encoders`, `--check-ndi` are accepted and
report their milestone (O3 / O4). Exit codes: 0 clean, 2 configuration, 3 port, 4 GPU, 5 hub login.

Configuration (`~/.config/Integra/obc-renderer.conf`, INI; `obc-renderer-<n>.conf` with `--instance`):

```ini
[program]
format = 1080P_6000_SMPTE424M      ; OO§2.1 identifiers, FULLSCREEN <rate>
clock = auto                       ; auto | internal | window:<id>
load.main = SCENE*project/folder/scene
[communication]
port = 6100                        ; never 6100 on a machine whose Viz Engine listens there
allowExit = false
log = errors                       ; off | errors | all (every command with client, id, duration)
[hub]
host = 127.0.0.1                   ; password: OBC_GH_PASSWORD or hub.passwordFile (mode 600)
[output.window1]
type = window
monitor = DP-3                     ; connector, 0-based index or primary
fullscreen = true
scale = fit                        ; fit | 1:1 | stretch
```

Headless (`--headless` or no display) uses the `offscreen` platform; Qt's offscreen platform has no
Vulkan, so the program renders with OpenGL there (QUESTIONS O-I1); with a display it is Vulkan.
Real-time priority: the render thread asks for `SCHED_FIFO` 10 (needs `ulimit -r` ≥ 10, e.g.
`@audio - rtprio 20` in `/etc/security/limits.d/` and the user in that group) and falls back to
nice values (need `CAP_SYS_NICE`); what was obtained is logged. A systemd user unit:

```ini
[Service]
Type=simple
ExecStart=%h/projects/integra-obc/build/obc-renderer --headless --set hub.passwordFile=%d/gh
LoadCredential=gh:%h/.config/Integra/gh-password
Restart=on-failure
```

Tests and benchmark (`specs/output/testing.md`):

```sh
ctest --test-dir build -R 'tst_server|tst_program|tst_window|tst_renderer'
# the window test with a real Vulkan swapchain inside a private virtual KWin (never on your monitors)
tests/run-in-virtual-kwin.sh build/tests/tst_window_output
# OX§5.5: one phase for N seconds, OT§8.2 metrics as JSON (gate verdict printed)
./build/obc-renderer --asset-dir <dir> --format 1080P_6000_SMPTE424M --clock internal --fullscreen \
    --bench --bench-scene '<uuid>' --bench-phase P2 --bench-seconds 600 --bench-warmup 20 --bench-out out/
# P3 / P4 traffic against a running obc-renderer (command latencies, statistics)
./build/tools/obcoutbench/obcoutbench --port 16100 --phase P3 --seconds 60 --take SCENE*obc-out/obc_out_take
```

## Status (phase 2, plugin SDK)

`specs/plugins/sdk/` is the contract (SK, SKA, SKB, SKM, SKT; acceptance A1–A16); milestones
M0–M6 of SKM are done: the static plugins, the legacy switch and the A/B harness are gone, every
original plugin is a loadable module. Implementation notes and deviations: `specs/QUESTIONS.md`
"Phase 2 plugin SDK (design)" → "Implementation notes".
- **SDK** (`sdk/`): C ABI 1.0 (`plugin.h`, `plugin_gpu.h`: 45 structs, 23 enums, 27 constants,
  no implicit padding, pinned in `abi-layout.json`), header-only C++ layer, CMake package
  `OBCPluginSDK` with `obc_add_plugin()` / `obc_add_plugin_helper()`, stage template, mingw
  toolchain file, five examples (C++, C99, pure geometry, stage shader, a refused post-scene hook).
- **Host**: `src/pluginhost` (`obcpluginhost`), `src/render/HostServices.*`, `LiveScene` rebuilt
  around `InstanceRecord`; `obc-plugin-check`; `obcrender --plugin-path / --list-plugins`;
  `obcctl plugin list | enable`; `tools/obcplugingen` (descriptor headers, ABI layout table).
- **Modules** (`plugins/`): 32 bundles (18 geometry, 11 container functions, 3 shaders with
  stage files), 4 helper libraries, own SVG icons; code moved from the static plugins verbatim.
- **Results** (2026-10-20, lizard, RelWithDebInfo gcc 16 and clang 22; the machine ran the user's
  Viz.exe under Wine and other agents' builds throughout, load average 6–18).
  A1/A2 pass (`tst_pluginabi`, header hygiene, C99 and C++17 `-Werror -pedantic`).
  A3 pass: `sdk_outoftree_build` installs the sdk component to a scratch prefix and builds all
  five examples with `find_package` alone; `tst_sdk_examples` loads them (Spin/SpinC rotation at
  1 s = speed, Starburst mesh, Tint frame 0/255 from its reference on OpenGL and Vulkan).
  A4: ASan/LSan (clang) over the host, module and render-plugin tests: no report in a test
  process; the only leaks are the 1–8 byte `create` allocations of crash fixtures in children
  that faulted (a quarantined module is never called again, by design).
  A5 pass: 32/32 descriptors, display names, folders and engine tags byte-identical to the
  recorded catalogue; the native catalogue agrees.
  A6–A8 (`tst_pluginhost`, 17 cases): refusal matrix, duplicates, life cycle, 100 × scene
  open/close, developer reload, crash containment in `execute` / `on_load` / `build` worker /
  `init` (guard on: survives and quarantines; guard off: dies), suspension after exceptions,
  failures and slow frames, a 16 M-vertex mesh refused, NaN writes in strict mode, wrong-thread
  calls; 32 modules load in 19.9 ms. The start-up sentinel is per process: 18 simultaneous starts
  leave no quarantine record (a shared sentinel had quarantined 2DRibbon in another process).
  A9: TSan (clang) over `tst_plugin_threads` (two scenes on two threads, one with asynchronous
  geometry; digests equal the single-threaded run), host, module and render-plugin tests: no
  report in our code (the two reports are QtTest's watchdog stack reuse and its thread at exit).
  A10 (`tst_plugin_perf`): host overhead per `execute` 0.10 µs median / 0.135–0.15 µs p99
  (limit 0.3 / 0.5); `PARM.block` 5.4–5.8 ns (limit 5), `get_active` 8.1–8.6 ns (limit 5),
  `get_transform` of one field 10.9–13.7 ns (limit 10), cached `box` 38–45 ns (limit 50), queued
  `set_transform` 22–30 ns (limit 20); the NB-2 function pass is 93–97 % of the legacy build's
  (1.15 vs 1.19–1.20 ms median). The three getters over their limit are within 2 × on this
  loaded machine; the read signature is now a word-wise 64-bit mix (was byte-serial FNV-1a).
  A11 pass: 0 allocations in the hot callbacks over 600 frames of NB-2, NB-P (V4) and NB-P (V3),
  host and modules; the `alloc_execute` fixture is detected.
  `tst_plugin_perf` takes about a minute (was about 20 minutes with engine data): NB-P's function
  commands now follow the tree in the generator, A10 uses the full 10 000 instances, and NB-P is
  generated with the modules loaded (without engine data it had come out with no plugins at all).
  A12 **not demonstrated**: NB-P (`obcnativegen nbp|nbp3`: 4 320 containers, 3 000 geometry
  instances with 300 animated, 2 000 function instances, 500 texts, 920 channels; V3 with 300
  stage instances) in `obcrender pass-bench --prebuild --async`: animation + pass median 3.5 ms,
  p99 6.1 ms at load average 12 (pass alone median 2.1 / p99 3.8 ms; an earlier quieter run gave
  pass median 1.8–2.1 / p99 2.9–3.8 ms); the asynchronous prebuild of the 300 animated
  geometries costs 1.1 ms median on the render thread. The 10-minute 1080p60 playout through the
  program channel was not run (O1's harness). NB-2: animation + pass 1.26 ms median / 1.51 ms p99.
  A13 pass: `mesh-dump`, `numeric-dump` (three modes) and `state-dump` (120 frames × 3 modes ×
  87 scenes) byte-identical to the pre-migration archive (`build/premigration/`); gate decisions
  identical (A/B harness, 88/88, before its removal).
  A14 pass: 531/531 Vulkan frames identical; OpenGL identical except 5 NB-2 frames differing by
  1/255 on 1–8 pixels, the baseline's own run-to-run noise; no stage-related difference (SK-Q2).
  A15: gcc and clang on Linux (0 warnings outside third-party), `ObcExampleSpinC` cross-built with
  mingw-w64 (exports exactly the three entry points, imports KERNEL32 and msvcrt only); every
  bundle passes `obc-plugin-check` (3 exports; `libstdc++`, `libm`, `libgcc_s`, `libc`).
  A16: 32/32 classes have their own SVG icon, rasterised at 16/24/32/64 px without a warning
  (`tst_plugin_conformance`); the editor UI is unchanged (icons not wired into it, SK-Q5).
  ctest: gcc 59/61 (the two failures are O1's `tst_server_concurrency` / `tst_window_output`,
  Vulkan on the offscreen platform), clang: all plugin and render tests pass.
