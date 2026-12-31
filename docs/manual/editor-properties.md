# OBC Editor: property editors {#editor-properties}

The properties of a container — its transformation, material, texture, text, the
built-in properties such as Alpha, Key or Expert, and the plugins — are edited in the
**Container** panel. The scene's cameras, lights and settings have panels of their own
(**Camera**, **Light**, **Scene**), and so have the media assets (**Media**). Every edit
is sent to the renderer at once and shows in the Scene Editor; each gesture (a typed
value, a drag, a click) is one step of [Undo](#editor-tree-clipboard).

Some pages differ between [Legacy and Modern scenes](#concepts-scene-versions); where
they do, both forms are described. Plugin pages (geometry, container and shader
plugins) are generated from the plugin's parameters and are described in
[Plugins](#editor-plugins-editors); a container's script parameters in
[Scripts](#editor-scripts).

## Common controls {#editor-props-common}

**The Container panel.** On the left, a column shows how many containers are selected
(*n* sel.), a **visibility** and a **lock** button for the whole selection, and one icon
per property of the first selected container, in tree order. Click an icon to show its
page; the page of the same kind stays shown when another container is selected. The
small **dot** left of an icon switches the property on and off (filled = on), as the
dot of the same icon in the Scene Tree does. A property that has no page shows a short
note instead ("No editor for … yet"); its dot still works.

**Several containers selected.** The page edits all selected containers that have the
same kind of property; a field whose values differ shows **-**, and typing or dragging
sets them all to the new value. The Transformation page's first choice then reads
**Group** instead of **Parent**. Image and font slots, plugin pages and script
parameters need a single container.

| Control | How it works |
|---|---|
| Number field | **Drag** the field up/down or left/right with the mouse to change the value: one step per 4 pixels is 1; with **Ctrl** 0.1, **Shift+Ctrl** 0.01, **Alt** 10, **Shift+Alt** 100. One drag is one undo step. **Double-click**, or start typing, to enter a value; **Enter** sets it, **Esc** cancels. Simple expressions are accepted (`5+3*12`, `90/4`). The mouse wheel steps the value while the field has the keyboard focus; the small arrows step it too. |
| Label | Shown in the accent colour (blue) when the value differs from its default. **Click** a blue label to reset the value to its default (one undo step). Labels too long for the column end in "…"; the tooltip shows the whole text. Widen the panel to see them whole. |
| Axis letter (X, Y, Z) | In rows with several fields, the small letter in front of each field resets that component alone. |
| Colour bar | Shows the colour; the alpha part over a checkerboard. **Click** to open the colour dialog: the change shows live while you choose, **OK** keeps it, **Cancel** restores the old colour. |
| Check box, switch | On / off. A **section switch** at the right end of a section's title turns the whole function on or off (Shadows, Bloom, Fog …). |
| Segmented buttons | A row of exclusive choices (Parent / Local / World, Flat / Smooth …). |
| List box | One choice of a list. |
| Section | Click the title (or its chevron) to fold or unfold it. The editor remembers which sections are folded, per kind of page. |
| Image, font or container slot | A square drop area. Drop an image or font from the [Asset View](#editor-asset-view), a container from the Scene Tree (tracking slots), or — where offered — a Live, Clip or GFX channel from the Plugins panel. The name and the size are shown under it; double-click a filled slot to show the asset in the Asset View, or its container in the Scene Tree. |
| Key button (diamond) | At the right end of a row that can be animated: sets key frames ([Key buttons](#editor-stage-key-buttons)). |

Press **F1** on a page to open its section of this manual.

## Container {#editor-props-container}

The **Container** section of the Transformation page (shown when one container is
selected) holds the container's general settings:

| Field | Effect |
|---|---|
| Name | The container's name, as in the Scene Tree. Press Enter or leave the field to rename. |
| Color Label | **None** or **Label 1** … **Label 15**: the colour strip of the row in the Scene Tree. It only helps to find containers; it does not change the picture. |

The **Container Info** section below shows **Current Container**: the size of the
container's bounding box (Width, Height, Depth) and how many containers, vertices and
primitives it holds with its sub-containers. The values need the scene shown in the
Scene Editor.

Visibility and lock are set with the eye and lock of the Scene Tree row or of the
Container panel's column ([Containers](#editor-tree-containers)).

## Transformation {#editor-props-transformation}

Every container has a transformation: where it is, how it is turned and scaled
relative to its parent container.

![The Transformation page](images/editor-props-transformation.png){width=70%}

| Control | Effect |
|---|---|
| Parent / Local / World | The coordinate space of the values: **Parent** (the values stored in the scene, relative to the parent container), **Local** (along the container's own axes) or **World** (in scene coordinates). Local and World need the scene shown in the Scene Editor. With several containers selected, **Group** edits them as one group. |
| Absolute / Relative | **Absolute** shows and sets the values; **Relative** starts every field at 0 and adds what you type or drag to the current value of each selected container. |
| Position X, Y, Z | Position in scene units (default 0). The target button at the right (**Position object at the camera center**) moves the container to the middle of the current camera's view. |
| Rotation X, Y, Z | Rotation in degrees around each axis (default 0). **-** / **+** subtract / add 45°. The camera button (**Rotate object to face the camera**) turns the container towards the current camera. |
| Scale X, Y, Z | Scale factor (default 1). **S / L / P** choose how a changed axis acts: **S**ingle — only that axis; **L**ocked — all three take the value; **P**roportional — the other two keep their ratio to it. |
| Pivot X, Y, Z | The centre of rotation and scaling, in the container's own coordinates (default 0, not animated). The three small buttons under each axis put the pivot at the left / centre / right (X), bottom / centre / top (Y) or back / centre / front (Z) of the container's bounding box. |
| Mode | The order in which the three rotations are applied: XYZ (default), ZYX, ZXY, YXZ, YZX, XZY. One container only. |

Position, rotation and scale have key buttons: each is animated as a whole (all three
axes in one channel).

**Screen Transformations** (folded by default; one container, shown while the scene is
rendered) places the container by pixels of the output:

| Control | Effect |
|---|---|
| Screen Position X, Y | Where the container is on the output, in pixels; **L / C / R** and **B / C / T** align its left, centre or right edge (bottom, centre or top) to the screen position. |
| Bounding Box / Center | Whether the screen position is the container's bounding box or its axis centre (click the label to choose; the field shows the value). |
| Align to Pixel | Moves the container so that it starts on a whole pixel (sharp edges for 2D graphics). |
| Screen Size W, H | The container's size on the output in pixels; typing scales it. |
| Scale to Screen | Scales the container so that it fills the output. |
| Scale to Image | Scales the container to the pixel size of its texture image. |

### Box Transformation {#editor-props-box-transformation}

Containers that lay out 2D content use a **Box Transformation** instead (its icon is a
box). OBC Renderer has no Box Transformations; the page appears when the editor
works with a renderer that has them. Its page has three sections:

![The Box Transformation page](images/editor-props-box-transformation.png){width=70%}

| Field | Default | Effect |
|---|---|---|
| Specify Viewport | off | On: the box has its own viewport size (**Viewport Width / Height / Depth**) instead of the parent's. |
| Specify Source Box | off | On: the part of the content that is fitted into the box is given by **Min X / Max X / Min Y / Max Y / Min Z / Max Z**; off: the content's bounding box is used. |
| Z-Index | 0 | Drawing order among boxes at the same level. |
| Box Info: X, Y, Z, Width, Height, Depth | 0, 0, 0, 1920, 1080, 2 | Position and size of the box. |
| Geometry-aware Scaling | on | Scales the content so that its geometry fits the box. |

## Alpha and Key {#editor-props-alpha-key}

**Alpha** has one field: **Alpha** in % (0–100, default 100), animatable. It makes the
container and everything under it transparent; several Alpha properties on the way
down the tree multiply. Its dot switches it off (the container is drawn opaque).

**Key** decides what the container contributes to the **key** (the alpha channel of the
output, used by a keyer or a video mixer):

![The Key page](images/editor-props-key.png){width=70%}

| Field | Default | Effect |
|---|---|---|
| Draw RGB | on | Off: the container draws no colour (key only). |
| Draw Key | on | Off: the container writes nothing into the key. |
| Alpha (with the Automatic Alpha box at the right) | 100 %, automatic | With **Automatic Alpha** on, the key follows the container's own transparency; off, the key strength is the **Alpha** value. |
| Alpha as Key Only | off | The container's transparency acts on the key only; the colour is drawn as if opaque. |
| Render Mode | Add | How the key is combined with the key already there: **Add**, **Blend**, **Blend (Premultiplied Alpha)**, **Subtract**, **Rev-Subtract**, **Max**, **Min**. |
| Combine with BG Chroma Key | off | Combines the key with the chroma key of a background video. |
| Depth Information Only | off | The container writes only its depth (it hides what is behind it in the key and the picture without being drawn). |
| Separate Depth Render Pass | off | The container's depth is drawn in a pass of its own before its colour. |

Which objects write the key at all depends on the scene's **Render Sequence**
([Scene settings](#editor-props-scene)): with **Auto Key** every object does, with
**Overlay** only the objects under an active Key, with **Fullscreen** the key is full
everywhere.

## Expert {#editor-props-expert}

**Expert** holds the drawing options of the container and everything under it that has
no Expert of its own (a sub-container's Expert replaces the parent's completely). The
page differs between Legacy and Modern scenes.

![Expert in a Modern scene](images/editor-props-expert-modern.png){width=70%}

![Expert in a Legacy scene](images/editor-props-expert-legacy.png){width=70%}

**Draw Options**

| Field | Default | Pipeline | Effect |
|---|---|---|---|
| Draw Mode | Normal | both | **Normal** (filled), **Wireframe** (the edges of the triangles) or **Outline**. |
| Line Width | 1.0 | both | Line width in pixels for Wireframe and Outline (0.1–20), animatable. |
| Disable Backface Culling | off | both | On: the back sides of the faces are drawn too (open shapes, single planes seen from behind). |
| Two-sided Lighting | off | both | Back faces are lit as front faces. |
| Multi-sampled Alpha Mask | off | both | Transparent edges of textures are smoothed with the multisampling of the output. |
| Line Anti-aliasing | on | Legacy | Smooth lines in Wireframe and Outline. |
| Exact Picking | on | Legacy | A click in the Scene Editor hits the geometry itself, not its bounding box. |
| Separate Specular | off | Legacy | The specular highlight is added after the texture, so a dark texture keeps bright highlights. |
| Shade Model | Smooth | Legacy | **Flat** (one colour per face) or **Smooth** (colours interpolated across faces). |
| Transparency Mode | Blend | Legacy | How transparent faces are drawn: **Blend**, **Mask**, **Fastest**, **High Quality**. |

**Depth Options** — the label names differ, the function is the same:

| Field (Legacy / Modern) | Default | Effect |
|---|---|---|
| Z-Buffer Draw / Write to Depth | on | The container writes its depth. Off: it hides nothing behind it, objects drawn later appear over it. In Modern scenes such containers are drawn after the ones that write depth. |
| Z-Buffer Ignore / Disable Depth Test | off | On: the container is drawn whatever is in front of it (it is always visible). |

**GBuffer Options** (Modern): **Write to GBuffer** (on) — the container takes part in the
screen-space effects of the scene (reflections, ambient occlusion, depth of field).

**Blending Options** — how the container's colour is combined with the picture already
drawn behind it:

| Field | Default | Effect |
|---|---|---|
| Enable Render Mode | on | Modern scenes: off = the container is drawn as with **Blend**, whatever Render Mode says (the mode is kept). Legacy scenes ignore the switch: the Render Mode always applies. |
| Render Mode | Blend | See the table below. |

| Render Mode | Result (object colour *s* with alpha *a*, picture behind *d*) |
|---|---|
| Add | *d* + *a*·*s*: brightens; black adds nothing. |
| Blend | *a*·*s* + (1 − *a*)·*d*: normal transparency (the default). |
| Blend (Premultiplied Alpha) | *s* + (1 − *a*)·*d*: for colours already multiplied by their alpha. Modern scenes; in Legacy scenes the object is drawn black. |
| Rev-Subtract | *d* − *a*·*s*: darkens by the object's colour. |
| Subtract | *a*·*s* − *d*. |
| Multiply | *s*·*d*: darkens; white leaves the picture unchanged. The alpha is not used. |
| Rev-Multiply | *d*·(1 − *s*): the inverse colour multiplies the picture. The alpha is not used. |
| Min / Max | The darker / lighter of object and picture, per colour channel. The alpha is not used. |
| Advanced: Multiply, Screen, Overlay, Darken, Lighten, Color Dodge, Color Burn, Hard Light, Soft Light, Difference, Exclusion, Linear Dodge, Linear Burn, Vivid Light, Linear Light, Pin Light, Hard Mix, Subtract, HSL Hue, HSL Saturation, HSL Color, HSL Luminosity | The layer blend modes known from image editors, weighted by the object's alpha. **Modern scenes only**: in Legacy scenes the object is drawn black. These modes do not write the key: over an empty background the object shows in the fill but not in the key output. |

The render mode does not change the key in Legacy scenes; in Modern scenes the modes up
to Blend (Premultiplied Alpha) key as Blend does. The on/off dot of the Expert property
does not switch its render mode off: use **Enable Render Mode** (Modern) or delete the
property.

| Field | Default | Effect |
|---|---|---|
| Mirroring | None | Mirrors the container along **X**, **Y** or **Z**. |
| Draw Layer | Any | The layer the container is drawn in; only **Any** is available. |

The order in which coplanar objects win is set for the whole scene with **Depth
Function** ([Scene settings](#editor-props-scene)).

## Material (Legacy) {#editor-props-material-legacy}

The classic material of Legacy scenes: the colours the container's surface has under
the scene's lights. A round preview at the top shows the diffuse and ambient colours.

![The Legacy Material page](images/editor-props-material-legacy.png){width=70%}

| Field | Default | Effect |
|---|---|---|
| Ambient Color | 0.2 grey | The colour in the shadowed parts (light from all sides). |
| Diffuse Color | 0.8 grey | The main colour under direct light. |
| Specular Color | 0.2 grey | The colour of the highlights. |
| Emissive Color | black | Light the surface gives itself (shows also without lights). |
| Shininess | 20 | Size of the highlight, 0–100 (higher = smaller and sharper). |
| Alpha | 100 % | Transparency of the material. |
| Lit | on | Off: the diffuse colour is shown flat, without lighting. |

Drop a material from the Asset View on the container to use a stored material.

## Materials of Modern scenes (Phong, PBR) {#editor-props-material-modern}

Modern scenes use **material definitions**: **PBR** (physically based: base colour,
roughness, metallic, normal map …), **Phong** (the classic lighting model with ambient,
diffuse, specular and emissive maps) and **Invisible** (shows only shadows and
reflections). Add one from the Plugins panel (Material) or drop a material definition
from the Asset View. A preview of the material is shown at the top right.

![The PBR material page](images/editor-props-material-pbr.png){width=36%}

**Reference**: the switch shows whether the material is linked to a material asset of
the database (read-only); **Type** names the material definition.

**Texture Settings** has one block per map. Each map has an **Image** slot (drop an image
from the Asset View, or a Live or Clip channel) and the value used with or without the
image:

| Map | PBR | Phong | Values |
|---|---|---|---|
| Color | ✓ | ✓ | **Color** (default white; multiplies the image), **sRGB Enabled** (on: the image is sRGB-encoded colour). |
| Ambient | | ✓ | **Color** (0.2 grey), **Intensity** (1, 0–10). |
| Diffuse | | ✓ | **Color** (0.8 grey), **Intensity** (1, 0–10). |
| Specular | | ✓ | **Color** (0.2 grey), **Intensity** (1, 0–10). |
| Emissive | ✓ | ✓ | **Color** (black), **Intensity** (1; PBR 0–100, Phong 0–10). |
| Normal | ✓ | | **Intensity** (1, 0–10): strength of the normal map's bumps. |
| Roughness | ✓ | | **Roughness** (0.33, 0–1): 0 mirror-smooth, 1 matt. |
| Metallic | ✓ | | **Metallic** (0, 0–1): 1 = metal. |
| Ambient Occlusion | ✓ | | The image darkens crevices. |
| Height | ✓ | | **Depth** (0): strength of the parallax effect of the height image. |
| Environment | ✓ | | An environment image for reflections: **Rotation** (0°), **Intensity** (100 %). |

Each map has a folded **Sampler** section: **Wrap U**, **Wrap V** (**Repeat**, **Clamp**,
**Clamp to Border**), **Anisotropic** (1x–16x), **Filter Min**, **Filter Mag**, **Filter Mip**
(**None**, **Nearest**, **Linear**) and **Border Color** (shown with Clamp to Border).

**Texture Coordinates** (folded) places the images on the surface:

| Field | Default | Effect |
|---|---|---|
| TexGen Mode | Vertex | Where the coordinates come from: **Vertex** (the geometry's own), **Linear** (projected along axes), **Spherical**, **Reflection** (environment-style). |
| Rotation Angle | 0 | Rotation of the image in degrees. |
| Rotation X, Rotation Y | 0 | Axis rotation of the projection (Linear only). |
| Position, Offset | 0 0 | Moves the image (U, V). |
| Rotation Pivot | 0.5 0.5 | Centre of the rotation. |
| Scaling, Scaling Pivot | 1 1, 0.5 0.5 | Scale after the rotation and its centre. |
| Pre-rotation Scaling, Pre-rotation Scaling Pivot | 1 1, 0.5 0.5 | Scale before the rotation and its centre. |
| Preserve Aspect | off | Keeps the image's aspect ratio (Linear and Reflection). |
| Tiling | 1 1 | How often the images repeat (PBR). |

**Material Settings**:

| Field | Default | Material | Effect |
|---|---|---|---|
| Rendering Method | Auto | both | **Auto** (transparent when the colour or an image has alpha), **Opaque** or **Transparent**. |
| Pre-Multiply Alpha | off | both | The colour is treated as already multiplied by its alpha. |
| Alpha Mask, Alpha Mask Threshold | off, 50 | both | Pixels with alpha below the threshold (in %) are cut out, the rest is opaque (sharp cut-outs that sort correctly). |
| Lit | on | Phong | Off: the material is drawn unlit (flat colour). |
| Shadows | off | Phong | With Lit off: the unlit material still receives shadows. |
| Shininess | 20 | Phong | Highlight size, 0–1000. |
| Reflective, Reflectivity | off, 0.33 | Phong | The surface reflects the scene (screen-space or ray-traced reflections, see the scene's Reflections); how strongly. |
| Reflective | off | PBR | The surface shows reflections of the scene. |
| Refractive Index | 0 | PBR | Refraction of transparent materials (0 = none; glass is about 1.5). |
| Alpha Fresnel Power, Alpha Fresnel Range | 0, 0 1 | PBR | Transparency that changes with the viewing angle (glass-like edges). |
| Specular AA Scale, Exponent, Bias | 1, 0.5, 0 | PBR | Reduce flickering highlights on fine, shiny detail. |
| Shading Rate | 0 | PBR | Lower shading rate for this material (0 = full rate). |

![The Phong material page](images/editor-props-material-phong.png){width=45%}

The **Invisible** material has **Type**, **Reflective** (off), **Roughness** (0, 0–1) and
**Shadow Color** (black): the container is not drawn, but it receives shadows in that
colour and, when reflective, shows reflections — for putting shadows of virtual objects
on a real floor.

## Texture and Texture Slots {#editor-props-texture}

### Texture (Legacy)

The classic texture of Legacy scenes: an image on the container's surface. Drop an
image from the Asset View on the container (or on the **Default Image** slot), or a Live
or Clip channel from the Plugins panel.

![The Texture page of a Legacy container with an image](images/editor-props-texture.png){width=70%}

| Section | Field | Default | Effect |
|---|---|---|---|
| Image | Default Image, Alpha Image | — | The image, and an optional second image whose brightness is used as transparency. **Size** shows the image size. |
| | Combine Mode | Alpha | How the two images are combined: **Alpha** or **Blend** (with **Alpha** %, Blend only). |
| | Wrap Mode | Repeat | **Repeat** or **Clamp** at the edges. |
| | Component | Color Alpha | Which parts of the image are used: **Color Alpha**, **Color**, **Alpha**. |
| | Constant Color | white | Colour combined with the image. |
| Transformation | Position X, Y | 0 | Moves the image. |
| | Center X, Y | 0 | Centre of rotation and scaling; **L C R** / **B C T** set −0.5, 0, 0.5. |
| | Rotation X, Y, Z | 0 | Rotates the image (degrees). |
| | Scaling X, Y | 1 | Scales the image. |
| Mapping | Mode | Vertex | **Vertex**, **Linear**, **Reflection**, **Spherical**, **Cylindrical**, **Cube**; **Mapping Position** and **Mapping Rotation** for Spherical and Cylindrical. |
| Multitexturing | Texture Unit | 1 | The texture unit (1–4). Up to four textures can lie on one surface, one per unit: the container's own texture and the inheritable textures of the containers above it. They are combined in unit order, 1 first, each with its own mapping and its own environment. |
| | Inheritable | off | On: the sub-containers use this texture too, on its unit (a sub-container's own texture on the same unit, or a nearer inheritable one, takes its place). Off: only this container shows it; sub-containers without a texture of their own are drawn untextured. |
| Quality | Mode | — | **Pixel**, **Linear**, **Mipmap**, **Sharpen**; with Mipmap: **Blur**, **Sharpen** (0–100) and **Effect** (**Smooth** / **Mosaic**). |
| | Anisotropic | — | **Off**, **2x** … **16x**. |
| | Compression | — | **None**, **DXT1**, **DXT3**, **DXT5**, **DXT Smart**. |
| Environment | Mode | Modulate | How the texture is combined with what is below it — the material colour for the lowest unit, the result of the unit below for the others: **Blend**, **Decal**, **Modulate**, **Add**, **Add Signed**, **Interpol**, **Replace**. |
| | Blend Factor | 0 | Interpol only: 0–100, how much of the **Source Unit** is mixed into the texture (0: the texture alone, as Replace; 100: the source alone). |
| | Source Unit | All | Interpol only: what the texture is mixed with — **All** (the result below it) or the texture of unit **1**–**4** (white when that unit has no texture). |
| Stereo (folded) | Mode | None | For stereo images: **None**, **Config**, **Over/Under** (left or right on top), **Side by Side** (left or right first). |

### Texture Slot (Modern) {#editor-props-texture-slot}

The **Texture Slot** property layers images over a Modern material: each slot is one
image with its own blend mode and coordinates.

![The Texture Slot page with one slot](images/editor-props-texture-slot.png){width=70%}

A new Texture Slot property starts with one slot, **Slot1**. Type a name in **Name** and
press **+** (or Enter) to add another slot; it is put on top. Each
slot has a header with **▲** / **▼** (move it up or down — a slot higher in the list is
applied later, over the ones below) and **✕** (delete it). Per slot:

| Section | Field | Default | Effect |
|---|---|---|---|
| | sRGB | on | The image is sRGB-encoded colour. |
| Blend Settings | Target | Base Color | Which part of the material the slot changes: **Base Color** or **Emissive**. |
| | Color Blend | Normal | How the slot's colour combines with the colour below, in groups: Keep, Replace, Average, Normal · Add, Lighten, Screen, Color Dodge, Linear Dodge, Reflect, Glow · Subtract, Darken, Multiply, Color Burn, Linear Burn · Overlay, Soft Light, Hard Light, Vivid Light, Linear Light, Hard Mix, Pin Light · Difference, Exclusion, Phoenix, Negation · Decal. |
| | Alpha Blend | Multiply | How the slot's alpha combines: **Keep**, **Replace**, **Multiply**, **Add**, **Subtract**, **Reverse Subtract**, **Negate**. |
| | Blend Factor | 1 | Strength of the slot, 0–1. |
| | Premultiply Alpha | on | The slot's colour is multiplied by its alpha before blending. |
| Swizzle (folded) | Auto, R, G, B, A | on | With Auto off, each channel of the result can take **R**, **G**, **B**, **A**, **Zero** or **One** of the image. |
| Texture Coordinates (folded) | TexGen | Vertex | **Vertex**, **Spherical**, **Reflection**, **Linear**. |
| | Offset, Position, Scale, Angle, Post-rotation Scale, Preserve Aspect | 0 0, 0 0, 1 1, 0°, 1 1, off | Placement of the image. |
| Image | — | — | The slot's image: drop an image from the Asset View (one container only). |
| Sampler (folded) | Wrap U / V, Filter Min / Mag / Mip, Anisotropic | Repeat, Linear, 8 | As for the material maps. |

## Text {#editor-props-text}

A text geometry has the richest page. Legacy and Modern scenes use different text
engines; a Legacy text in a Modern scene keeps a short form of its page (text, font,
alignment, spacing, text box).

### Text (Modern)

![The Modern Text page](images/editor-props-text-modern.png){width=55%}

| Section | Field | Effect |
|---|---|---|
| Font | Family, Style | Type to search a font family; the star marks favourites (listed first); the button next to it updates the font library. **Style** chooses the face (Regular, Bold …). A font face can also be dropped on the slot. When the face is missing from the database the slot says so and the Renderer uses a default font. |
| | Text | The text. **Select characters** in it to give them their own font, size, colour, modifier, underline or letter spacing: the fields then edit the selection (they show **-** when the selected characters differ). |
| Basic Styling | Font Size (60), Color (white) | Size and colour of the text or the selection. |
| | Effects | **Subscript**, **Superscript**, **Underline** for the selection. |
| Layout | Horizontal, Vertical | Alignment (Left / Center / Right; Top / Middle / Bottom). |
| | Wrapping | **None**, **Word**, **Space**, **Any**: where lines break in a text box. |
| | Text Box W, H; Adjustment | Size of the text box (0 = no box); how the text sits in it (**None**, **Alignment**, **First Line**). |
| | Orientation | **Horizontal** or **Vertical** text; **Script Direction** (left to right / right to left) or, for vertical text, **Column Order**. |
| | Line Height (%, Rel, Abs) | Line distance as a percentage, relative to the font size, and in absolute units. For vertical text: **Column Width**. |
| Advanced Styling | Letter Spacing (%, Rel, Abs) | Spacing between letters (for the selection); shown once the text has a font face. |
| | Underline Position, Thickness, Offset | **Baseline**, **Half Descender**, **Descender**; thickness and offset relative to the font size and absolute. |
| | Automatic Font Size, Minimum, Maximum | Uses the largest font size between the limits that fits the text box. |
| | Tab Mode, Tab Stop Width | A tab is a jump to the next **Tab Stop**, a **Space** or the font's **Glyph**; the tab width (240). |
| Font Effects | Bold, Shear, Offset, Scale | Per face of the text (headed Face 1 … 4 when there are several): emboldening, slant, offset and scale (X, Y). Shown when the text has a font face. |
| Rendering | Method | **Sharp** (default; resolution-independent outlines) or **Geometry** (triangles). |
| | Bounding Box | **Typographic**, **Geometric** or **Text Box**: what the container's bounding box covers. |
| Sharp | Draw as Texture, Level of Details, Blur | With the Sharp method: draws the text into a texture first (with a level of detail and a blur). |
| Geometry | Extrusion, Type, Depth, Size, Shading Angle, Visualise Backface | With the Geometry method: 3D text with extrusion depth, bevel type and size. |
| | Cubic Mode, Scaling, Translation, UV Rotation | Box-projected texture coordinates for textured text. |

### Text (Legacy)

![The Legacy Text page, Basic tab](images/editor-props-text-legacy.png){width=60%}

The text and its **Font** slot (drop a classic font from the Asset View; see
[texts and fonts](#editor-assets-texts)), then four tabs:

| Tab | Fields |
|---|---|
| Basic | **Kerning** (at the text cursor; the button resets the kerning of the whole text), **Underline**; **Spacing**: Letter Spacing, **Fixed** (fixed letter spacing), Word Spacing, Leading; **Underline Options**: Include Space, Position, Width; **Coloring Options**: Colored, Lighted, Color; **Rendering Options**: **Type** (**Geometry**, **Texture**, **Path**, **Sharp**), **Detail** (enabled for Geometry), **Sharpen** and **Anisotropic** (enabled for Texture). |
| Orientation | **Alignment**: **Horizontal** — Left, Right, Center, Justify, Scaled, Justify to Character (with the **Justification Char**); **Vertical** — Top, First Line (default), Center, Bottom. The **Text Box** section (below). |
| Shadow | **Shadow** on/off, its **Font**, **Direction** (320°), **Distance** (10), **Z-Offset** (−0.5), **Alpha**, **Color**, **Lighted**, **Type**, **Sharpen**, **Anisotropic**. |
| Special | **Direction**: Left to Right, Right to Left, Downwards, Upwards. |

**Text Box** (Orientation tab): **Active** (off), **Wrap** (**Word** or **Any** character), **Scaling** (on:
the text shrinks to fit) and **Size** W, H (500 × 500).

## Masks, shadows, light layers and masking {#editor-props-masks}

**Mask Source** and **Mask Target** cut one part of the scene with another: a mask
source's shape decides where the mask targets of the same layers are visible.

![The Mask Source page](images/editor-props-mask-source.png){width=70%}

| Property | Field | Default | Effect |
|---|---|---|---|
| Mask Source | Layer | 1 | The mask layers (toggles 1–8) the source writes. |
| | Inherited | on | The sub-containers are part of the mask too. |
| | Force Visible | off | The source is drawn as well (normally it only masks). |
| Mask Target | Layer | 1 | The layers whose mask the target follows. |

The scene's **Invert Layers** ([Scene settings](#editor-props-scene)) turns a layer into
"visible outside the mask". With shadows on, layers 7 and 8 are not available.

### Shadows, light layers and masking (Modern) {#editor-props-shadows}

In Modern scenes only containers under a **Shadow Caster** cast shadows and only
containers under a **Shadow Receiver** receive them; a light must have **Enable Shadows**
on ([Light](#editor-props-light)) and the scene's **Shadows** must be on.

![The Shadow Caster page](images/editor-props-shadow-caster.png){width=70%}

| Property | Field | Default | Effect |
|---|---|---|---|
| Shadow Caster | Color, Alpha | black, 30 % | Colour and strength of the shadow (Legacy shadows). |
| | Auto Fading | on | The shadow fades with distance. |
| | Layer, Lights | 1–8, 1 | The layers the shadow falls on and the lights that cast it. In Modern scenes the shadow maps use only **Lights**. |
| Shadow Receiver | Alpha, Key Value | 100 %, 100 % | Strength of the received shadow in the picture and in the key. |
| | Clipping, Culling, Show, Draw Key | on, on, on, off | Whether the receiver clips the shadow to itself, culls back faces, is itself drawn, and writes the shadow into the key. |
| | Layer | 1 | The layers it receives from. |
| Light Layer | Mask | 1 | Which light layers light the container: bit *n* = the lights of **Layer** *n* (counted from 0). |
| Masking | Tonemap, Gamma | 0, 0 | How much of the scene's tone mapping and gamma correction applies to the container and its sub-containers (0–1). Adding the property with the defaults turns both off for it — for graphics that must keep their exact colours. |

## Glow, Clipper, Look At, Window Mask, Instancing, Projector, Virtual Window {#editor-props-global}

![The Glow page (Legacy scene)](images/editor-props-glow.png){width=70%}

| Property | Fields (defaults) | Effect |
|---|---|---|
| Glow | Blur Width (17), Strength (1), Object Strength (0), Use Color (off), Color (0.8 grey), Draw Texture (off), Texture Unit (1), Textured (off) | A soft glow around the container. Drawn in Legacy scenes only. |
| Clipper | Planes (1) | Which of the scene's six clip planes cut the container. |
| Look-At | Auto Rotation (**None**, **Billboard**, **Follow Path**), Billboard Axis (**X**, **Y**, **XY Screen**, **XY Camera**), Keep Size (off) | Billboard: the container always faces the camera (around the axis chosen); Keep Size keeps its size on screen. Follow Path turns it along its animation path. |
| Z-Sort Priority | — | The sub-containers are drawn in tree order (no sorting by depth). |
| Window Mask | Position (0 0), Size (10 10), Tracking (off), Tracking Object, Object Origin (**Previous**, **Next**, **First Child**, **Custom**) | Shows the container only inside a rectangle of the output; position and size in % of the output, (0, 0) top left. With Tracking, the window follows another container. |
| Instancing, Instancing Producer | Producer, Producer Active | Kept with the scene; OBC draws no instances yet. |
| Projector Source | Field of View (45°), Layer, Show (on), Texture Bias, Texture Scale (S T R Q) | Projects the container's texture onto the **Projector Targets** of the same layers, like a slide projector (Legacy scenes). |
| Projector Target | Apply Material (on), Layer | Receives the projection. |
| Virtual Window | Projection Source (**GFX Channel**, **Camera**, **Unreal**), Camera (1), Soft Border (50 %), Screen Position, Screen Dimension, Min / Mag / Mip Filter, Wrap U / V, Anisotropy | A window into another picture. Kept with the scene: OBC does not render GFX channels, so the window shows nothing yet. |

![The Window Mask page](images/editor-props-window-mask.png){width=70%}

## Extrusion {#editor-props-extrusion}

**Extrusion** turns a flat geometry (a shape, a logo, a text outline) into a 3D object
with depth and bevelled edges. In OBC it works in Legacy and Modern scenes; the page of
a Modern scene says so with a note.

![The Extrusion page](images/editor-props-extrusion.png){width=70%}

| Section | Field | Default | Effect |
|---|---|---|---|
| Extrusion | Extrusion Depth | 10 | Depth of the object. |
| | Backface | on | The back face is closed. |
| | Shading Angle | 30° | Edges sharper than this angle are shaded hard, the others smooth. |
| | Follow Stored Path | off | Extrudes along the stored path instead of straight back. |
| Bevel | Bevel Size | 0 | Size of the bevel at the edges (0 = none). |
| | Bevel Type | Type 1 | Profile of the bevel, **Type 1** … **Type 9**. |
| | Bevel Detail | 2 | Number of steps of round bevels. |
| | Back Bevel | on | The back edge is bevelled too. |
| Colors | Colors Active | off | On: the front, side and back get their own colours. |
| | Front Color, Side Color, Back Color | white | The three colours. |

## Camera {#editor-props-camera}

The **Camera** panel lists the scene's 16 cameras. Each row has, from left to right: the
arrow that opens the camera's parameters, its number, its **name**, **Lock** (the camera
cannot be moved in the Scene Editor), **Control** (**Editor**: the camera is moved in the
editor; **Remote**: by an external tracking system), **Visible** (shown in the Scene Editor's
other views), **View** (click to cycle **Perspective**, **Orthogonal**, **Window**) and
**Copy camera** / **Paste camera** (copies all parameters to another camera). Click a row
to make it the current camera.

![Camera 1 opened](images/editor-props-camera.png){width=70%}

| Section | Field | Default | Effect |
|---|---|---|---|
| Transform | Position X, Y, Z | — | The camera's position (Orthogonal: X, Y only), animatable. |
| | Position Tracking, Active | — | A container the camera follows (drop it from the Scene Tree). |
| | Direction Pan, Tilt, Twist | — | Where the camera looks (degrees), animatable. |
| | Direction Tracking, Orientation Tracking, Active | — | A container the camera looks at / takes its orientation from. |
| Lens | Angle | 45° | The field of view (0.0001–179.999°). |
| | Center Shift X, Y | 0 | Shifts the picture's centre (off-axis projection). |
| | Local Clipping, Near, Far | off, 50, 20000 | Own near and far clip distances instead of the scene's. |
| | Focus Distance, Focus Offset, Focus Range | 500, 0, 0 | Where the picture is sharp, for the scene's **Depth of Field**; Focus Range widens the sharp zone. |
| | Blur Kernel | 6 | Quality of the blur (6–32 samples). |
| | CoC Scale Near, CoC Scale Far | 1, 1 | Strength of the blur in front of and behind the focus. |
| | F-Stop, Override F-Stop, Defocus F-Stop | 5.6, off, 40 | The aperture; with the override the depth of field uses its own value (0–100). |
| | Override Focal Length, Focal Length | off, 30 mm | Own focal length (0–150 mm) for the depth of field. |

An Orthogonal camera shows only its position (its frustum is sized in the Scene
Editor); a Window camera has no parameters here.

## Light {#editor-props-light}

### Lights of Legacy scenes

The **Light** panel lists the scene's 8 lights: the arrow that opens a light, its number,
**State** (on/off), **Visible** (the light's symbol in the Scene Editor), its type, and
**Copy light** / **Paste light**. In Modern scenes the panel shows a note: lights there
are properties of containers.

![Light 1 of a Legacy scene opened](images/editor-props-light-legacy.png){width=70%}

| Section | Field | Default | Effect |
|---|---|---|---|
| | Name, Color | — | The light's name and colour. |
| Transformation | Position, Position Tracking, Active | — | Where the light is; a container it follows. |
| | Type | — | **Local** (a point light), **Spot**, **Infinite** (parallel light from a direction, like the sun). |
| | Rotation Mode | — | **Direction**: the next row is a direction vector; **Rotation**: Euler angles. Switching converts the value. |
| Shadow (switch) | Intensity, Smoothness, Show Distances, Distances (Near, Mid, Far) | 60 %, 4, off, — | The light's shadows: darkness, softness (1–10) and the distance bands. |
| Spot | Penumbra, Cone Angle | 70, 90° | Softness of the spot's edge and its opening angle (0–90°). |

### Light property (Modern)

In Modern scenes a light is a **Light** property of a container (from the Plugins panel):
the container's transformation places and turns it.

![A spot light of a Modern scene](images/editor-props-light-modern.png){width=70%}

| Field | Default | Effect |
|---|---|---|
| Light Type | Directional | **Directional**, **Point**, **Spot**, **Area**. Changing the type resets the light's settings. |
| Color, Intensity | white, 1 | Colour and strength (0–100), animatable. |
| Diffuse Intensity, Specular Intensity | 1, 1 | Separate strength for the diffuse light and the highlights (0–10; no specular for Area lights). |
| Radius | 100 | Reach of point and spot lights, animatable. |
| Outer Cone Angle, Inner Cone Angle | 90°, 45° | The spot's cone and its fully lit core (0–180°; the inner angle never exceeds the outer one). |
| Layer | 0 | The light layer (0–31), see **Light Layer** in [Masks, shadows…](#editor-props-shadows). |
| Light Profile | — | The light's IES profile (read-only). |
| Shadow Settings: Enable Shadows | off | The light casts shadow maps (needs the scene's Shadows and Shadow Casters / Receivers). |
| Offset Factor, Offset Units | 5, 1 | Depth bias against shadow acne. |
| Cascades, Split Lambda | 2, 0.5 | Directional lights: number of shadow cascades (1–4) and how they are split. |
| Pure Shadow Light | off | The light only casts shadows and lights nothing. |
| Shadow Light Mask | 1 | How much the other lights still light the shadow (0–1). |
| LTC | off | Area lights: accurate (linearly transformed cosines) lighting. |

## Scene settings {#editor-props-scene}

The **Scene** panel shows the scene's name and, under it, its handle, pipeline
(**Legacy** or **Modern**) and the editor that has it. The strip on the left chooses the
page: **Global Settings**, **Rendering**, **Global Media Assets** and **Scene Script** (the
scene script's parameters, [Scripts](#editor-scripts)).

![Scene settings: Global Settings](images/editor-props-scene-global.png){width=60%}

**Global Settings**

| Section | Field | Default | Effect |
|---|---|---|---|
| Compositing | Render Sequence | Auto Key | How fill and key are made: **Auto Key** (every object writes the key), **Overlay** (only objects with an active Key property write it), **Fullscreen** (the key is full everywhere). |
| | Key Render Mode | Single | Legacy scenes: **Config**, **Double**, **Single**. |
| | Background Color | black | The colour behind everything. |
| Asset Placement | Environment: Render, Use Default, Intensity, Rotation, Map | off, off, 100, 0 | Modern scenes: an environment image for reflections and image-based lighting; **Render** shows it as the background; **Use Default** uses a built-in environment when no Map is set. |
| | Background, Foreground, Aux | — | Images or Live / Clip / GFX channels shown full screen behind (Background) or in front of (Foreground) the scene; **Active** shows them, the trash removes them; **Stereo Mode** for stereo images. |
| Shadows (switch) | Type, Shadow Color | on; Stencil, on | The scene's shadows: **Stencil** or **Shadow Map**; with **Shadow Color** on, shadows take the colour set on the Shadow Caster. In Modern scenes shadow maps are always used. |
| Masking | Invert Layers | — | Mask layers (1–8) that show their targets outside the mask instead of inside. |

![Scene settings: Rendering](images/editor-props-scene-rendering.png){width=45%}

**Rendering**

| Section | Field | Default | Effect |
|---|---|---|---|
| Renderer Version/Conversion | Renderer | — | **Legacy** or **Modern**: switches the scene's pipeline. |
| Anti-aliasing | Override MSAA, MSAA Samples, Resolve Filter | off, 1x, Average | The scene's own multisampling (1x, 4x, 8x, 16x) instead of the renderer's; the resolve filter (**Average**, **Triangle**). |
| | Shading Rate | 0 % | Share of samples shaded per pixel. |
| | Software AA | Off | **Off**, **FXAA** or **Temporal AA**; Temporal AA has **Frame Contribution** (10 %), **ClipBox Scaling** (100 %) and **Jitter** (on). |
| Shadow Mapping | Resolution, PCF Samples, Alpha Discard Threshold | 2048, 0, 0.5 | Size of the shadow maps (128–4096), softening (0–2) and the texture alpha under which a caster casts nothing. |
| Post Processing | Bloom: Intensity, Threshold, Soft Threshold, Iterations | off | A glow around bright parts. |
| | Fog: Mode, Color, Intensity, Start, Length, Density | off; Linear | Fog by distance: **Linear** (Start, Length) or **Exp** / **Exp2** (Density). |
| | Depth of Field | off | Blur by distance with the current camera's lens values ([Camera](#editor-props-camera)). |
| | Reflections: Intensity | on, 0.4 | Screen-space reflections on reflective materials (the method is chosen in the [Render Options](#editor-config-render-options)). |
| | Ambient Occlusion: Factor, Samples | off; 1, 16 | Darkens creases and contact areas. |
| | Tonemapping: White Point | off; 11.2 | Maps bright values into the output range. |
| | Light Glares: Intensity, Threshold, Soft Threshold, Samples, Streaks, Angle Offset, Angle Step, Length, Spread, Swirl | off | Star-shaped glares on bright points. |
| | Chromatic Aberration: Red / Green / Blue Offset | off | Colour fringes (offsets X, Y per channel). |
| | DLSS: Quality | off; Max Quality | Kept with the scene. |
| Color Space | Gamma Correction | on | The output is gamma-encoded. |
| | Color Correction: Exposure, Saturation, Contrast, Lift, Gamma, Gain | off; 0, 1, 1, 0 0 0, 1 1 1, 1 1 1 | Grading of the picture; Lift, Gamma and Gain per colour channel. |
| | Color Limits: Lower output limit, Upper output limit | on; 0, 1 | The output is clamped between the limits (for example to legal video levels). |
| Camera | Camera Aspect, User Aspect | Config, 1.333 | The picture's aspect: **Config** (the renderer's), **4:3**, **16:9 horiz.**, **16:9 vert.**, **Format**, **User** (with User Aspect). |
| | Near, Far | 50, 20000 | Clip distances of the cameras (unless a camera has Local Clipping). |
| | Culling | on | Objects outside the view are skipped. |
| Misc | Backface Culling | on | Back faces are not drawn (an Expert can override it per container). |
| | Depth Function | Less or Equal | Which of two objects at exactly the same depth is seen: **Less or Equal** — the one drawn later (lower in the tree) covers the earlier one; **Less** — the earlier one stays in front. |
| | Text Bounding-Box Style | Full Height | How text bounding boxes are measured: **Tight**, **Full Height**, **Max Size**, **2x Tight**. |

**Global Media Assets**

![Scene settings: Global Media Assets](images/editor-props-scene-media.png){width=60%}

| Field | Default | Effect |
|---|---|---|
| VBI Source | Live 1 | The channel whose VBI data a video board passes on. |
| Show DVE Channels | on | Draws a placeholder box where DVE channels are placed. |
| Clip channel on set | Play on | When the scene is put on air: **Play on** (clips keep playing) or **Reset** (clips start from the beginning). |
| GFX Video Output | Inactive | A GFX channel used as the video output source. |

OBC has no VBI or GFX output: VBI Source and GFX Video Output are kept with the scene and
answered as set.

## Media {#editor-props-media}

The **Media** panel manages the scene's **media assets**: Live inputs, Clip players, GFX
channels and Image channels used in the scene.

The list at the top shows each asset with its **Name**, **Channel** and **Source**, grouped
by use: **DVE** (a video plane in front of or behind the graphics), **Texture** (on a
container), **Hybrid** (both) and **Background / Foreground** (the scene's image zones).
Drag a channel from the Plugins panel to the list (or onto a container) to use it; the
right-click menu has **Set to Texture**, **Set to DVE**, **Set to Hybrid**, **Jump to
Container**, **Rename** and **Remove**. The refresh button reads the lists again.

Below, the selected channel's settings in tabs:

| Tab | Settings |
|---|---|
| Clip | The clip player: **Clip** (file, **Browse…**), **In / Out**, transport buttons, **Autorun** (play when loaded), **Loop Mode** (loop between in and out), **Upscale Luma** (expand the key 16–235 to 0–255), **Repeat Mode** (**None (black)**, **Field**, **Frame (hold)**), **Speed**, **Loop in / out / count**. |
| GFX | The scene shown in the GFX channel (drop a scene), its play buttons, **Controlled** (the main scene's play controls also start and stop it), **Force Key**, **Camera** (**Main Scene** or **Auto**), **Default Resolution** or **Resolution X / Y**, **Requested Format** and **Active Format**, **Color / Key Blend Mode**. |
| Image | The image of an Image channel (drop an image) and its **Software Composition** (**Color** and **Key**: **Alpha Blending** or **Premultiplied Alpha**). |
| Transformation | Position, Center, Size (with **Keep the picture in place when the center moves**), Keep aspect, Crop left / right / top / bottom, Alpha, Order, **Tracking** (**DVE follows object** or **Object follows DVE**), BBox and Alpha tracking. |
| Content | Position, Center, Size and Crop of the picture inside the DVE, **Zoom mode** (**Original**, **Scale to fill**, **Scale to fit (whole picture)**, **Scale to fit (cover)**), **Border Color** and **Border alpha**. |

The line under the tabs shows the picture size and the state of the source ("no clip
in the player", "no source in the renderer's configuration" …). Live inputs and clip
players are set up in the [configuration](#editor-config-live-input).

## Subscene {#editor-props-subscene}

A container that hosts a subscene shows the **Subscene** page in the Container panel: the
scene shown, **Group** / **Ungroup**, **Save to Database**, **Re-establish**, the requested
and active format and the subscene's containers. It is described with the other
subscene functions in [Scripts and subscenes in the tree](#editor-tree-scripts).
