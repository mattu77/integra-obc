# Plugin reference {#plugins}

The plugins that come with Integra OBC, grouped as the [Plugins panel](#editor-plugins-panel)
shows them: by kind (Geometry, Container, Scene, Shader, Material), then by category. Every plugin is
a loadable module next to the renderer; the plugin SDK builds new ones
([Writing plugins](#plugins-sdk)). The built-in properties (Transformation, Alpha, Expert,
Material, Text …) are described in [Property editors](#editor-properties).

**How to read an entry.** The heading is the name the Plugins panel and the plugin's page
show. Below it:

* the **class** — the name under which scenes store the plugin (`Noggi`), its
  **category** in the Plugins panel, and the **pipelines** whose scenes offer it
  ([Legacy and Modern](#concepts-scene-versions)): a plugin listed for Legacy only is not
  offered in Modern scenes;
* what the plugin does;
* *In OBC:* — only where OBC does not do everything the plugin is known for: an
  **approximation** draws or computes the result close to, but not exactly like, the
  original renderer; **stored only** means that the plugin and its values are kept with
  the scene (and saved unchanged) but have no effect in OBC. Scenes that use such a
  plugin still load and save;
* a table of the parameters, in the order of the plugin's page: the label as the page
  shows it, the kind of field, the values it accepts, the value of a new instance and
  what it means. An indented label (↳) belongs to the parameter above it and is usually
  shown only when that one is on. Numbered parameters that repeat ("Range 0" … "Range 99",
  the x and y of 50 points) take one row each. Parameters shown only in the collapsed
  **Info** section of a page are not listed.

Press **F1** on a plugin's page in the Container panel to open its entry here.

<!-- BEGIN GENERATED: tools/manual/plugin-reference.py -->

```{=latex}
\clearpage
```

## Geometry plugins {#plugins-geometry}

Geometry plugins give a container its shape. A container has at most one geometry; adding another replaces it. They are listed under *Geometry* in the Plugins panel.

Categories: [Default](#plugins-geometry-default) (36), [Maps](#plugins-geometry-maps) (1), [Primitives](#plugins-geometry-primitives) (1), [RealFX](#plugins-geometry-realfx) (1), [Ticker](#plugins-geometry-ticker) (3), [VisualDataTools](#plugins-geometry-visualdatatools) (6).

### Default {#plugins-geometry-default}

![The geometry plugins of the category Default with their default parameters](images/plugins-geometry-default.png){width=100%}

#### 2D Line {#plugin-2dline}

Class `2DLine` · category Default · Legacy and Modern.

A flat band of a given width along a list of points typed in as numbers, with mitred corners; optionally only its outline.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Enable Outline | on/off |  | on | Draw only the outline of the band. |
| Width | number | 0 … 500 | 5 | The width of the band. |
| Point Values | text |  |  | The points, as x y pairs. |
| New Line | button |  |  | Starts a new line in the point list. |
| Clear All | button |  |  | Removes every point. |

#### 2D Patch {#plugin-2dpatch}

Class `2DPatch` · category Default · Legacy; Modern as an OBC extension.

A flat patch stretched between four editable boundary curves (west, east, south, north), filled with a smooth (Coons) surface. Useful for maps and organic shapes.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Geo | on/off |  | off | Kept for scene compatibility; has no effect. |
|   ↳ Z Offset | number | -1 … 10 | 0.2 | An offset in depth. |
| One Dimensional Mode | on/off |  | off | Use a single interval across, whatever X Number of Intervals is. |
|   ↳ Progress Mode | choice | By Length, By Control Points | By Control Points | Kept for scene compatibility; has no effect. |
| X Number of Intervals | integer | 1 … 10 | 3 | The subdivisions across. |
| Y Number of Intervals | integer | 1 … 10 | 3 | The subdivisions down. |
| Interpolation Direction | choice | U only, V only, Both | Both | How the inside is filled from the edges. U only: between the left and right edges; V only: between the bottom and top edges; Both: from all four edges. |
| X Size | number | 0 … 100000 | 300 | The width of the patch. |
| Y Size | number | 0 … 100000 | 300 | The height of the patch. |
| West | number | -360 … 360 | -10 | The west edge (longitude). |
| East | number | -360 … 360 | 40 | The east edge (longitude). |
| South | number | -90 … 90 | 10 | The south edge (latitude). |
| North | number | -90 … 90 | 60 | The north edge (latitude). |
| Reset XY | button |  |  | Puts the boundary points back on a rectangle. |
| Reset UV | button |  |  | Puts the texture coordinates of the boundary points back on an even grid; the points themselves stay where they are. |
| X Resolution | integer | 1 … 30 | 5 | The subdivisions across each interval. |
| Y Resolution | integer | 1 … 30 | 5 | The subdivisions down each interval. |
| Interactive mode | on/off |  | off | Kept for scene compatibility; has no effect. |
| Editing Range % | number | 0 … 100 | 50 | Kept for scene compatibility; has no effect. |
| Editing Mode | choice | Constant, Linear, Exponential | Linear | Kept for scene compatibility; has no effect. |
| Draw Control Points | on/off |  | off | Kept for scene compatibility; has no effect. |
| Control Point Size | number | 0 … 1000 | 10 | Kept for scene compatibility; has no effect. |
| Show Control Points Values | on/off |  | on | Kept for scene compatibility; has no effect. |
| New edit mode | on/off |  | off | Kept for scene compatibility; has no effect. |
| 1. X … 40. X | number | -999999 … 999999 | -150 | One for each of 40 entries. |
| 1. Y … 40. Y | number | -999999 … 999999 | -150 | One for each of 40 entries. |
| 1. U … 40. U | number | -1000 … 1000 | 0 | One for each of 40 entries. |
| 1. V … 40. V | number | -1000 … 1000 | 0 | One for each of 40 entries. |

#### 2D Ribbon {#plugin-2dribbon}

Class `2DRibbon` · category Default · Legacy; Modern as an OBC extension.

A band along a smooth curve through control points, drawn as a filled ribbon, an outline or a filled area, with optional caps, texture mapping along the curve and progressive drawing (the ribbon grows along its path). The 2D Follow and CFX 2D Follow plugins place containers on it.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Geo | on/off |  | off | Draw the ribbon (off: only the control points). |
|   ↳ Z Offset | number | -1 … 10 | 0.2 | Moves the ribbon in depth. |
| Working Mode | choice | Ribbon, Filled Area, Double Outline | Ribbon | Ribbon, a filled area inside the curve, or a double outline. |
| Number of Control Points | integer | 2 … 300 | 6 | How many control points the curve has. |
| Resolution | integer | 1 … 100 | 6 | Subdivisions between two control points. |
| Closed Curve | on/off |  | off | Join the last point to the first. |
| Constant Width | on/off |  | on | Keep the same width along the whole ribbon. |
| Add Caps | on/off |  | off | Close the ends of the ribbon. |
|   ↳ Begin Caps | on/off |  | off | Round the start. |
|       ↳ Resolution | integer | 1 … 999 | 10 | Subdivisions between two control points. |
|   ↳ End Caps | on/off |  | off | Round the end. |
|       ↳ Resolution | integer | 1 … 999 | 10 | Subdivisions between two control points. |
| Preserve Constant Width While Possible | on/off |  | off | Keep the width in sharp bends where it can. |
| Outline Width | number | 0.1 … 100 | 1 | The width of the outline (outline mode). |
| Interactive Mode | on/off |  | off | Show the control points so that they can be moved in the Scene Editor. |
|   ↳ Editing Range % | number | 0 … 100 | 50 | How much of the ribbon around a moved point follows it. |
|   ↳ Editing Mode | choice | Constant, Linear, Exponential | Exponential | How the neighbouring points follow: constant, linear or exponential. |
|   ↳ Show Control Points | on/off |  | off | Show the control points. |
|   ↳ Control Points Align | choice | Left, Center, Right | Center | Where the control point markers sit on the ribbon. |
|   ↳ Control Point Size | number | 0 … 1000 | 10 | The size of the markers. |
|   ↳ Control Points Color | choice | Light, Dark | Light | Light or dark markers. |
| Reset Options | on/off |  | off | Show the settings of Reset. |
|   ↳ Reset Ribbon Length | number | 0 … 99999 | 500 | The length of the ribbon after Reset. |
|   ↳ Reset Ribbon Width | number | 0 … 99999 | 50 | The width of the ribbon after Reset. |
| Reset | button |  |  | Puts the control points back on a straight line. |
| Texture Options | on/off |  | off | Show the texture settings. |
|   ↳ Texture Direction | choice | Horizontal, Vertical, -Horizontal, -Vertical | Horizontal | The direction of the texture along the ribbon. |
|   ↳ Texture Head Location | number | 0 … 1000 | 100 | Where the texture starts. |
|   ↳ Texture Length | number | 1 … 1000 | 100 | The length of one repeat of the texture. |
|   ↳ Use Texture Factor | on/off |  | off | Scale the texture by Texture Factor. |
|   ↳ Texture Factor % | number | 0 … 100 | 30 | The scale of the texture. |
| Rotation Around X Axis | on/off |  | off | Stand the ribbon up (turned around the x axis). |
| Show Spline | on/off |  | on | Draw the curve through the control points. |
| Use Progressive Visualization | on/off |  | off | Draw the ribbon only up to Path Position. |
|   ↳ Progress Mode | choice | By Length, By Control Points | By Length | Path Position counts along the length or by control points. |
|   ↳ Path Position | number | -1 … 100 | 100 | How much of the ribbon is drawn, in percent. |
|   ↳ Path Position | number | 0 … 300 | 1 | How much of the ribbon is drawn, in percent. |
| Render Bumps | on/off |  | off | Draw a bump (a bulge) moving along the ribbon. |
|   ↳ Bump Geometry | choice | Warm, Cold, Occluded | Cold | The look of the bump. |
|   ↳ Bump Head Offset | number | 0 … 1000 | 20 | Where the bump is along the ribbon. |
|   ↳ Bump Spread | number | 0 … 1000 | 50 | The length of the bump. |
|   ↳ Bump Scale | number | 0 … 100 | 1 | The size of the bump. |
|   ↳ Bump Width | number | 0 … 1000 | 20 | The width of the bump. |
|   ↳ Bump Height | number | 0 … 1000 | 10 | The height of the bump. |
|   ↳ Bump Resolution | integer | 1 … 100 | 10 | The subdivisions of the bump. |
|   ↳ Bump Horizontal Flip | on/off |  | off | Mirror the bump. |
| Avoid Internal Outline | on/off |  | off | No outline inside sharp bends. |
| Slave Mode | on/off |  | off | Take the control points from another ribbon. |
| Show Control Points Values | on/off |  | off | Show the coordinates of every control point below. |
|   ↳ 1. X … 50. X | number | -999999 … 999999 | -250 | One for each of 50 entries. |
|   ↳ 1. Y … 50. Y | number | -999999 … 999999 | 0 | One for each of 50 entries. |
|   ↳ 1. W … 50. W | number | 0 … 1000 | 50 | One for each of 50 entries. |

#### Arrow {#plugin-arrow}

Class `Arrow` · category Default · Legacy and Modern.

A flat arrow from point 1 to point 2, with a shaft width and a head at either end.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Point 1 x | number | -100000 … 100000 | 0 | Start point, x. |
| Point 1 y | number | -100000 … 100000 | 0 | Start point, y. |
| Point 1 z | number | -100000 … 100000 | 0 | Start point, z. |
| Point 2 x | number | -100000 … 100000 | 100 | End point, x. |
| Point 2 y | number | -100000 … 100000 | 0 | End point, y. |
| Point 2 z | number | -100000 … 100000 | 0 | End point, z. |
| Width | number | 0 … 1000 | 5 | The width of the shaft. |
| Style1 | choice | Flat, Arrow | Arrow | The head at the start. |
| Style2 | choice | Flat, Arrow | Arrow | The head at the end. |
| Arrow Width | number | -10000 … 10000 | 15 | The width of the heads. |
| Arrow Length | number | -10000 … 10000 | 25 | The length of the heads. |
| Percent | number | 0 … 100 | 100 | How much of the arrow is drawn, from the start. |
| Mode | choice | XY, XZ, YZ | XY | How the shape is drawn. |

#### Circle {#plugin-circle}

Class `Circle` · category Default · Legacy and Modern.

A flat disc or ring segment of a given radius.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Radius | number | 0 … 100000 | 50 | The radius. |
| Corners | integer | 3 … 300 | 80 | Number of segments of the edge. |
| Mode | choice | XY, XZ, YZ | XY | How the shape is drawn. |

#### Cogwheel {#plugin-cogwheel}

Class `Cogwheel` · category Default · Legacy and Modern.

A gear wheel: a prism with teeth around it, a hole and bevelled edges.

*In OBC:* Approximation: the tooth profile is close to the original, not identical.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Tesselation | integer | 1 … 100 | 3 | Number of subdivisions: more gives a smoother, heavier shape. |
| Corners | integer | 3 … 100 | 9 | Number of corners (segments) of the curved edges. |
| Height | number | 0 … 100000 | 20 | The height. |
| Tooth height | number | 0 … 100000 | 10 | The height of the teeth. |
| Diameter | number | 0 … 100000 | 100 | The outer diameter. |
| Hole | number | 0 … 100000 | 0 | The size of the hole in the middle (0: none). |
| Bevel | number | 0 … 10000 | 0 | The size of the bevel on the edges. |
| Inner bevel | on/off |  | on | Kept for scene compatibility; has no effect. |
| Show top | on/off |  | on | Draw the top face. |
| Show bottom | on/off |  | on | Draw the bottom face. |
| Center | choice | Center, Bottom, Top | Center | Where the shape's origin is. |

#### Cone {#plugin-cone}

Class `Cone` · category Default · Legacy and Modern.

A cone with an optional bottom and a rounded tip.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Tesselation | integer | 1 … 100 | 5 | Number of subdivisions: more gives a smoother, heavier shape. |
| Height | number | 0 … 100000 | 100 | The height. |
| Diameter | number | 0 … 100000 | 100 | The diameter. |
| Corners | integer | 3 … 100 | 30 | Number of corners (segments) of the curved edges. |
| Show Bottom | on/off |  | on | Draw the bottom face. |
| Center | choice | Center, Bottom, Top | Center | Where the shape's origin is. |
| Smooth | on/off |  | on | Smooth shading of the side. |
| Rounded Tip | on/off |  | off | Round the tip. |
| Rounded Tip Height | number | 0 … 100000 | 16.6667 | The height of the rounded part. |

#### Connector {#plugin-connector}

Class `Connector` · category Default · Legacy and Modern.

A line drawn between two other containers, from a connection point on each (left, centre, right … of their bounding boxes); it follows them when they move.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Container 1 | container |  |  | The container the line starts at. |
| Connection Point 1 By X Axis | choice | Min, Center, Max, CenterBB, Origin | Center | Where the line starts on container 1 across x. Min: its left edge; Center and CenterBB: the middle of its bounding box; Max: its right edge; Origin: its origin. |
| Connection Point 1 By Y Axis | choice | Min, Center, Max, CenterBB, Origin | Center | Where the line starts on container 1 along y. Min: its bottom edge; Center and CenterBB: the middle of its bounding box; Max: its top edge; Origin: its origin. |
| Connection Point 1 By Z Axis | choice | Min, Center, Max, CenterBB, Origin | Center | Where the line starts on container 1 in depth. Min: its back; Center and CenterBB: the middle of its bounding box; Max: its front; Origin: its origin. |
| Container 2 | container |  |  | The container the line ends at. |
| Connection Point 2 By X Axis | choice | Min, Center, Max, CenterBB, Origin | Center | Where the line ends on container 2 across x. Min: its left edge; Center and CenterBB: the middle of its bounding box; Max: its right edge; Origin: its origin. |
| Connection Point 2 By Y Axis | choice | Min, Center, Max, CenterBB, Origin | Center | Where the line ends on container 2 along y. Min: its bottom edge; Center and CenterBB: the middle of its bounding box; Max: its top edge; Origin: its origin. |
| Connection Point 2 By Z Axis | choice | Min, Center, Max, CenterBB, Origin | Center | Where the line ends on container 2 in depth. Min: its back; Center and CenterBB: the middle of its bounding box; Max: its front; Origin: its origin. |
| Line Width | number | 0 … 10000000 | 1 | The width of the line. |
| Drawing Mode | choice | Line, Mesh, Viz Engine Renderer | Line | How the line is built. Line: one flat band; the other two choices: a flat band made of several pieces, which looks the same. |
| Line Color | color |  | #FFFFFF | The colour of the line. |
| Border Thickness | number | 0 … 10000000 | 0 | The width of the border around the line. |
| Border Color | color |  | #FFFFFF | The colour of the border. |
| Line Orientation | choice | XY, XZ, YZ | XY | The plane the flat line lies in (XY faces the camera; XZ lies flat; YZ stands sideways). |

#### Cube {#plugin-cube}

Class `Cube` · category Default · Legacy and Modern.

A box with optional rounded or bevelled edges; each face can be switched off.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Size X | number | 0 … 100000 | 100 | The width. |
| Size Y | number | -100000 … 100000 | 100 | The height. |
| Size Z | number | 0 … 100000 | 100 | The depth. |
| Center Y | choice | Center, Bottom, Top | Center | Where the cube's origin is vertically. |
| Tesselation | integer | 1 … 100 | 1 | Number of subdivisions: more gives a smoother, heavier shape. |
| Adaptive Tesselation | on/off |  | off | Fewer subdivisions on flat faces. |
| Bevel | number | 0 … 50000 | 0 | The size of the bevel on the edges. |
| Rounded Bevel | on/off |  | off | Round the bevel instead of cutting it flat. |
| Show Top | on/off |  | on | Draw the top face. |
| Show Bottom | on/off |  | on | Draw the bottom face. |
| Show Front | on/off |  | on | Draw the front face. |
| Show Back | on/off |  | on | Draw the back face. |
| Show Left | on/off |  | on | Draw the left face. |
| Show Right | on/off |  | on | Draw the right face. |
| Show Size 0 | on/off |  | on | Draw the cube even when a size is 0. |

#### Cycloid {#plugin-cycloid}

Class `Cycloid` · category Default · Legacy and Modern.

The outline of an epicycloid or hypocycloid (a flower-like curve), optionally with a hole.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Shape | choice | EpiCycloid, HypoCycloid | HypoCycloid | The shape the elements are placed on. |
| Corners | integer | 3 … 300 | 80 | Number of corners (segments) of the curved edges. |
| Hole | on/off |  | off | The size of the hole in the middle (0: none). |
| Radius | integer | 1 … 49 | 1 | The radius. |
| Factor Outer | number | 0 … 100 | 0 | The shape of the outer curve's petals: 0 gives sharp tips, higher values round them off. |
| Factor Inner | number | 0 … 100 | 0 | The shape of the petals of the inner edge around the hole, like Factor Outer. |
| Petals | integer | 1 … 100 | 3 | The number of petals. |
| Slice | number | 0 … 720 | 0 | How much of the curve is drawn: 0 and 360 or more draw all of it, 180 draws nothing, with part of the curve in between. |

#### Cyclotron {#plugin-cyc}

Class `Cyc` · category Default · Legacy and Modern.

A virtual-studio cyclorama: a back wall with rounded corners into the floor and the side walls, with a test pattern texture option.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Type | choice | Back Wall, One Corner, Two Corner, TestPattern | Back Wall | The layout. Back Wall: one backdrop curving into the floor; One Corner: two walls meeting at an angle; Two Corner: a back wall with an angled wall at each end; TestPattern: a flat test grid. |
| X | number | -50000 … 50000 | 0 | The x coordinate. |
| Y | number | -50000 … 50000 | 0 | The y coordinate. |
| Z | number | -50000 … 50000 | 0 | The z coordinate. |
| Height | number | 1 … 50000 | 200 | The height. |
| CoCycHeight | number | 1 … 50000 | 100 | How much higher the outer extension is than the inner backdrop. |
| ExtAngleAdd | number | -180 … 180 | 0 | Kept for scene compatibility; has no effect. |
| ExtDistAdd | number | 1 … 50000 | 100 | How far the outer extension reaches beyond the ends of the inner walls. |
| ExtDepthDist | number | 1 … 50000 | 1 | How much deeper the outer extension is than the inner backdrop (Back Wall). |
| R | number | -180 … 180 | 0 | Kept for scene compatibility; has no effect. |
| Overlap | number | 0 … 200 | 0 | The smallest distance by which the outer extension goes past the inner backdrop (Back Wall); with Two Corner, how far its back wall sits behind the inner one. |
| cycWidth | number | 0 … 50000 | 200 | The width of the backdrop (Back Wall). |
| cycDepth | number | 0 … 50000 | 200 | The depth of the floor in front of the backdrop (Back Wall). |
| cycSideOne | number | 0 … 50000 | 200 | The length of the first wall (One Corner), or of the left corner wall (Two Corner). |
| cycSideTwo | number | 0 … 50000 | 200 | The length of the second wall (One Corner), or of the right corner wall (Two Corner). |
| openingAngle | number | -180 … 180 | 90 | The angle between the two walls (One Corner). |
| Direction | choice | Left, Right | Left | The direction or order in which the effect runs. |
| Ground | choice | Straight, Round, Quad | Straight | How the floor meets the walls (One Corner). Straight: a plain corner; Round: a rounded joint along the wall feet; Quad: a simple flat floor piece. |
| openingAngleLeft | number | -180 … 180 | 90 | The angle of the left corner wall to the back wall (Two Corner). |
| openingAngleRight | number | -180 … 180 | 90 | The angle of the right corner wall to the back wall (Two Corner). |
| backWidth | number | 0 … 50000 | 200 | The width of the back wall (Two Corner). |
| extraLeft | number | 0 … 50000 | 0 | The length of an extra wall piece added to the left of the outer extension (Two Corner). |
| extraDepth | number | 0 … 50000 | 0 | Makes the outer extension deeper by this amount (Two Corner). |
| extraRight | number | 0 … 50000 | 0 | The length of an extra wall piece added to the right of the outer extension (Two Corner). |
| wallLeft | number | 0 … 50000 | 200 | The length of the straight wall piece at the left end of the back wall (Two Corner). |
| wallRight | number | 0 … 50000 | 0 | The length of the straight wall piece at the right end of the back wall (Two Corner). |
| extraFloor | on/off |  | on | Draw the floor under the walls (Two Corner). |
| sideLock | on/off |  | on | Kept for scene compatibility; has no effect. |
| DrawCyc | on/off |  | on | Draw the inner backdrop. |
| DrawCoCyc | on/off |  | on | Draw the outer extension around the backdrop. |
| Generate Now | button |  |  | Kept for scene compatibility; has no effect. |

#### Cylinder {#plugin-cylinder}

Class `Cylinder` · category Default · Legacy and Modern.

A cylinder or tube: open on a part of its circumference (Angle), with a hole, bevels and optional top and bottom.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Height | number | -100000 … 100000 | 100 | The height. |
| Diameter | number | 0 … 100000 | 100 | The diameter. |
| Rotation | number | 0 … 360 | 0 | Where the drawn part starts, in degrees. |
| Angle | number | 0 … 360 | 360 | How much of the circumference is drawn, in degrees. |
| Corners | integer | 3 … 200 | 80 | Number of corners (segments) of the curved edges. |
| Hole | number | 0 … 100000 | 0 | The diameter of the hole, in percent. |
| Center | choice | Center, Bottom, Top | Center | Where the shape's origin is. |
| Bevel | number | 0 … 50000 | 0 | The size of the bevel on the edges. |
| Inner Bevel | on/off |  | on | The size of the bevel on the inner edges. |
| Show Top | on/off |  | on | Draw the top face. |
| Show Bottom | on/off |  | on | Draw the bottom face. |
| Show Size 0 | on/off |  | on | Draw the shape even when its height is 0. |

#### Cylinder 3 {#plugin-cylinder3}

Class `Cylinder3` · category Default · Legacy and Modern.

A cylinder like Cylinder, with more control over the opening and the inner bevel.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Height | number | -100000 … 100000 | 100 | The height. |
| Diameter | number | 0 … 100000 | 100 | The diameter. |
| Rotation | number | 0 … 360 | 0 | Where the drawn part starts, in degrees. |
| Angle | number | 0 … 360 | 360 | How much of the circumference is drawn, in degrees. |
| Opening Mode | choice | CW, CCW, Center | CCW | How the open part is closed. |
| Corners | integer | 3 … 200 | 80 | Number of corners (segments) of the curved edges. |
| Hole | number | 0 … 100000 | 0 | The size of the hole in the middle (0: none). |
| Center | choice | Center, Bottom, Top | Center | Where the shape's origin is. |
| Bevel | number | 0 … 50000 | 0 | The size of the bevel on the edges. |
| Inner Bevel | on/off |  | on | The size of the bevel on the inner edges. |
| Show Top | on/off |  | on | Draw the top face. |
| Show Bottom | on/off |  | on | Draw the bottom face. |
| Show Size 0 | on/off |  | on | Draw the shape even when its height is 0. |
| Show inner bevel | on/off |  | on | Draw the bevel of the inner edge. |
| Show outer bevel | on/off |  | on | Draw the bevel of the outer edge. |
| Show caps | on/off |  | on | Close the open part of the circumference. |
| Static texture | on/off |  | on | Keep the texture in place when Angle changes. |
| Texture anchor | choice | Left, Right | Right | The side the texture is fixed to (with Static texture). |

#### Displace {#plugin-displacementmap}

Class `DisplacementMap` · category Default · Legacy and Modern.

A grid whose height comes from the brightness of an image (a height field).

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Detail | integer | 1 … 10000 | 10 | The number of grid cells. |
| Image | image |  |  | The image that gives the heights. |
| X-Size | number | 0 … 100000 | 150 | The width of the grid. |
| Y-Size | number | 0 … 100000 | 150 | The height of the grid. |
| Height | number | -100000 … 100000 | 10 | The height of white. |
| Texture X Offset % | number | -100000 … 100000 | 0 | Where across the image the grid starts reading heights, in percent of the image width. |
| Texture Y Offset % | number | -100000 … 100000 | 0 | Where down the image the grid starts reading heights, in percent of the image height. |
| Texture X Width % | number | -100000 … 100000 | 100 | How much of the image width the grid reads, in percent. |
| Texture Y Width % | number | -100000 … 100000 | 100 | How much of the image height the grid reads, in percent. |
| Patch Mode | choice | Triangle Strip, Optimized Quads | Triangle Strip | How the grid is built. Triangle Strip: one strip per column; Optimized Quads: separate triangles, merged into one quad when the grid is flat. |
| Inverse | choice | Normal, Inverse | Normal | Normal: bright parts are high; Inverse: dark parts are high. |
| Texture Coordinates | choice | Repeat, Clamp | Repeat | What happens past the edge of the image. Repeat: the image repeats; Clamp: the edge pixels are used. |
| Texel Precision | choice | Texel, Subtexel | Subtexel | Texel: each point takes one pixel; Subtexel: blends between neighbouring pixels for smoother heights. |
| Smooth | integer | 1 … 4 | 1 | Averages this many pixels in each direction for each point, smoothing the heights. |
| Texture Coordinates | choice | None, Full, Part | None | The texture coordinates of the grid. None: none; Full: the texture covers the whole grid; Part: the texture follows the part of the image that is read. |

#### Eclipse {#plugin-eclipse}

Class `Eclipse` · category Default · Legacy and Modern.

An elliptic ring or ring sector whose hole can be moved off centre.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Corners | integer | 3 … 1000 | 150 | Number of corners (segments) of the curved edges. |
| Inner Radius 1 | number | 0 … 10000 | 25 | The horizontal radius of the hole. |
| Inner Radius 2 | number | 0 … 10000 | 25 | The vertical radius of the hole. |
| Outer Radius 1 | number | 0 … 10000 | 50 | The horizontal radius of the outer edge. |
| Outer Radius 2 | number | 0 … 10000 | 50 | The vertical radius of the outer edge. |
| Hole Offset X | number | -1000 … 10000 | 0 | Moves the hole sideways (a positive value moves it to the left). |
| Hole Offset Y | number | -1000 … 10000 | 0 | Moves the hole up or down (a positive value moves it down). |
| Hole Offset Z | number | -1000 … 10000 | 0 | Moves the hole in depth, so the ring becomes a funnel. |
| Rotation | number | 0 … 100000000 | 360 | A rotation, in degrees. |
| Angle | number | 0 … 360 | 360 | The angle, in degrees. |
| Create Uniform Normals | on/off |  | on | Make every normal face straight forward, even when the hole is moved in depth. |

#### Fade Rectangle {#plugin-fade-rectangle}

Class `Fade_Rectangle` · category Default · Legacy and Modern.

A rectangle whose borders fade to transparent; the fade width can be set per direction.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Tesselation | integer | 1 … 25 | 10 | Number of subdivisions: more gives a smoother, heavier shape. |
| Width | number | 0 … 10000000 | 100 | The width. |
| Height | number | 0 … 10000000 | 100 | The height. |
| Lock Blend | choice | Locked Blend, Single Blend | Locked Blend | Use Blend Range for both directions. |
| Blend Range | number | 0 … 10000000 | 5 | The width of the fading border. |
| Blend Range X | number | 0 … 10000000 | 5 | The width of the fading border left and right. |
| Blend Range Y | number | 0 … 10000000 | 5 | The width of the fading border top and bottom. |
| Blend Factor | number | 1 … 100 | 5 | How fast the border fades. |
| Color | color |  | #FFFFFF | The colour the rectangle fades with. |
| Mode | choice | XY, XZ, YZ | XY | How the shape is drawn. |

#### Filecard {#plugin-filecard}

Class `Filecard` · category Default · Legacy and Modern.

A card with a tab, like an index card.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Width | number | 0 … 1000 | 100 | The width. |
| Height | number | 0 … 1000 | 100 | The height. |
| Tab Position X | number | 0 … 100 | 80 | Where the tab is along the edge. |
| Tab Position Y | number | 0 … 100 | 80 | Where the tab starts on the side: the height of the lower part of the card, in percent of the card height. |
| Tab Angle | number | 0 … 90 | 45 | The slope of the step between the lower part and the tab. |
| Bevel | number | 0 … 50 | 10 | The size of the bevel on the edges. |
| Tesselation | integer | 1 … 100 | 20 | Number of subdivisions: more gives a smoother, heavier shape. |

#### Graph {#plugin-graph}

Class `Graph` · category Default · Legacy and Modern.

A line through up to 50 points (x, y), optionally extruded to a 3D band; Start and End draw only a part of it (for animation).

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Width | number | 0 … 1000 | 200 | The width. |
| Height | number | 0 … 1000 | 100 | The height. |
| Start | number | 0 … 1000 | 0 | Where the drawn part begins, in percent. |
| End | number | 0 … 1000 | 100 | Where the drawn part ends, in percent. |
| Line width | number | 1 … 100 | 3 | The width of the line. |
| 1st/last segment interpolation | on/off |  | on | Kept for scene compatibility; has no effect. |
| 3D | on/off |  | off | Extrude the line. |
| Extrusion Depth | number | 0 … 99999 | 1 | The depth of the extrusion. |
| Add Backside | on/off |  | on | Kept for scene compatibility; has no effect. |
| Use Vertexcolor | on/off |  | off | Kept for scene compatibility; has no effect. |
| Line Color | color |  | #FFFFFF | Kept for scene compatibility; has no effect. |
| X0 … X49 | number | 0 … 9999 | 0 | The x coordinate. |
| Y0 … Y49 | number | -9999 … 9999 | 0 | The y coordinate. |

#### Graph 2D {#plugin-graph2d}

Class `Graph2d` · category Default · Legacy and Modern.

A graph of values read from a data file, as lines or bars.

*In OBC:* Stored only: OBC has no data source for it, so it draws nothing.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Channel | integer | 1 … 999 | 1 | The number of the data channel the values come from (Use Channel). |
| Use | choice | Channel, Remote | Channel | Where the values come from: a numbered data channel, or a remote source. |
| Max (%) | number | 0 … 100 | 100 | How much of the graph is drawn, in percent. |
| 3D | on/off |  | off | Give the graph depth. |
|   ↳ Show Back | on/off |  | off | Draw the back of the 3D graph too. |
| Type | choice | Graph, Line, Bars | Graph | How the values are drawn. Graph: a filled graph; Line: a line; Bars: one bar per value. |
|   ↳ Constant Width | on/off |  | off | Keep the line equally thick everywhere (Line). |
|   ↳ Line Width (%) | integer | 0 … 100 | 5 | The width of the line, in percent (Line). |
|   ↳ Line Width (%) | number | 0 … 100 | 1 | The width of the line with Constant Width, in percent. |
|   ↳ Bar Width (%) | integer | 0 … 100 | 70 | The width of a bar, in percent of the space for one value (Bars). |
|   ↳ Bar Type | choice | Box, Cylinder | Box | The shape of the bars: boxes or cylinders. |
|   ↳ Bar Animation | choice | One By One, All Together | One By One | How the bars grow: one after another, or all together. |
|   ↳ Reduction (%) | integer | 0 … 100 | 0 | Leaves out this percentage of the points to make the graph simpler. |
|   ↳ Minimum Points | integer | 2 … 1000 | 25 | The fewest points kept when points are left out. |
| Use Colors | on/off |  | off | Colour the graph by its values. |
|   ↳ Color According to | choice | Value, Gradient | Value | How the colours are chosen: by the value (Positive and Negative), or as a gradient. |
|   ↳ Value Offset | number | -999999 … 999999 | 0 | The value that separates the Positive colour from the Negative colour. |
|   ↳ Positve | color |  | #FFFFFF | The colour of values above Value Offset. |
|   ↳ Negative | color |  | #FFFFFF | The colour of values below Value Offset. |
| Show Frame | on/off |  | off | Draw a frame around the graph. |
| Aspect Ratio | number | 0.01 … 99 | 1 | The ratio of the graph's width to its height. |
| Refresh Data File | button |  |  | Reads the data file again. |

#### Icosahedron {#plugin-icosahedron}

Class `Icosahedron` · category Default · Legacy and Modern.

A subdivided icosahedron, flat-faceted or rounded to a sphere.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Smooth | on/off |  | on | Smooth (sphere-like) shading. |
| Depth | integer | 0 … 4 | 0 | How often the faces are subdivided. |
| Tesselation | choice | High, Middle, Low | Low | Number of subdivisions: more gives a smoother, heavier shape. |

#### Multi Panel {#plugin-multipanel}

Class `MultiPanel` · category Default · Legacy and Modern.

A video-wall panel that can be bent around a vertical axis; the texture can be cropped per side.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Mode | choice | Geometry, Segment | Geometry | How the shape is drawn. |
| Width | number | 0 … 1000000 | 100 | The width. |
| Height | number | -500000 … 500000 | 100 | The height. |
| Angle | number | -90 … 90 | 0 | How much the panel bends. |
| Segments | integer | 1 … 360 | 3 | The subdivisions across. |
| Bottom UV | number | 0 … 10 | 0 | The texture coordinate at the bottom edge of the panel. |
| Top UV | number | 0 … 10 | 1 | The texture coordinate at the top edge of the panel. |
| Left UV | number | 0 … 10 | 0 | The texture coordinate at the left edge of the panel. |
| Right UV | number | 0 … 10 | 1 | The texture coordinate at the right edge of the panel. |
| UV Rotation | number | -180 … 180 | 0 | Turns the texture on the panel by this angle, around the middle of the shown part. |

#### Noggi {#plugin-noggi}

Class `Noggi` · category Default · Legacy and Modern.

A rectangle with separately bevelled or rounded corners, which can be sheared, cropped and drawn as an area or an outline. One of the most used geometries for boxes and panels.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Width | number | ≥ 0 | 100 | The width. |
| Height | number | ≥ 0 | 100 | The height. |
| Bevel (top/right) | number | 0 … 1000 | 10 | The rounding of the top-right corner. |
| Bevel (top/left) | number | 0 … 1000 | 10 | The rounding of the top-left corner. |
| Bevel (bottom/left) | number | 0 … 1000 | 10 | The rounding of the bottom-left corner. |
| Bevel (bottom/right) | number | 0 … 1000 | 10 | The rounding of the bottom-right corner. |
| Stretch | number | -100 … 100 | 10 | Shears the rectangle sideways (a parallelogram). |
| Horizontal Alignment | choice | Left, Center, Right | Center | Where the shape is put horizontally relative to the container's origin. |
| Vertical Alignment | choice | Bottom, Middle, Top | Middle | Where the shape is put vertically relative to the container's origin. |
| Geometry Type | choice | Area, Outline | Area | Area (filled) or outline. |
| Inner Outline | choice | None, Clockwise, Counterclockwise | None | Where an outline goes: centred, inside clockwise or counterclockwise. |
| Outline Width | number | 0 … 100 | 1 | The width of the outline. |
| Edge Points | integer | 0 … 100 | 10 | Points per rounded corner. |
| Crop | on/off |  | off | Cut the shape at the four crop faces. |
| Left Crop Face | number | -5000 … 5000 | -50 | The left cutting line. |
| Right Crop Face | number | -5000 … 5000 | 50 | The right cutting line. |
| Bottom Crop Face | number | -5000 … 5000 | -50 | The bottom cutting line. |
| Top Crop Face | number | -5000 … 5000 | 50 | The top cutting line. |

#### Pointer {#plugin-pointer}

Class `Pointer` · category Default · Legacy and Modern.

A flat line from point 1 to point 2 with a cap at each end (an arrow head or a circle), like a callout pointer.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Point 1 x | number | -1000 … 1000 | 100 | The start, x. |
| Point 1 y | number | -1000 … 1000 | 0 | The start, y. |
| Point 2 x | number | -1000 … 1000 | 150 | The end, x. |
| Point 2 y | number | -1000 … 1000 | 50 | The end, y. |
| Width | number | 1 … 50 | 2 | The width. |
| Cap Style Begin | choice | Flat, Circle, Arrow | Circle | The cap at the start. |
| Cap Style End | choice | Flat, Circle, Arrow | Arrow | The cap at the end. |
| Arrow Length | number | 1 … 100 | 15 | The length of an arrow cap. |
| Arrow Width | number | 1 … 100 | 6 | The width of an arrow cap. |
| Circle Radius | number | 1 … 100 | 4 | The radius of a circle cap. |
| Circle Segments | integer | 3 … 100 | 20 | The segments of a circle cap. |
| Joint Style | choice | Round, Miter | Round | Round or mitred corners. |

#### Polygon {#plugin-polygon}

Class `POLYGON` · category Default · Legacy and Modern.

A polygon geometry kept for compatibility with scenes that have one.

*In OBC:* A new instance draws nothing.

No parameters.

#### Rectangle {#plugin-rectangle}

Class `Rectangle` · category Default · Legacy and Modern.

A rectangle with optional rounded corners and a colour per corner (vertex colours).

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Tesselation | integer | 1 … 100 | 1 | Number of subdivisions: more gives a smoother, heavier shape. |
| Bevel | number | 0 … 50000 | 0 | The size of the bevel on the edges. |
| Width | number | 0 … 100000 | 100 | The width. |
| Height | number | 0 … 100000 | 100 | The height. |
| Corners | integer | 0 … 100 | 20 | Number of corners (segments) of the curved edges. |
| Use Vertexcolors | on/off |  | off | Colour each corner with its own colour. |
| UpperLeft | color |  | #FFFFFF | The colour of the upper-left corner. |
| LowerLeft | color |  | #FFFFFF | The colour of the lower-left corner. |
| UpperRight | color |  | #FFFFFF | The colour of the upper-right corner. |
| LowerRight | color |  | #FFFFFF | The colour of the lower-right corner. |
| Mode | choice | XY, XZ, YZ | XY | How the shape is drawn. |

#### Ring {#plugin-ring}

Class `Ring` · category Default · Legacy and Modern.

A flat ring or ring sector (an arc band).

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Corners | integer | 3 … 1000 | 80 | Number of corners (segments) of the curved edges. |
| Inner Radius | number | 0 … 1000000 | 25 | The radius of the hole. |
| Outer Radius | number | 0 … 1000000 | 50 | The outer radius. |
| Rotation | number | -100000000 … 100000000 | 0 | Where the drawn part starts, in degrees. |
| Angle | number | 0 … 360 | 360 | How much of the ring is drawn, in degrees. |
| Mode | choice | XY, XZ, YZ | XY | How the shape is drawn. |

#### Roll {#plugin-roll}

Class `Roll` · category Default · Legacy and Modern.

A sheet that rolls up (or is wiped away) along a direction, driven by Time.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Size X | integer | 1 … 2000 | 400 | The width of the sheet. |
| Size Y | integer | 1 … 2000 | 225 | The height of the sheet. |
| Tesselation | integer | 10 … 500 | 60 | Number of subdivisions: more gives a smoother, heavier shape. |
| Angle | number | -10000 … 10000 | 0 | The angle, in degrees. |
| Diameter | number | 1 … 200 | 10 | The diameter of the roll. |
| Helix factor | number | 0 … 500 | 80 | How much the roll tightens with each turn, so that it winds as a spiral (Cigar roll); 0 keeps the same diameter. |
| Drawing | choice | Segments, Mesh | Segments | How the sheet is subdivided. Segments: one band per step across the roll direction; Mesh: the bands are also split along the roll. |
| Style | choice | Cigar roll, Wipe | Cigar roll | Cigar roll: the sheet rolls up into a tube; Wipe: the sheet turns over once and lies flat again on top of itself. |
| Outline | on/off |  | off | Kept for scene compatibility; has no effect. |
| Time | number | 0 … 1000 | 0 | How far the sheet is rolled; animate it. |

#### Sphere {#plugin-sphere}

Class `Sphere` · category Default · Legacy and Modern.

A sphere, optionally open (a part of it).

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Tesselation | integer | 3 … 360 | 40 | Number of subdivisions: more gives a smoother, heavier shape. |
| Rotation | number | 0 … 360 | 0 | Turns the sphere around its axis, in degrees. |
| Open Angle | number | 0 … 360 | 0 | How much of the sphere is left open, in degrees. |
| Texture | choice | Absolute, Relative, Centred | Absolute | How the texture is mapped. |

#### Spline Path {#plugin-splinepath}

Class `SplinePath` · category Default · Legacy and Modern.

A tube or flat band along a path of editable nodes, with an optional arrow head.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Node | integer | ≥ -1 | -1 | The node the X, Y, Z fields edit. |
| X | number |  | 0 | The x coordinate. |
| Y | number |  | 0 | The y coordinate. |
| Z | number |  | 0 | The z coordinate. |
| Length | number | ≥ 0 | 0 | The length. |
| Width | number | ≥ 10 | 10 | The width. |
| Threshold | number | ≥ 10 | 10 | The limit at which it acts. |
| Add | button |  |  | Adds a node. |
| Move | button |  |  | Moves the node to X, Y, Z. |
| Remove | button |  |  | Removes the node. |
| Clear | button |  |  | Removes every node. |
| Mode | choice | Tube, Band XY, Band XZ, Band YZ | Tube | How the shape is drawn. |
| Arrow | on/off |  | off | Put an arrow head at the end of the path. |
| Arrow Length | number | ≥ 20 | 20 | The length of the arrow head. |
| Arrow Width | number | ≥ 20 | 20 | The width of the arrow head. |
| Texture Stretching Mode | choice | Width+Length, Width, - | Width+Length | How the texture runs along the path. Width+Length: stretched once over the drawn length; Width: repeated every Width units; -: not spread along the path. |

#### Spline Strip {#plugin-splinestrip}

Class `SplineStrip` · category Default · Legacy.

A shape swept along stored nodes, with markers at the nodes.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Path Node Index | integer | 0 … 10000 | 0 | The number of the node Move Node changes, counted from 0; it reads back as the number of nodes. |
| X | number | -100000 … 100000 | 0 | The x coordinate. |
| Y | number | -100000 … 100000 | 0 | The y coordinate. |
| Z | number | -100000 … 100000 | 0 | The z coordinate. |
| TC | integer | 0 … 1073741823 | 0 | The time code stored with a node that is added or moved. |
| Add Node | button |  |  | Adds a node at X, Y, Z. |
| Move Node | button |  |  | Moves the selected node. |
| Remove Node | button |  |  | Removes the selected node. |
| Interactive Mode | on/off |  | off | Kept for scene compatibility; has no effect. |
| Interactive Orientation | choice | World, Local, View | World | Kept for scene compatibility; has no effect. |
| Node Size | number | 0 … 1000 | 1 | Kept for scene compatibility; has no effect. |
| Storage | text |  |  | The list of nodes as text: x y z and a time code per node, each ending with \#. |
| Clear Storage | button |  |  | Removes every node. |
| Use Time Code | on/off |  | off | Kept for scene compatibility; has no effect. |
| TC Current | integer | 0 … 1073741823 | 0 | Kept for scene compatibility; has no effect. |
| TC Start | integer | 0 … 1073741823 | 0 | Kept for scene compatibility; has no effect. |
| TC Reference | integer | 0 … 1073741823 | 0 | Kept for scene compatibility; has no effect. |
| Path Steps | integer | 2 … 10000 | 50 | The number of steps the drawn part of the path is divided into. |
| Use Threshold | on/off |  | off | Kept for scene compatibility; has no effect. |
| Threshold | number | 0 … 100000 | 1 | The limit at which it acts. |
| Path Start | number | 0 … 100000 | 0 | Where along the path the strip begins, as a distance from the first node. |
| Path Length | number | 0 … 100000 | 500 | How long the drawn part of the path is; 0 draws to the end. |
| Path Alignment | choice | Free, Topography | Free | Kept for scene compatibility; has no effect. |
| Surface Offset | number | -100000 … 100000 | 0 | Kept for scene compatibility; has no effect. |
| Use Surface Normal | on/off |  | off | Kept for scene compatibility; has no effect. |
| Show Path | on/off |  | on | Kept for scene compatibility; has no effect. |
| Shape Type | choice | Static, Organic | Static | Static: the shape keeps its size; Organic: its size swells and shrinks in waves along the path. |
| Shape | choice | Line, Circle, Rectangle | Line | The shape the elements are placed on. |
| Shape Width | number | 0 … 100000 | 5 | The width of the shape swept along the path. |
| Shape Height | number | 0 … 100000 | 5 | The height of the shape swept along the path (tube and box shapes). |
| Shape Tessellation | integer | 0 … 100 | 0 | The number of sides of the round shape (0: eight). |
| Shape Rotation | number | 0 … 360 | 0 | Turns the shape around the path, in degrees. |
| Shape Orientation | choice | Free, XZ, YZ, YX | Free | Which way is up for the shape: Free takes it from the path; XZ, YZ and YX keep it fixed to one axis. |
| Translate Vertices To Terrain | on/off |  | off | Kept for scene compatibility; has no effect. |
| Flip Normals | on/off |  | off | Turn the normals the other way round (the inside lit instead of the outside). |
| Backface Culling | on/off |  | off | Kept for scene compatibility; has no effect. |
| Organic Amplitude | number | 0 … 100 | 70 | How much the size changes in the Organic waves, in percent. |
| Organic Speed | number | -100000 … 100000 | 10 | Shifts the Organic waves along the path; animate it to make them travel. |
| Organic Period's Length | number | 0 … 100000 | 20 | The length of one Organic wave along the path. |
| Termination | choice | None, Beginning, End, Both | None | Close the strip with a cap at the beginning, the end or both. |
| Arrow | choice | None, Beginning, End, Both | None | Put an arrow head at the beginning, the end or both. |
| Object Width | number | 0 … 100000 | 10 | The width of the caps and arrow heads (at least 5). |
| Object Height | number | 0 … 100000 | 10 | Kept for scene compatibility; has no effect. |
| Object Length | number | 0 … 100000 | 10 | The length of the caps and arrow heads; it always reads back as -0.001, so they lie flat at the ends. |
| Object Tessellation | integer | 0 … 50 | 0 | The number of sides of the caps and arrow heads (0: eight). |
| Generate Texture Coordinates | on/off |  | off | Kept for scene compatibility; has no effect. |
| Stretch Texture to Path Length | on/off |  | on | Stretch the texture once over the drawn length; off, it repeats every Shape Width. |
| Regular Sampling | choice | None, Y, X | None | Kept for scene compatibility; has no effect. |
| Draw Mode | choice | Fill, Wire | Fill | Kept for scene compatibility; has no effect. |
| Buffer Geometry | on/off |  | off | Kept for scene compatibility; has no effect. |
| Color | color |  | #FF0000 | The colour. |
| Child Distance | number | 0 … 100000 | 10 | Kept for scene compatibility; has no effect. |
| Rotate Child | on/off |  | off | Kept for scene compatibility; has no effect. |
| Interpolation | number | 0.01 … 1 | 0.01 | Kept for scene compatibility; has no effect. |

#### Spring {#plugin-spring}

Class `Spring` · category Default · Legacy and Modern.

A helical tube (a spring) with caps.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Tesselation | integer | 3 … 200 | 20 | Number of subdivisions: more gives a smoother, heavier shape. |
| Corners | integer | 3 … 200 | 70 | Number of corners (segments) of the curved edges. |
| Turns | number | 0 … 100 | 3 | The number of turns. |
| Gradient | number | -100000 … 100000 | 30 | The rise per turn. |
| Diameter torus | number | 0 … 100000 | 100 | The diameter of the coil. |
| Diameter cross section | number | 0 … 100000 | 20 | The thickness of the tube. |
| Show Bottom | on/off |  | on | Draw the bottom face. |
| Show Top | on/off |  | on | Draw the top face. |
| Center | choice | Center, Bottom, Top | Bottom | Where the shape's origin is. |

#### Star {#plugin-star}

Class `Star` · category Default · Legacy and Modern.

A star with a number of tips, optionally with a star-shaped hole.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Corners/Tips | integer | 3 … 300 | 5 | The number of tips. |
| Star Radius | integer | 1 … 10000 | 50 | The outer radius. |
| Star Inner Radius Factor | number | 0.01 … 100 | 2 | The inner radius, as a factor of the outer one. |
| Hole | on/off |  | off | The size of the hole in the middle (0: none). |
| Hole Radius | integer | 1 … 10000 | 25 | The outer radius of the star-shaped hole (with Hole). |
| Hole Inner Radius Factor | number | 0.01 … 100 | 2 | The inner radius of the hole, as a factor of its outer radius: the hole's radius divided by this value. |

#### Torus {#plugin-torus}

Class `Torus` · category Default · Legacy and Modern.

A torus (a ring-shaped tube).

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Tesselation | integer | 3 … 200 | 20 | Number of subdivisions: more gives a smoother, heavier shape. |
| Corners | integer | 3 … 200 | 80 | Number of corners (segments) of the curved edges. |
| Radius | number | 0 … 100000 | 100 | The radius. |
| Radius cross section | number | 0 … 100000 | 30 | The radius of the tube. |

#### Triangle {#plugin-triangle}

Class `Triangle` · category Default · Legacy and Modern.

A triangle given by its three corners, with an optional colour per corner.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| X1 … X3 | number | -100000 … 100000 | -50 | The x coordinate. |
| Y1 … Y3 | number | -100000 … 100000 | -50 | The y coordinate. |
| X1 = X2 … X2 = X3 | on/off |  | off | Keep corner 1 and 2 on the same x. |
| Y1 = Y2 … Y2 = Y3 | on/off |  | off | One for each of 3 entries. |
| Use Vertexcolors | on/off |  | off | Colour each corner with its own colour. |
| Color 1 … Color 3 | color |  | #FFFFFF | The colour. |

#### Wall {#plugin-wall}

Class `Wall` · category Default · Legacy and Modern.

A vertical strip along an elliptic arc, like a curved wall.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Height | number | -100000 … 100000 | 80 | The height. |
| Width | number | 0 … 100000 | 100 | The width. |
| Depth | number | 0 … 100000 | 50 | The depth. |
| Angle | number | 0 … 180 | 133 | The angle, in degrees. |
| Corners | integer | 3 … 200 | 80 | Number of corners (segments) of the curved edges. |
| Center | choice | Center, Bottom, Top | Bottom | Where the shape's origin is. |
| Front | on/off |  | off | Bend the wall toward the front instead of the back. |

#### Wave {#plugin-wave}

Class `Wave` · category Default · Legacy and Modern.

A grid moved by a wave, or by an envelope like a flag in the wind.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| size x | integer | 1 … 2048 | 400 | The width of the grid. |
| size y | integer | 1 … 2048 | 300 | The height of the grid. |
| tesselation | number | 1 … 100 | 40 | How finely the grid is subdivided; more gives a smoother wave. |
| geometry type | choice | Circular, Linear | Circular | Circular: the wave spreads in rings around the reference point; Linear: it runs in straight fronts out from a line through the reference point. |
| amplitude | number | 0 … 200 | 15 | The height of the wave. |
| length | number | 1 … 100 | 20 | The length of one wave. |
| offset | number | -20000 … 20000 | 0 | Moves the wave along; animate it. |
| strech x (wave mode) | number | 0.01 … 1000 | 100 | Stretches the wave across, in percent. |
| strech y (wave mode) | number | 0.01 … 1000 | 100 | Stretches the wave up and down, in percent. |
| reference point x | integer | -100000 … 100000 | 0 | The x position of the point the wave starts from. |
| reference point y | integer | -100000 … 100000 | 0 | The y position of the point the wave starts from. |
| angle (flag mode) | number | 0 … 359.999 | 90 | The direction of the straight wave fronts, in degrees (Linear). |
| damping mode | choice | Off, Linear, Log1, Log2 | Off | How the wave dies away with the distance from the reference point. Off: not at all; Linear: evenly; Log1: quickly at first; Log2: slowly at first. |
| damping length | integer | 1 … 10000 | 1024 | The distance at which the damped wave has died away completely. |
| inverse wave form | on/off |  | off | Turn the wave upside down. |
| envelope generator | on/off |  | on | Send one wave packet shaped by the envelopes out from the reference point as time runs; off, an endless wave. |
| view data | on/off |  | off | Kept for scene compatibility; has no effect. |
| eg1 (upper) | text |  | "1 20 50 100 100 20 150 10" | The upper envelope of the wave packet: x y pairs, x the distance behind the front and y the height in percent of the amplitude. |
| eg2 (lower) | text |  | "1 -20 50 -100 100 -20 150 -10" | The lower envelope of the wave packet: x y pairs, x the distance behind the front and y the depth in percent of the amplitude. |
| result | text |  | "10 -10 20 -20" | A table of the wave packet's shape, worked out from the envelopes; for reading only. |
| time | number | 0 … 10000000 | 0 | The time of the wave; animate it to make the wave travel. |
| Reset | button |  |  | Back to the defaults. |
| reinitialize | button |  |  | Kept for scene compatibility; has no effect. |
| debug error message | button |  |  | Kept for scene compatibility; has no effect. |

### Maps {#plugins-geometry-maps}

![The geometry plugins of the category Maps with their default parameters](images/plugins-geometry-maps.png){width=17%}

#### Globe {#plugin-globe}

Class `Globe` · category Maps · Legacy and Modern.

A sphere made for maps: a texture of the world wraps around it, and a region of it can be drawn (west, east, south, north).

*In OBC:* Approximation: the subdivision is close to the original's, not identical.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Radius | number | 0 … 1000000 | 50 | The radius. |
| Tessellation | integer | 3 … 360 | 36 | The number of segments around the globe; there are half as many from south to north. |
| Sub Tessellation | integer | 1 … 16 | 1 | Divides each segment this many times again for a smoother surface. |
| West | number | -180 … 180 | -180 | The west edge (longitude). |
| East | number | -180 … 180 | 180 | The east edge (longitude). |
| South | number | -90 … 90 | -90 | The south edge (latitude). |
| North | number | -90 … 90 | 90 | The north edge (latitude). |

### Primitives {#plugins-geometry-primitives}

![The geometry plugins of the category Primitives with their default parameters](images/plugins-geometry-primitives.png){width=17%}

#### N Quad {#plugin-nquad}

Class `Nquad` · category Primitives · Legacy and Modern.

A tessellated trapezoid: different top and bottom widths, shear, depth, cropping and an optional border.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Tessalation U | integer | 1 … 100 | 1 | The subdivisions across. |
| Tessalation V | integer | 1 … 100 | 1 | The subdivisions down. |
| Orientation | choice | Top-Bottom, Left-Right | Top-Bottom | Top-Bottom: the two widths are the top and bottom edges; Left-Right: they are the left and right edges. |
| Top/Left Width | number | 0 … 10000 | 100 | The width of the top (or left) edge. |
| Bottom/Right Width | number | 0 … 10000 | 100 | The width of the bottom (or right) edge. |
| Height/Width | number | -10000 … 10000 | 300 | The height of the shape (its width with Left-Right). |
| Depth | number | -5000 … 5000 | 0 | The depth. |
| Center X | choice | Center, Left, Right | Center | The centre, X. |
| Center Y | choice | Center, Bottom, Top | Center | The centre, Y. |
| Shearing | number | -5000 … 5000 | 0 | Moves the top edge sideways. |
| Image Mapping | choice | Stretch, Tile | Stretch | Stretch: the image covers the shape once; Tile: the image repeats at a fixed size. |
| Crop Top/Left | number | 0 … 100 | 0 | Cuts this percentage off the top (or left) of the shape. |
| Crop Bottom/Right | number | 0 … 100 | 0 | Cuts this percentage off the bottom (or right) of the shape. |
| Border Geometry | on/off |  | off | Draw a border instead of the area. |
| Top Border Width | number | 0 … 1000 | 10 | The width of the border along the top edge (Border Geometry); the sides get the average of both border widths. |
| Bottom Border Width | number | 0 … 1000 | 10 | The width of the border along the bottom edge (Border Geometry); the sides get the average of both border widths. |

### RealFX {#plugins-geometry-realfx}

#### RFxSmoke {#plugin-rfxsmoke}

Class `RFxSmoke` · category RealFX · Legacy.

A particle system: sprites are born on the container at a rate, fly off with a speed and direction, are pulled by gravity, wind and air resistance and change size, colour, alpha and rotation over their life. The RealFX container plugins on the same container (Turbulance, Vortex, Magnet, Lat Long, Collider Target) add motion; a RealFX shader on the container changes how each sprite looks. Each sprite is drawn with the container's material and texture. The simulation runs one step per field (50 per second).

The bounding box of the container follows the particles, every field.

*In OBC:* Approximation: gravity, wind, air resistance, the start direction and the size over the life move and grow exactly as in the original; the turbulence, the opening angles, the spawn shapes and the look of the sprites are close to it. A Spawn Container without an open outline (a closed surface such as a sphere) uses its bounding rectangle.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Number of Particles | integer | 0 … 25000 | 100 | The most particles alive at a time; new ones wait until old ones die. |
| Birth Rate per Second | number | 0 … 10000000 | 30 | How many particles are born per second. |
| Size Birth X | number | 0 … 1000000000 | 5 | The particle's size (half its width) when it is born. |
| Size Death X | number | 0 … 1000000000 | 15 | The particle's size (half its width) at the end of its life. |
| Size Birth Y | number | 0 … 1000000000 | 5 | The particle's half height when it is born (with Size Lock off). |
| Size Death Y | number | 0 … 1000000000 | 15 | The particle's half height at the end of its life (with Size Lock off). |
| Size Lock | on/off |  | on | Keep the particles square: the height follows the width. |
| Rot Start | number | -10000000 … 10000000 | 0 | The particle's rotation in degrees when it is born. |
| Rot Start Spread | number | 0 … 100 | 0 | How much the start rotation varies, in degrees. |
| Rot Change Spread | number | -10000000 … 10000000 | 0 | How far the particle turns over its life, in degrees. |
| Rot Change Spread | number | 0 … 100 | 0 | How much the turn varies between particles, in degrees. |
| Rot Follow Path | on/off |  | off | Turn each particle along its direction of flight. |
| Alpha Curve | text |  | "0.0 1.0 1.0 0.0" | The alpha over the life: pairs of time (0 … 1) and alpha (0 … 1). |
| Color | text |  | "0.0 1.0 1.0 1.0 1.0 1.0 1.0 1.0" | The colour over the life: groups of time (0 … 1) and red, green, blue (0 … 1). |
| Life Time | number | 0 … 10000000 | 3 | How long a particle lives, in seconds. |
| Life Time Spread | number | 0 … 100 | 0 | How much the life varies between particles, in percent. |
| Spawn Type | choice | Cube, Sphere, Container, Image | Cube | Where particles are born: in a box, in a sphere, on the outline of another container, or on the light pixels of an image. |
| Spawn Range X | number | 0 … 10000000 | 0 | The size of the spawn box or sphere along x. |
| Spawn Range Y | number | 0 … 10000000 | 0 | The size of the spawn box or sphere along y. |
| Spawn Range Z | number | 0 … 10000000 | 0 | The size of the spawn box or sphere along z. |
| Spawn Offset | number | 0 … 100 | 100 | 100 fills the whole box or sphere; less keeps the particles in a shell near its surface. |
| Opening Angle X | number | 0 … 360 | 45 | How widely the start directions spread around the x axis, in degrees. |
| Opening Angle Z | number | 0 … 180 | 45 | How widely the start directions spread around the z axis, in degrees. |
| Opening Angle Twist | number | -10000000 … 10000000 | 0 | Turns the spread of directions about the y axis, in degrees. |
| Opening Angle Lock | on/off |  | on | Use Opening Angle X for both directions. |
| Initial Speed | number | -1e06 … 1e06 | 50 | The speed at birth, in units per second. |
| Initial Speed Spread | number | 0 … 100 | 0 | How much the start speed varies, in percent. |
| Initial Rot X | number | -1e06 … 1e06 | 0 | Tilts the start direction (straight up) about the x axis, in degrees. |
| Initial Rot Z | number | -1e06 … 1e06 | 0 | Tilts the start direction about the z axis, in degrees. |
| Initial Align To Spawn Center | on/off |  | off | Particles start away from the centre of the spawn shape. |
| Gravity | number | -1e06 … 1e06 | 0 | Pulls the particles down, in units per second per field. |
| Turbulence X | number | -1e06 … 1e06 | 0 | Random shaking of the particles along x. |
| Turbulence Y | number | -1e06 … 1e06 | 0 | Random shaking of the particles along y. |
| Turbulence Z | number | -1e06 … 1e06 | 0 | Random shaking of the particles along z. |
| Wind Force | number | -1e06 … 1e06 | 0 | A constant drift, in units per second (along +x, turned by Wind Rot X and Z). |
| Wind Rot X | number | -1e06 … 1e06 | 0 | Turns the wind direction about the x axis, in degrees. |
| Wind Rot Z | number | -1e06 … 1e06 | 0 | Turns the wind direction about the z axis, in degrees. |
| Air Resistance | number | 0 … 100 | 0 | Slows the particles down every field (0 … 1000; 1000 stops them). |
| Reference | choice | Local, World | Local | Local: the particles move with the container. World: once born they stay where they are in the scene when the container moves. |
| Billboard | choice | None, Particle | Particle | Particle: the sprites face the camera. None: they lie in the Particle Plane. |
| Show Forces | on/off |  | off | Kept for scene compatibility; has no effect. |
| Sort by Depth | on/off |  | off | Draw the particles from back to front. |
| Disable Depth Write | on/off |  | on | The particles do not hide what is drawn after them. |
| Use Array | on/off |  | off | Kept for scene compatibility; has no effect. |
| Freeze Motion | on/off |  | off | Stop the simulation; the particles stay as they are. |
| Return Value | text |  |  | Kept for scene compatibility; has no effect. |
| Spawn Container | container |  |  | The container whose outline particles are born on (Spawn Type Container). |
| Ref Plane | choice | XY, XZ | XY | The plane of the spawn container the outline is taken in. |
| Coordinates | choice | Local, World | World | Local: the outline is placed on this container. World: where the spawn container is. |
| Death Acceleration | number | 0 … 100 | 100 | The life is scaled by this percentage (100: unchanged; less: particles die sooner). |
| Size Birth Spread X | number | 0 … 100 | 0 | How much the birth size varies, in percent. |
| Size Birth Spread Y | number | 0 … 100 | 0 | How much the birth height varies, in percent. |
| Size Death Spread X | number | 0 … 100 | 0 | How much the death size varies, in percent. |
| Size Death Spread Y | number | 0 … 100 | 0 | How much the death height varies, in percent. |
| Wind Image | image |  |  | An image whose colours give the wind direction across the spawn area. |
| Wind Image Range X | number | 0 … 10000000 | 0 | The width the wind image covers. |
| Wind Image Range Y | number | 0 … 10000000 | 0 | The height the wind image covers. |
| Use Wind Image | on/off |  | off | Take the wind from the Wind Image. |
| Spawn Image | image |  |  | An image: particles are born on its light pixels (Spawn Type Image). |
| Spawn Image Bool | on/off |  | on | On: only pixels above half brightness are used. Off: brighter pixels get more particles. |
| Preroll (fields) | integer | 0 … 10000 | 0 | Fields simulated at once when the scene is loaded or reset, so the effect starts already running. |
| Particle Plane | choice | XY, XZ | XY | The plane the sprites lie in when Billboard is None. |
| NormSpeed | number | 0 … 999.9 | 0 | Kept for scene compatibility; has no effect. |
| NormSize | number | 0 … 999.9 | 0 | Kept for scene compatibility; has no effect. |
| Reset | button |  |  | Remove all particles and start over. |
| Build Alpha | button |  |  | Apply the Alpha Curve after it was edited. |

### Ticker {#plugins-geometry-ticker}

#### Dexter {#plugin-dexter}

Class `Dexter` · category Ticker · Legacy and Modern.

A ticker: text items built from a script and moved across an area, with loop copies.

*In OBC:* Approximation: the items are laid out, but the ticker does not move, and scripts and markup files are not loaded.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| (text box) | text (several lines) |  |  | The ticker text; \<NEWLINE\> splits it into separate items. |
| Screen width | integer | 20 … 4000 | 560 | The width of the ticker area; the loop copies are added until they fill one and a half times this width. |
| Screen height | integer | 20 … 4000 | 408 | The height of the ticker area (drawn with Show area). |
| Duration (sec.) | number | 0 … 500 | 30 | Kept for scene compatibility; has no effect. |
| Script for text building | file |  |  | Kept for scene compatibility; has no effect. |
| Loop | on/off |  | off | Start again at the end. |
| Duration/Speed | integer | 0 … 2 | 0 | Kept for scene compatibility; has no effect. |
| Show area | on/off |  | off | Draw the outline of the ticker area. |
| Autosplit Text | on/off |  | off | Split the text into more items at the spaces between words. |
| Autosplit Correction Value | number | -1000000 … 1000000 | 0 | Kept for scene compatibility; has no effect. |
| Autosplit Min Value | integer | 0 … 100000 | 20 | With Autosplit Text, the fewest characters an item gets before it is split at a space. |
| Preview control | number | 0 … 1000 | 0 | Kept for scene compatibility; has no effect. |
| Reverse Animation | on/off |  | off | Kept for scene compatibility; has no effect. |
| Roll | on/off |  | off | Lay the items out as lines one below another (a roll) instead of one row. |
| Default font | font |  |  | The font of the text items. |
| Color 1 (default) | color |  | #FFFFFF | Kept for scene compatibility; has no effect. |
| Color 2 | color |  | #FFFFFF | Kept for scene compatibility; has no effect. |
| Color 3 | color |  | #FFFFFF | Kept for scene compatibility; has no effect. |
| Loop kerning | number | -1000 … 1000 | 20 | The gap between the end of the text and its next loop copy. |
| Group kerning | number | -1000 … 1000 | 0 | The gap between two text items. |
| tr1 on … tr8 on | on/off |  | off | One for each of 8 entries. |
| tr1 pos … tr8 pos | number | -100000 … 100000 | 0 | One for each of 8 entries. |
| tr1 com … tr8 com | text |  |  | One for each of 8 entries. |
| stopper active | on/off |  | off | Kept for scene compatibility; has no effect. |
| stopper mark | integer | 0 … 6 | 1 | Kept for scene compatibility; has no effect. |
| stopper pos | number | 0 … 1000 | 0 | Kept for scene compatibility; has no effect. |
| stopper ease out | number | 0 … 1000 | 0 | Kept for scene compatibility; has no effect. |
| stopper waitmode | on/off |  | off | Kept for scene compatibility; has no effect. |
| stopper field count | integer | 0 … 1000 | 0 | Kept for scene compatibility; has no effect. |
| stopper ease in | number | 0 … 1000 | 0 | Kept for scene compatibility; has no effect. |
| stopper global | on/off |  | off | Kept for scene compatibility; has no effect. |
| spaces are text | integer | 0 … 1 | 0 | Kept for scene compatibility; has no effect. |
| Status | on/off |  | off | Shows whether the ticker is started (on after Start, off after Stop or Reset animation). |
| toklist | text |  |  | The markup commands the text may contain; filled in automatically. |
| parlist | text |  |  | The layout settings a script may change; filled in automatically. |
| messtext | text |  |  | A report of the last build: how many groups and items were made. |
| Start | button |  |  | Starts the ticker (sets Status on). |
| Stop | button |  |  | Stops. |
| Continue | button |  |  | Continues. |
| Reset animation | button |  |  | Resets the ticker (sets Status off). |
| Load file | button |  |  | Kept for scene compatibility; has no effect. |
| Build text | button |  |  | Builds the text items and their loop copies as child containers. |
| Clear text | button |  |  | Removes the built text items. |
| Update text | button |  |  | Kept for scene compatibility; has no effect. |

#### Scroller {#plugin-scroller}

Class `Scroller` · category Ticker · Legacy and Modern.

A ticker area in which elements scroll or flip.

*In OBC:* Approximation: the area's outline is drawn; scrolling elements need a ticker feed, which OBC does not have.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Element source | text |  |  | Kept for scene compatibility; has no effect. |
| Show advanced | on/off |  | off | Show the advanced parameters. |
| Layer | text |  |  | Kept for scene compatibility; has no effect. |
| Mode | choice | Scrolling, Flipping | Scrolling | How the shape is drawn. |
| Direction | choice | Left, Right, Up, Down | Left | The direction or order in which the effect runs. |
| Scroll region width | number | 1 … 100000 | 500 | The width of the scroll region (its outline is drawn with the bounds shown). |
| Scroll region height | number | 1 … 100000 | 50 | The height of the scroll region (its outline is drawn with the bounds shown). |
| Scroll speed | number | 0 … 100 | 1 | Kept for scene compatibility; has no effect. |
| Minimum spacing | number | 0 … 100000 | 0 | Kept for scene compatibility; has no effect. |
| Padding | number | -100000 … 100000 | 0 | Kept for scene compatibility; has no effect. |
| Start position | number | 0 … 100 | 0 | Kept for scene compatibility; has no effect. |
| Flip interval | integer | 1 … 100000 | 500 | Kept for scene compatibility; has no effect. |
| Played Out | on/off |  | off | Kept for scene compatibility; has no effect. |
|   ↳ Element | choice | Beginning hits, End leaves | End leaves | Kept for scene compatibility; has no effect. |
|   ↳ Marker | choice | Left, Right | Left | Kept for scene compatibility; has no effect. |
|   ↳ Marker | choice | Top, Bottom | Top | Kept for scene compatibility; has no effect. |
| Show Bounds | on/off |  | on | Draw the outline of the area. |
| Active | on/off |  | off | Switch it on. |
| Preload Cache | on/off |  | on | Kept for scene compatibility; has no effect. |
| Trigger Director | text |  |  | Kept for scene compatibility; has no effect. |
| Start with padding | on/off |  | off | Kept for scene compatibility; has no effect. |
| No Padding On Empty | on/off |  | off | Kept for scene compatibility; has no effect. |
| Reinitialize | button |  |  | Loads again. |
| Clear | button |  |  | Clears it. |
| Soft Init | button |  |  | Kept for scene compatibility; has no effect. |
| Trigger | button |  |  | Kept for scene compatibility; has no effect. |

#### Trio Scroll {#plugin-trioscroll}

Class `TrioScroll` · category Ticker · Legacy and Modern.

A credits scroll area: its elements are laid out one after the other in a scroll region.

*In OBC:* Approximation: the layout and the region's outline are drawn; the scroll itself (start, stop, continue) does not run.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Field Identifier | text |  |  | The id of the template field (the name OBC Control and templates use). |
| Description | text |  |  | The label of the field in a template. |
| Show Only in Expert Mode | on/off |  | off | Show the field only in the expert view of a template. |
| Mode | choice | Up (Roll), Down, Left (Crawl), Right | Up (Roll) | How the shape is drawn. |
| Scroll Area Width | number | 1 … 100000 | 500 | The width of the scroll area; a crawl enters at its edge. |
| Scroll Area Height | number | 1 … 100000 | 375 | The height of the scroll area; a roll enters at its edge. |
| Scroll Speed | number | 0 … 100 | 1 | Kept for scene compatibility; has no effect. |
| Wanted Total Scroll Time | number | 0 … 100000 | 0 | Kept for scene compatibility; has no effect. |
| Actual Total Scroll Time | number | 0 … 100000 | 0 | Kept for scene compatibility; has no effect. |
| Global Spacing | number | -1000 … 1000 | 0 | Extra space added after every element. |
| Loop | on/off |  | off | Start again at the end. |
| Show Bounds | on/off |  | off | Draw the outline of the area. |
| Auto-start Scroll | on/off |  | off | Kept for scene compatibility; has no effect. |
| Progress (%) | number | 0 … 1000000 | 0 | Kept for scene compatibility; has no effect. |
| Use Progress Animation | on/off |  | off | Kept for scene compatibility; has no effect. |
| Start Position | number | -100000 … 100000 | 0 | Moves the elements along the scroll direction before the scroll begins. |
| Alignment | choice | None, Left/Bottom, Center, Right/Top | None | How the elements line up across the scroll direction. None: centred as they are; Left/Bottom: by their left (or bottom) edge; Center: centred; Right/Top: by their right (or top) edge. |
| End-of-scroll Director | text |  |  | Kept for scene compatibility; has no effect. |
| Show Advanced | on/off |  | off | Kept for scene compatibility; has no effect. |
| (text box) | text (several lines) |  | "\<entry\>\</entry\>" | Kept for scene compatibility; has no effect. |
| Current Position | number | -100000 … 100000 | 0 | The current scroll position; it shows the Start Position. |
| Command | text |  |  | Kept for scene compatibility; has no effect. |
| Command Result | text |  |  | Kept for scene compatibility; has no effect. |
| Initialize | button |  |  | Reads the current state again and recomputes. |
| Reload Prototypes | button |  |  | Kept for scene compatibility; has no effect. |
| Start | button |  |  | Kept for scene compatibility; has no effect. |
| Stop | button |  |  | Stops. |
| Continue | button |  |  | Continues. |
| Execute Command | button |  |  | Kept for scene compatibility; has no effect. |

### VisualDataTools {#plugins-geometry-visualdatatools}

#### Area Chart {#plugin-areachart}

Class `AreaChart` · category VisualDataTools · Legacy and Modern.

A filled area chart from a list of values (typed in, or read from shared memory), with scaling, limits and animation of the values.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Shared Mem. | choice | Scene, Global, Distributed, Inactive | Inactive | Which shared memory the data is read from (Scene, Global or Distributed); Inactive: the Data field. |
| Specify X Values | on/off |  | off | Give x values too; without them the points are evenly spaced. |
|   ↳ Key DataX | text |  | "DataX" | The shared-memory key of the X data. |
| Key DataY | text |  | "DataY" | The shared-memory key of the Y data. |
| Transfer Mode | choice | String, Array | String | How the values come in shared memory: as one delimited string or as an array. |
|   ↳ DataX | text |  |  | The x values (with Specify X Values). |
| DataY | text |  |  | The y values. |
| Data Delim. | text |  | "," | The character between the values of the data. |
| Number Format | choice | System Locale, Custom | System Locale | How numbers are written in the data. |
|   ↳ Decimal Symbol | text |  | "." | The decimal separator of the data. |
| DataX Fit | on/off |  | off | Fit the X values into the chart (instead of Scale and Offset). |
|   ↳ DataX Scale | number | -100000 … 100000 | 1 | Multiplies the X values. |
|   ↳ DataX Offset | number | -100000 … 100000 | 0 | Added to the X values. |
|   ↳ DataX Auto Scale | on/off |  | off | Scale the X values automatically to their range. |
|   ↳ DataX Fit Size | choice | Total, Current | Total | Fit the X values to the total size or to the current, animated size; the same when the data does not animate. |
|   ↳ DataX Detect Limits | on/off |  | off | Take the limits of the X values from the data. |
|   ↳ DataX Threshold | number | 0 … 100000 | 0 | The X value the chart starts from (the zero line). |
|   ↳ DataX Start | number | -100000 … 100000 | 0 | The first X value of the range shown. |
|   ↳ DataX Stop | number | -100000 … 100000 | 100 | The last X value of the range shown. |
| DataY Fit | on/off |  | off | Fit the Y values into the chart (instead of Scale and Offset). |
|   ↳ DataY Scale | number | -100000 … 100000 | 1 | Multiplies the Y values. |
|   ↳ DataY Offset | number | -100000 … 100000 | 0 | Added to the Y values. |
|   ↳ DataY Origin Offset | on/off |  | off | Kept for scene compatibility; has no effect. |
|   ↳ DataY Auto Scale | on/off |  | off | Scale the Y values automatically to their range. |
|   ↳ DataY Fit Size | choice | Total, Current | Total | Fit the Y values to the total size or to the current, animated size; the same when the data does not animate. |
|   ↳ DataY Detect Limits | on/off |  | off | Take the limits of the Y values from the data. |
|   ↳ DataY Threshold | number | 0 … 100000 | 0 | The Y value the chart starts from (the zero line). |
|   ↳ DataY Start | number | -100000 … 100000 | 0 | The first Y value of the range shown. |
|   ↳ DataY Stop | number | -100000 … 100000 | 100 | The last Y value of the range shown. |
|   ↳ Compare | container |  |  | Compare with the previous data (show the change). |
| Values Animation | choice | Disable, Timer, Director | Disable | Animate the values to their new size. |
|   ↳ Animation Mode | choice | Concurrent, Left to Right, Right to Left | Concurrent | How the chart animates to new data. |
|   ↳ Balance Speed | on/off |  | on | Animate all values in the same time instead of at the same speed. |
|   ↳ Duration\[sec.\] | number | 0.1 … 60 | 1.5 | How long the animation of a data change takes, in seconds. |
| Data Nodes Animation | choice | Disable, Timer | Disable | Animate the data points one after the other. |
|   ↳ Duration\[sec.\] | number | 0.1 … 60 | 1.5 | How long the animation of a data change takes, in seconds. |
| Horizontal Alignment | choice | Left, Center, Right | Left | Where the shape is put horizontally relative to the container's origin. |
| Type | choice | Linear, Spline, Staircase, Constrained Spline | Linear | The shape of the top edge. Linear: straight lines between the values; Spline and Constrained Spline: a smooth curve; Staircase: a flat step per value. |
| Width Mode | choice | Total, Gap/Stair | Total | Total: Width is the width of the whole chart; Gap/Stair: Width is the distance between two values. |
| Width | number | 0 … 100000 | 50 | The width. |
| Chart Depth | number | 0 … 100000 | 0 | The depth of the chart. |
|   ↳ Tesselation Width | integer | 0 … 500 | 30 | How many pieces the smooth curve is made of (Spline types). |
| Selection | choice | Relative, Absolute, ID | Relative | Which values the settings below apply to. |
| Start\[%, abs, \#\] | number | 0 … 100000 | 0 | Where the drawn part of the chart begins, in percent, x units or value number, as set by Selection. |
| Stop\[%, abs, \#\] | number | 0 … 100000 | 100 | Where the drawn part of the chart ends, in percent, x units or value number, as set by Selection. |
| Reposition Start | on/off |  | off | Where a new animation starts from. |
| Bevel | on/off |  | off | The size of the bevel on the edges. |
|   ↳ Bevel Bottom | on/off |  | on | Kept for scene compatibility; has no effect. |
|   ↳ Bevel Size | number | 0 … 10000 | 10 | Kept for scene compatibility; has no effect. |
|   ↳ Bevel Steps | integer | 1 … 100 | 1 | The subdivisions of the bevel. |
| Relative Mapping | on/off |  | off | Kept for scene compatibility; has no effect. |
| Pos. Container | on/off |  | off | A container placed at a data point. |
|   ↳ Container Offset | number | -100000 … 100000 | 0 | Offset of the placed containers. |
|   ↳ Container Offset Z | number | -100000 … 100000 | 0 | The depth given to the child containers placed on the values (Pos. Container). |
|   ↳ Center Container | on/off |  | off | A container placed at the centre of the chart. |
| Pointers Shared Mem. | choice | Scene, Global, Distributed, Inactive | Inactive | Read the pointers' positions from shared memory. |
|   ↳ Key Data Pointers | text |  | "DataPointers" | Kept for scene compatibility; has no effect. |
| Pointer | on/off |  | off | Kept for scene compatibility; has no effect. |
|   ↳ Container | container |  |  | Kept for scene compatibility; has no effect. |
|   ↳ Selection | choice | Relative, Absolute, ID | Relative | Which values the settings below apply to. |
|   ↳ Position\[%, abs, \#\] | number | 0 … 100000 | 0 | Kept for scene compatibility; has no effect. |
|   ↳ Offset | number | -100000 … 100000 | 0 | An offset. |
|   ↳ Normal Offset | on/off |  | off | Kept for scene compatibility; has no effect. |
|   ↳ Rotate | on/off |  | off | Kept for scene compatibility; has no effect. |
|   ↳ Offset Z | number | -100000 … 100000 | 0 | An offset on Z. |
|   ↳ Center Container | on/off |  | off | A container placed at the centre of the chart. |
| Low Pointer | on/off |  | off | Kept for scene compatibility; has no effect. |
|   ↳ Container | container |  |  | Kept for scene compatibility; has no effect. |
| High Pointer | on/off |  | off | Kept for scene compatibility; has no effect. |
|   ↳ Container | container |  |  | Kept for scene compatibility; has no effect. |
| Start Pointer | on/off |  | off | Kept for scene compatibility; has no effect. |
|   ↳ Container | container |  |  | Kept for scene compatibility; has no effect. |
| Stop Pointer | on/off |  | off | Kept for scene compatibility; has no effect. |
|   ↳ Container | container |  |  | Kept for scene compatibility; has no effect. |

#### Bar Chart {#plugin-barchart}

Class `BarChart` · category VisualDataTools · Legacy and Modern.

A bar chart from a list of values (typed in, or read from shared memory), with scaling, limits, bevelled bars and animation of the values.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Shared Mem. | choice | Scene, Global, Distributed, Inactive | Inactive | Which shared memory the data is read from (Scene, Global or Distributed); Inactive: the Data field. |
| Key Data | text |  | "Data" | The shared-memory key of the data. |
| Transfer Mode | choice | String, Array | String | How the values come in shared memory: as one delimited string or as an array. |
| Data | text |  |  | The data values, separated by Data Delim. |
| Data Delim. | text |  | "," | The character between the values of the data. |
| Number Format | choice | System Locale, Custom | System Locale | How numbers are written in the data. |
|   ↳ Decimal Symbol | text |  | "." | The decimal separator of the data. |
| DataX Fit | on/off |  | off | Fit the X values into the chart (instead of Scale and Offset). |
|   ↳ DataX Scale | number | -100000 … 100000 | 1 | Multiplies the X values. |
|   ↳ DataX Offset | number | -100000 … 100000 | 0 | Added to the X values. |
|   ↳ DataX Auto Scale | on/off |  | off | Scale the X values automatically to their range. |
|   ↳ DataX Fit Size | choice | Total, Current | Total | Fit the X values to the total size or to the current, animated size; the same when the data does not animate. |
|   ↳ DataX Detect Limits | on/off |  | on | Take the limits of the X values from the data. |
|   ↳ DataX Threshold | number | 0 … 100000 | 0 | The X value the chart starts from (the zero line). |
|   ↳ DataX Start | number | -100000 … 100000 | 0 | The first X value of the range shown. |
|   ↳ DataX Stop | number | -100000 … 100000 | 100 | The last X value of the range shown. |
| Data Fit | on/off |  | off | Fit the values into the chart (instead of Scale and Offset). |
|   ↳ Data Scale | number | -100000 … 100000 | 1 | Multiplies the values. |
|   ↳ Data Offset | number | -100000 … 100000 | 0 | Added to the values. |
|   ↳ Data Origin Offset | on/off |  | off | Kept for scene compatibility; has no effect. |
|   ↳ Data Auto Scale | on/off |  | off | Scale the values automatically to their range. |
|   ↳ Data Fit Size | choice | Total, Current | Total | Fit the values to the total size or to the current, animated size; the same when the data does not animate. |
|   ↳ Data Detect Limits | on/off |  | off | Take the limits of the values from the data. |
|   ↳ Data Threshold | number | 0 … 100000 | 0 | The value the chart starts from (the zero line). |
|   ↳ Data Start | number | -100000 … 100000 | 0 | The first value of the range shown. |
|   ↳ Data Stop | number | -100000 … 100000 | 100 | The last value of the range shown. |
|   ↳ Compare | container |  |  | Compare with the previous data (show the change). |
| Values Animation | choice | Disable, Timer, Director | Disable | Animate the values to their new size. |
|   ↳ Animation Mode | choice | Concurrent, Left to Right, Right to Left | Concurrent | How the chart animates to new data. |
|   ↳ Balance Speed | on/off |  | on | Animate all values in the same time instead of at the same speed. |
|   ↳ Duration\[sec.\] | number | 0.1 … 60 | 1.5 | How long the animation of a data change takes, in seconds. |
| Data Nodes Animation | choice | Disable, Timer | Disable | Animate the data points one after the other. |
|   ↳ Duration\[sec.\] | number | 0.1 … 60 | 1.5 | How long the animation of a data change takes, in seconds. |
| Horizontal Alignment | choice | Left, Center, Right | Left | Where the shape is put horizontally relative to the container's origin. |
| Corners | integer | 1 … 1000 | 2 | Number of corners (segments) of the curved edges. |
| Chart Width | choice | Single Bar, Total | Single Bar | The width of the chart. |
| Bar Width | number | 0 … 100000 | 50 | The width of one bar (Chart Width Single Bar) or of all the bars together (Total). |
|   ↳ Max. Width | number | 0 … 100000 | 100000 | The largest width a bar may get, however few values there are. |
| Depth | choice | Equals Width, Custom | Equals Width | The depth. |
|   ↳ Bar Depth | number | 0 … 100000 | 50 | Kept for scene compatibility; has no effect. |
| Bar Gap Ratio\[%\] | number | 0 … 10000 | 50 | The gap between two bars, in percent of the bar width. |
| DrawZero | on/off |  | off | Kept for scene compatibility; has no effect. |
| Tesselation Length | integer | 0 … 100 | 0 | Kept for scene compatibility; has no effect. |
| ProgressMode | choice | Bars, Chart X, Chart Y | Bars | How Start and Stop reveal the chart. Bars: the bars grow one after another; Chart X: the chart is uncovered from left to right; Chart Y: all bars grow together. |
| Relative Length | on/off |  | off | Lengths in percent of the chart instead of absolute. |
| Const. Speed | on/off |  | off | Animate at a constant speed. |
| Start\[%\] | number | 0 … 100000 | 0 | Where the revealed part of the chart begins, in percent. |
| Stop\[%\] | number | 0 … 100000 | 100 | Where the revealed part of the chart ends, in percent (at most 100). |
| Reposition Start | on/off |  | off | Where a new animation starts from. |
| Bevel | on/off |  | off | The size of the bevel on the edges. |
|   ↳ Bevel Top | on/off |  | off | Kept for scene compatibility; has no effect. |
|   ↳ Bevel Bottom | on/off |  | off | Kept for scene compatibility; has no effect. |
|   ↳ Bevel Size\[%\] | number | 0 … 100 | 10 | The size of the bevel, in percent. |
|   ↳ Bevel Steps | integer | 1 … 100 | 1 | The subdivisions of the bevel. |
| Pos. Container | on/off |  | off | A container placed at a data point. |
|   ↳ Container Offset | number | -100000 … 100000 | 0 | Offset of the placed containers. |
|   ↳ Container Offset X | number | -100000 … 100000 | 0 | Moves the child containers placed on the bars sideways. |
|   ↳ Container Offset Y | number | -100000 … 100000 | 0 | Moves the child containers placed on the bars up or down. |
|   ↳ Container Offset Z | number | -100000 … 100000 | 0 | Moves the child containers placed on the bars in depth. |
|   ↳ Center Container | on/off |  | off | A container placed at the centre of the chart. |
|   ↳ Size Compensation | choice | None, Width, Height | None | Lifts each child container by half its height so that it sits on top of its bar (Width, Height); None places its centre on the bar. |
| Origin Pointer | on/off |  | off | Kept for scene compatibility; has no effect. |
|   ↳ Container | container |  |  | Kept for scene compatibility; has no effect. |
| OriginSpread | number | 0 … 100000 | 0 | Moves positive bars up and negative bars down by this distance, leaving a gap around zero. |
| Map | choice | All Bars, Single Bar, Color, +/-, Color +/- | All Bars | How the bars are coloured. +/-: bars above zero get the Positive colour and bars below zero the Negative colour; the other choices leave the bars in the material's colour. |
|   ↳ Color ID | integer | 0 … 255 | 0 | Kept for scene compatibility; has no effect. |
|   ↳ Color | color |  | #FFFFFF | The colour. |
|   ↳ Color Override | on/off |  | off | Kept for scene compatibility; has no effect. |
|   ↳ Positive | color |  | #00CC00 | The colour of the bars above zero (Map +/-). |
|   ↳ Negative | color |  | #CC0000 | The colour of the bars below zero (Map +/-). |

#### Line Chart {#plugin-linechart}

Class `LineChart` · category VisualDataTools · Legacy and Modern.

A line chart from a list of values (typed in, or read from shared memory), with scaling, limits and animation of the values.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Shared Mem. | choice | Scene, Global, Distributed, Inactive | Inactive | Which shared memory the data is read from (Scene, Global or Distributed); Inactive: the Data field. |
| Specify X Values | on/off |  | off | Give x values too (DataX); without them the points are evenly spaced. |
|   ↳ Key DataX | text |  | "DataX" | The shared-memory key of the X data. |
| Key DataY | text |  | "DataY" | The shared-memory key of the Y data. |
| Transfer Mode | choice | String, Array | String | How the values come in shared memory: as one delimited string or as an array. |
|   ↳ DataX | text |  |  | The X values, separated by Data Delim. |
| DataY | text |  |  | The Y values, separated by Data Delim. |
| Data Delim. | text |  | "," | The character between the values of the data. |
| Number Format | choice | System Locale, Custom | System Locale | How numbers are written in the data. |
|   ↳ Decimal Symbol | text |  | "." | The decimal separator of the data. |
| DataX Fit | on/off |  | off | Fit the X values into the chart (instead of Scale and Offset). |
|   ↳ DataX Scale | number | -100000 … 100000 | 1 | Multiplies the X values. |
|   ↳ DataX Offset | number | -100000 … 100000 | 0 | Added to the X values. |
|   ↳ DataX Auto Scale | on/off |  | off | Scale the X values automatically to their range. |
|   ↳ DataX Fit Size | choice | Total, Current | Total | Fit the X values to the total size or to the current, animated size; the same when the data does not animate. |
|   ↳ DataX Detect Limits | on/off |  | off | Take the limits of the X values from the data. |
|   ↳ DataX Threshold | number | 0 … 100000 | 0 | The X value the chart starts from (the zero line). |
|   ↳ DataX Start | number | -100000 … 100000 | 0 | The first X value of the range shown. |
|   ↳ DataX Stop | number | -100000 … 100000 | 100 | The last X value of the range shown. |
| DataY Fit | on/off |  | off | Fit the Y values into the chart (instead of Scale and Offset). |
|   ↳ DataY Scale | number | -100000 … 100000 | 1 | Multiplies the Y values. |
|   ↳ DataY Offset | number | -100000 … 100000 | 0 | Added to the Y values. |
|   ↳ DataY Auto Scale | on/off |  | off | Scale the Y values automatically to their range. |
|   ↳ DataY Fit Size | choice | Total, Current | Total | Fit the Y values to the total size or to the current, animated size; the same when the data does not animate. |
|   ↳ DataY Detect Limits | on/off |  | off | Take the limits of the Y values from the data. |
|   ↳ DataY Threshold | number | 0 … 100000 | 0 | The Y value the chart starts from (the zero line). |
|   ↳ DataY Start | number | -100000 … 100000 | 0 | The first Y value of the range shown. |
|   ↳ DataY Stop | number | -100000 … 100000 | 100 | The last Y value of the range shown. |
|   ↳ Compare | container |  |  | Compare with the previous data (show the change). |
| Values Animation | choice | Disable, Timer, Director | Disable | Animate the values to their new size. |
|   ↳ Animation Mode | choice | Concurrent, Left to Right, Right to Left | Concurrent | How the chart animates to new data. |
|   ↳ Balance Speed | on/off |  | on | Animate all values in the same time instead of at the same speed. |
|   ↳ Duration\[sec.\] | number | 0.1 … 60 | 1.5 | How long the animation of a data change takes, in seconds. |
| Data Nodes Animation | choice | Disable, Timer | Disable | Animate the data points one after the other. |
|   ↳ Duration\[sec.\] | number | 0.1 … 60 | 1.5 | How long the animation of a data change takes, in seconds. |
| Horizontal Alignment | choice | Left, Center, Right | Left | Where the shape is put horizontally relative to the container's origin. |
| Line Type | choice | Linear, Spline, Constrained Spline | Linear | The shape of the line. Linear: straight lines between the values; Spline and Constrained Spline: a smooth curve. |
| Width Mode | choice | Total, Single Line | Total | Total: Width is the width of the whole chart; Single Line: Width is the distance between two values. |
| Width | number | 0 … 100000 | 50 | The thickness of the line. |
|   ↳ Tesselation Width | integer | 0 … 500 | 30 | How many pieces the smooth curve is made of (Spline types). |
| Thickness | number | 0 … 100000 | 10 | The thickness of the line. |
| Depth | number | 0 … 100000 | 0 | The depth. |
| Tesselation Thickness | integer | 0 … 100 | 0 | Kept for scene compatibility; has no effect. |
| Tesselation Depth | integer | 0 … 100 | 0 | Kept for scene compatibility; has no effect. |
| Const. Thickness | on/off |  | off | Keep the line equally thick at the corners (unless Miter is on). |
|   ↳ Miter | on/off |  | off | With Const. Thickness, use the plain corner joins instead of the constant-thickness ones. |
| Selection | choice | Relative, Absolute, ID | Relative | Which values the settings below apply to. |
| Const. Speed | on/off |  | off | Animate at a constant speed. |
| Start\[%, abs, \#\] | number | 0 … 100000 | 0 | Where the drawn part of the line begins, in percent, x units or value number, as set by Selection. |
| Stop\[%, abs, \#\] | number | 0 … 100000 | 100 | Where the drawn part of the line ends, in percent, x units or value number, as set by Selection. |
| Reposition Start | on/off |  | off | Where a new animation starts from. |
| Bevel | on/off |  | off | The size of the bevel on the edges. |
|   ↳ Bevel Start | on/off |  | off | Kept for scene compatibility; has no effect. |
|   ↳ Bevel Stop | on/off |  | off | Kept for scene compatibility; has no effect. |
|   ↳ Bevel Size\[%\] | number | 0 … 100 | 10 | The size of the bevel, in percent. |
|   ↳ Bevel Steps | integer | 1 … 100 | 1 | The subdivisions of the bevel. |
| Relative Mapping | on/off |  | off | Kept for scene compatibility; has no effect. |
| Pos. Container | on/off |  | off | A container placed at a data point. |
|   ↳ Container Offset | number | -100000 … 100000 | 0 | Offset of the placed containers. |
|   ↳ Value Dependent Pos. | on/off |  | off | Place the child containers of values below the average under the line instead of above it (Container Offset turned the other way). |
|   ↳ Container Offset Z | number | -100000 … 100000 | 0 | The depth given to the child containers placed on the values (Pos. Container). |
|   ↳ Center Container | on/off |  | off | A container placed at the centre of the chart. |
| Pointers Shared Mem. | choice | Scene, Global, Distributed, Inactive | Inactive | Read the pointers' positions from shared memory. |
|   ↳ Key Data Pointers | text |  | "DataPointers" | Kept for scene compatibility; has no effect. |
| Pointer | on/off |  | off | Kept for scene compatibility; has no effect. |
|   ↳ Container | container |  |  | Kept for scene compatibility; has no effect. |
|   ↳ Selection | choice | Relative, Absolute, ID | Relative | Which values the settings below apply to. |
|   ↳ Position\[%, abs, \#\] | number | 0 … 100000 | 0 | Kept for scene compatibility; has no effect. |
|   ↳ Offset | number | -100000 … 100000 | 0 | An offset. |
|   ↳ Normal Offset | on/off |  | off | Kept for scene compatibility; has no effect. |
|   ↳ Rotate | on/off |  | off | Kept for scene compatibility; has no effect. |
|   ↳ Offset Z | number | -100000 … 100000 | 0 | An offset on Z. |
|   ↳ Center Container | on/off |  | off | A container placed at the centre of the chart. |
| Low Pointer | on/off |  | off | Kept for scene compatibility; has no effect. |
|   ↳ Container | container |  |  | Kept for scene compatibility; has no effect. |
| High Pointer | on/off |  | off | Kept for scene compatibility; has no effect. |
|   ↳ Container | container |  |  | Kept for scene compatibility; has no effect. |
| Start Pointer | on/off |  | off | Kept for scene compatibility; has no effect. |
|   ↳ Container | container |  |  | Kept for scene compatibility; has no effect. |
| Stop Pointer | on/off |  | off | Kept for scene compatibility; has no effect. |
|   ↳ Container | container |  |  | Kept for scene compatibility; has no effect. |

#### Pie Chart {#plugin-piechart}

Class `PieChart` · category VisualDataTools · Legacy and Modern.

A pie chart from a list of values (typed in, or read from shared memory), with slice offsets, depth and animation of the values.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Shared Mem. | choice | Scene, Global, Distributed, Inactive | Inactive | Which shared memory the data is read from (Scene, Global or Distributed); Inactive: the Data field. |
| Key Data | text |  | "Data" | The shared-memory key of the data. |
| Transfer Mode | choice | String, Array | String | How the values come in shared memory: as one delimited string or as an array. |
| Data | text |  |  | The data values, separated by Data Delim. |
| Data Delim. | text |  | "," | The character between the values of the data. |
| Number Format | choice | System Locale, Custom | System Locale | How numbers are written in the data. |
|   ↳ Decimal Symbol | text |  | "." | The decimal separator of the data. |
| Data Fit | on/off |  | off | Fit the values into the chart (instead of Scale and Offset). |
|   ↳ Data Scale | number | -100000 … 100000 | 1 | Multiplies the values. |
|   ↳ Data Offset | number | -100000 … 100000 | 0 | Added to the values. |
|   ↳ Data Auto Scale | on/off |  | off | Scale the values automatically to their range. |
|   ↳ Data Fit Size | choice | Total, Current | Total | Fit the values to the total size or to the current, animated size; the same when the data does not animate. |
|   ↳ Data Detect Limits | on/off |  | off | Take the limits of the values from the data. |
|   ↳ Data Threshold | number | 0 … 100000 | 0 | The value the chart starts from (the zero line). |
|   ↳ Data Start | number | -100000 … 100000 | 0 | The first value of the range shown. |
|   ↳ Data Stop | number | -100000 … 100000 | 100 | The last value of the range shown. |
| Values Animation | choice | Disable, Timer, Director | Disable | Animate the values to their new size. |
|   ↳ Animation Mode | choice | Concurrent, Left to Right, Right to Left | Concurrent | How the chart animates to new data. |
|   ↳ Balance Speed | on/off |  | on | Animate all values in the same time instead of at the same speed. |
|   ↳ Duration\[sec.\] | number | 0.1 … 60 | 1.5 | How long the animation of a data change takes, in seconds. |
| Diameter | number | 0 … 1000000 | 100 | The diameter. |
| Total Segment\[deg\] | number | 0 … 360 | 360 | The angle the whole pie covers, in degrees (360: a full circle). |
| Inner Cutoff | number | 0 … 1000000 | 0 | The diameter of a hole in the middle, which turns the pie into a ring. |
| Height | number | 0 … 1000000 | 20 | The height. |
| Corners | integer | 0 … 10000 | 30 | Number of corners (segments) of the curved edges. |
| Keep Proportions | on/off |  | on | Kept for scene compatibility; has no effect. |
|   ↳ Const. Offset | on/off |  | on | Kept for scene compatibility; has no effect. |
| Center Offset | number | 0 … 1000000 | 0 | Moves every piece outward from the centre by this distance. |
| Piece Scaling | choice | All, Single, Fit | All | How Piece Size shrinks the pie. All: the pie is cut off at that share of its angle; Single: only the first piece shrinks; Fit: every piece shrinks and they close up one after another. |
| Piece Size\[%\] | number | 0 … 100000 | 100 | How much of the pieces is drawn, in percent (see Piece Scaling). |
| Bevel | on/off |  | off | The size of the bevel on the edges. |
|   ↳ Bevel Top | on/off |  | off | Kept for scene compatibility; has no effect. |
|   ↳ Bevel Bottom | on/off |  | off | Kept for scene compatibility; has no effect. |
|   ↳ Bevel Size\[%\] | number | 0 … 100 | 10 | The size of the bevel, in percent. |
|   ↳ Bevel Steps | integer | 1 … 100 | 1 | The subdivisions of the bevel. |
| Move Piece | integer | -1 … 1000 | -1 | The number of the piece (from 0) that is pulled out further; -1 pulls out none. |
|   ↳ Center Offset | number | 0 … 100000 | 50 | How far the piece chosen in Move Piece is pulled out. |
|   ↳ Height Offset | number | -100000 … 100000 | 0 | Kept for scene compatibility; has no effect. |
|   ↳ Effect Range | integer | 0 … 1000 | 0 | How many elements change at the same time. |
|   ↳ Effect Distribution | on/off |  | off | Kept for scene compatibility; has no effect. |
| Pos. Container | on/off |  | off | A container placed at a data point. |
|   ↳ Container Offset | number | 0 … 100000 | 100 | Offset of the placed containers. |
|   ↳ Center Container | on/off |  | off | A container placed at the centre of the chart. |
|   ↳ PosX | on/off |  | on | Set the x position of the child containers placed on the pieces (Pos. Container). |
|   ↳ PosY | on/off |  | on | Set the y position of the child containers placed on the pieces (Pos. Container). |
|   ↳ PosZ | on/off |  | on | Set the depth of the child containers placed on the pieces (Pos. Container). |
|   ↳ Container Pos. Z\[%\] | number | -100000 … 100000 | 0 | The depth of the child containers placed on the pieces, in percent of the pie's height. |
| Map | choice | Color Bar, Image, Color | Color Bar | Kept for scene compatibility; has no effect. |
|   ↳ Color ID | integer | 0 … 30 | 0 | Kept for scene compatibility; has no effect. |
|   ↳ Color | color |  | #FFFFFF | The colour. |

#### Scatter Chart {#plugin-scatterchart}

Class `ScatterChart` · category VisualDataTools · Legacy and Modern.

A scatter chart: copies of a template container placed at the data points.

*In OBC:* Approximation: without a template container the points are not drawn.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Shared Mem. | choice | Scene, Global, Distributed, Inactive | Inactive | Which shared memory the data is read from (Scene, Global or Distributed); Inactive: the Data field. |
| Specify X Values | on/off |  | on | Take the x positions from DataX; off, the points are evenly spaced over Width. |
|   ↳ Key DataX | text |  | "DataX" | The shared-memory key of the X data. |
| Key DataY | text |  | "DataY" | The shared-memory key of the Y data. |
| Key DataZ | text |  | "DataZ" | The shared-memory key of the Z data. |
| Transfer Mode | choice | String, Array | String | How the values come in shared memory: as one delimited string or as an array. |
|   ↳ DataX | text |  |  | The X values, separated by Data Delim. |
| DataY | text |  |  | The Y values, separated by Data Delim. |
| DataZ Position | on/off |  | off | Place the copies in depth by the DataZ values. |
| DataZ | text |  |  | The Z values, separated by Data Delim. |
| Data Delim. | text |  | "," | The character between the values of the data. |
| Number Format | choice | System Locale, Custom | System Locale | How numbers are written in the data. |
|   ↳ Decimal Symbol | text |  | "." | The decimal separator of the data. |
| DataX Fit | on/off |  | off | Fit the X values into the chart (instead of Scale and Offset). |
|   ↳ DataX Scale | number | -100000 … 100000 | 1 | Multiplies the X values. |
|   ↳ DataX Offset | number | -100000 … 100000 | 0 | Added to the X values. |
|   ↳ DataX Auto Scale | on/off |  | off | Scale the X values automatically to their range. |
|   ↳ DataX Fit Size | choice | Total, Current | Total | Fit the X values to the total size or to the current, animated size; the same when the data does not animate. |
|   ↳ DataX Detect Limits | on/off |  | off | Take the limits of the X values from the data. |
|   ↳ DataX Threshold | number | 0 … 100000 | 0 | The X value the chart starts from (the zero line). |
|   ↳ DataX Start | number | -100000 … 100000 | 0 | The first X value of the range shown. |
|   ↳ DataX Stop | number | -100000 … 100000 | 100 | The last X value of the range shown. |
| DataY Fit | on/off |  | off | Fit the Y values into the chart (instead of Scale and Offset). |
|   ↳ DataY Scale | number | -100000 … 100000 | 1 | Multiplies the Y values. |
|   ↳ DataY Offset | number | -100000 … 100000 | 0 | Added to the Y values. |
|   ↳ DataY Auto Scale | on/off |  | off | Scale the Y values automatically to their range. |
|   ↳ DataY Fit Size | choice | Total, Current | Total | Fit the Y values to the total size or to the current, animated size; the same when the data does not animate. |
|   ↳ DataY Detect Limits | on/off |  | off | Take the limits of the Y values from the data. |
|   ↳ DataY Threshold | number | 0 … 100000 | 0 | The Y value the chart starts from (the zero line). |
|   ↳ DataY Start | number | -100000 … 100000 | 0 | The first Y value of the range shown. |
|   ↳ DataY Stop | number | -100000 … 100000 | 100 | The last Y value of the range shown. |
| DataZ Fit | on/off |  | off | Fit the Z values into the chart (instead of Scale and Offset). |
|   ↳ DataZ Scale | number | -100000 … 100000 | 1 | Multiplies the Z values. |
|   ↳ DataZ Offset | number | -100000 … 100000 | 0 | Added to the Z values. |
|   ↳ DataZ Auto Scale | on/off |  | off | Scale the Z values automatically to their range. |
|   ↳ DataZ Fit Size | choice | Total, Current | Total | Fit the Z values to the total size or to the current, animated size; the same when the data does not animate. |
|   ↳ DataZ Detect Limits | on/off |  | off | Take the limits of the Z values from the data. |
|   ↳ DataZ Threshold | number | 0 … 100000 | 0 | The Z value the chart starts from (the zero line). |
|   ↳ DataZ Start | number | -100000 … 100000 | 0 | The first Z value of the range shown. |
|   ↳ DataZ Stop | number | -100000 … 100000 | 100 | The last Z value of the range shown. |
| Values Animation | choice | Disable, Timer, Director | Disable | Animate the values to their new size. |
|   ↳ Animation Mode | choice | Concurrent, Left to Right, Right to Left | Concurrent | How the chart animates to new data. |
|   ↳ Balance Speed | on/off |  | on | Animate all values in the same time instead of at the same speed. |
|   ↳ Duration\[sec.\] | number | 0.1 … 60 | 1.5 | How long the animation of a data change takes, in seconds. |
| Data Nodes Animation | choice | Disable, Timer | Disable | Animate the data points one after the other. |
|   ↳ Duration\[sec.\] | number | 0.1 … 60 | 1.5 | How long the animation of a data change takes, in seconds. |
| Horizontal Alignment | choice | Left, Center, Right | Left | Where the shape is put horizontally relative to the container's origin. |
| Chart Width | number | 0 … 100000 | 50 | The width of the chart. |
| Container | container |  |  | The template container that is copied to each data point. |
| Use Child Containers | on/off |  | off | Kept for scene compatibility; has no effect. |
| DataZ SizeX | on/off |  | off | Scale the copies across by their DataZ value, relative to the largest one. |
| DataZ SizeY | on/off |  | off | Scale the copies in height by their DataZ value, relative to the largest one. |
| DataZ SizeZ | on/off |  | off | Scale the copies in depth by their DataZ value, relative to the largest one. |
| Center Container | on/off |  | off | A container placed at the centre of the chart. |
| Fit Width | on/off |  | off | Squeeze the x positions into the middle part of Width. |
| Animate Position | choice | None, Y | None | Kept for scene compatibility; has no effect. |
| Animate Scaling | choice | None, XYZ, Y | XYZ | How Total Length reveals the copies. None: not at all; XYZ: they grow one after another; Y: they grow in height only. |
|   ↳ Relative Length | on/off |  | off | Lengths in percent of the chart instead of absolute. |
|   ↳ Const. Speed | on/off |  | on | Animate at a constant speed. |
|   ↳ Total Length\[%\] | number | 0 … 100000 | 100 | How much of the chart is revealed, in percent (with Animate Scaling). |

#### Stock Chart {#plugin-stockchart}

Class `StockChart` · category VisualDataTools · Legacy and Modern.

A stock (candlestick) chart from open, close, high and low values.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Shared Mem. | choice | Scene, Global, Distributed, Inactive | Inactive | Which shared memory the data is read from (Scene, Global or Distributed); Inactive: the Data field. |
| Key Open | text |  | "DataOpen" | Kept for scene compatibility; has no effect. |
| Key Close | text |  | "DataClose" | Kept for scene compatibility; has no effect. |
| Key High | text |  | "DataHigh" | Kept for scene compatibility; has no effect. |
| Key Low | text |  | "DataLow" | Kept for scene compatibility; has no effect. |
| Key ChangeType | text |  | "DataChangeType" | Kept for scene compatibility; has no effect. |
| Transfer Mode | choice | String, Array | String | How the values come in shared memory: as one delimited string or as an array. |
| Data Open | text |  |  | The opening values, one per candle, separated by Data Delim. |
| Data Close | text |  |  | The closing values, one per candle, separated by Data Delim. |
| Data High | text |  |  | The highest values, one per candle, separated by Data Delim. |
| Data Low | text |  |  | The lowest values, one per candle, separated by Data Delim. |
| Data ChangeType | text |  |  | Kept for scene compatibility; has no effect. |
| Data Delim. | text |  | "," | The character between the values of the data. |
| Number Format | choice | System Locale, Custom | System Locale | How numbers are written in the data. |
|   ↳ Decimal Symbol | text |  | "." | The decimal separator of the data. |
| Data Open Fit | on/off |  | off | Change the opening values by their Scale and Offset (or fit them with Data Auto Scale). |
|   ↳ Data Open Scale | number | -100000 … 100000 | 1 | Multiplies the opening values (with Data Open Fit). |
|   ↳ Data Open Offset | number | -100000 … 100000 | 0 | Added to the opening values (with Data Open Fit). |
| Data Close Fit | on/off |  | off | Change the closing values by their Scale and Offset (or fit them with Data Auto Scale). |
|   ↳ Data Close Scale | number | -100000 … 100000 | 1 | Multiplies the closing values (with Data Close Fit). |
|   ↳ Data Close Offset | number | -100000 … 100000 | 0 | Added to the closing values (with Data Close Fit). |
| Data High Fit | on/off |  | off | Change the highest values by their Scale and Offset (or fit them with Data Auto Scale). |
|   ↳ Data High Scale | number | -100000 … 100000 | 1 | Multiplies the highest values (with Data High Fit). |
|   ↳ Data High Offset | number | -100000 … 100000 | 0 | Added to the highest values (with Data High Fit). |
| Data Low Fit | on/off |  | off | Change the lowest values by their Scale and Offset (or fit them with Data Auto Scale). |
|   ↳ Data Low Scale | number | -100000 … 100000 | 1 | Multiplies the lowest values (with Data Low Fit). |
|   ↳ Data Low Offset | number | -100000 … 100000 | 0 | Added to the lowest values (with Data Low Fit). |
| Data Auto Scale | on/off |  | off | Scale the values automatically to their range. |
| Data Fit Size | choice | Total, Current | Total | Fit the values to the total size or to the current, animated size; the same when the data does not animate. |
| Data Detect Limits | on/off |  | off | Take the limits of the values from the data. |
| Data Threshold | number | 0 … 100000 | 0 | The value the chart starts from (the zero line). |
| Data Start | number | -100000 … 100000 | 0 | The first value of the range shown. |
| Data Stop | number | -100000 … 100000 | 100 | The last value of the range shown. |
| Values Animation | choice | Disable, Timer, Director | Disable | Animate the values to their new size. |
|   ↳ Animation Mode | choice | Concurrent, Left to Right, Right to Left | Concurrent | How the chart animates to new data. |
|   ↳ Balance Speed | on/off |  | on | Animate all values in the same time instead of at the same speed. |
|   ↳ Duration\[sec.\] | number | 0.1 … 60 | 1.5 | How long the animation of a data change takes, in seconds. |
| Data Nodes Animation | choice | Disable, Timer | Disable | Animate the data points one after the other. |
|   ↳ Duration\[sec.\] | number | 0.1 … 60 | 1.5 | How long the animation of a data change takes, in seconds. |
| Horizontal Alignment | choice | Left, Center, Right | Left | Where the shape is put horizontally relative to the container's origin. |
| Draw Open | on/off |  | on | Draw the opening value; off, the body runs from the closing value to the high and the lower wick up to the opening value. |
| Draw Close | on/off |  | on | Draw the closing value; off, the body runs from the low to the opening value and the upper wick from the closing value. |
| Draw High | on/off |  | on | Draw the upper wick (up to the high). |
| Draw Low | on/off |  | on | Draw the lower wick (down to the low). |
| Use Change Type | on/off |  | off | Kept for scene compatibility; has no effect. |
|   ↳ Value | number | 0 … 10000 | 3 | Kept for scene compatibility; has no effect. |
| Candle Corners | integer | 2 … 1000 | 2 | Kept for scene compatibility; has no effect. |
| Wick Corners | integer | 2 … 1000 | 2 | Kept for scene compatibility; has no effect. |
| Width Scaling | choice | Single Candle, Fit | Single Candle | Single Candle: Candle Width is the width of one candle; Fit: it is the width of all candles together. |
| Candle Width | number | 0 … 1000000 | 50 | The width of one candle, or of all candles together with Fit. |
| Candle Gap Ratio\[%\] | number | 0 … 10000 | 50 | The gap between two candles, in percent of the candle width. |
| Candle Wick Ratio\[%\] | number | 0 … 100 | 10 | The width of the wicks, in percent of the candle width. |
| Bevel Candle | on/off |  | off | Kept for scene compatibility; has no effect. |
|   ↳ Bevel Candle Top | on/off |  | off | Kept for scene compatibility; has no effect. |
|   ↳ Bevel Candle Bottom | on/off |  | off | Kept for scene compatibility; has no effect. |
|   ↳ Bevel Candle Size\[%\] | number | 0 … 100 | 10 | Kept for scene compatibility; has no effect. |
|   ↳ Bevel Candle Steps | integer | 1 … 1000 | 1 | Kept for scene compatibility; has no effect. |
| Bevel Wick | on/off |  | off | Kept for scene compatibility; has no effect. |
|   ↳ Bevel Wick Top | on/off |  | off | Kept for scene compatibility; has no effect. |
|   ↳ Bevel Wick Bottom | on/off |  | off | Kept for scene compatibility; has no effect. |
|   ↳ Bevel Wick Size\[%\] | number | 0 … 100 | 10 | Kept for scene compatibility; has no effect. |
|   ↳ Bevel Wick Steps | integer | 1 … 1000 | 1 | Kept for scene compatibility; has no effect. |
| Relative Length | on/off |  | off | Lengths in percent of the chart instead of absolute. |
| Total Length\[%\] | number | 0 … 100000 | 100 | Kept for scene compatibility; has no effect. |
| Use Vertex Colors | on/off |  | on | Colour the candles and wicks with the colours below. |
|   ↳ Bull Candle Color | color |  | #00CC00 | The colour of candles that close higher than they open. |
|   ↳ Bear Candle Color | color |  | #CC0000 | The colour of candles that do not close higher than they open. |
|   ↳ Wick Color Style | choice | High/Low, Bull/Bear | High/Low | High/Low: the upper and lower wicks have their own colours; Bull/Bear: the wicks take the bull or bear wick colour of their candle. |
|   ↳ High Wick Color | color |  | #CCCCCC | The colour of the upper wicks (High/Low style). |
|   ↳ Low Wick Color | color |  | #CCCCCC | The colour of the lower wicks (High/Low style). |
|   ↳ Bull Wick Color | color |  | #00CC00 | The colour of the wicks of rising candles (Bull/Bear style). |
|   ↳ Bear Wick Color | color |  | #CC0000 | The colour of the wicks of falling candles (Bull/Bear style). |
| Pointers Shared Mem. | choice | Scene, Global, Distributed, Inactive | Inactive | Read the pointers' positions from shared memory. |
| Open Pointers | on/off |  | off | Kept for scene compatibility; has no effect. |
|   ↳ Key Data | text |  | "OpenDataPointers" | The shared-memory key of the data. |
|   ↳ Min Pointer | on/off |  | off | Kept for scene compatibility; has no effect. |
|   ↳ Container | container |  |  | Kept for scene compatibility; has no effect. |
|   ↳ Max Pointer | on/off |  | off | Kept for scene compatibility; has no effect. |
|   ↳ Container | container |  |  | Kept for scene compatibility; has no effect. |
| Close Pointers | on/off |  | off | Kept for scene compatibility; has no effect. |
|   ↳ Key Data | text |  | "CloseDataPointers" | The shared-memory key of the data. |
|   ↳ Min Pointer | on/off |  | off | Kept for scene compatibility; has no effect. |
|   ↳ Container | container |  |  | Kept for scene compatibility; has no effect. |
|   ↳ Max Pointer | on/off |  | off | Kept for scene compatibility; has no effect. |
|   ↳ Container | container |  |  | Kept for scene compatibility; has no effect. |
| High Pointers | on/off |  | off | Kept for scene compatibility; has no effect. |
|   ↳ Key Data | text |  | "HighDataPointers" | The shared-memory key of the data. |
|   ↳ Min Pointer | on/off |  | off | Kept for scene compatibility; has no effect. |
|   ↳ Container | container |  |  | Kept for scene compatibility; has no effect. |
|   ↳ Max Pointer | on/off |  | off | Kept for scene compatibility; has no effect. |
|   ↳ Container | container |  |  | Kept for scene compatibility; has no effect. |
| Low Pointers | on/off |  | off | Kept for scene compatibility; has no effect. |
|   ↳ Key Data | text |  | "LowDataPointers" | The shared-memory key of the data. |
|   ↳ Min Pointer | on/off |  | off | Kept for scene compatibility; has no effect. |
|   ↳ Container | container |  |  | Kept for scene compatibility; has no effect. |
|   ↳ Max Pointer | on/off |  | off | Kept for scene compatibility; has no effect. |
|   ↳ Container | container |  |  | Kept for scene compatibility; has no effect. |

## Container plugins {#plugins-container}

Container plugins (functions) act on their container and its sub-containers: they move, scale, arrange, count, link data or animate text. A container can have several. They are listed under *Container* in the Plugins panel; the dot in their icon switches them on and off.

Categories: [Arrange](#plugins-container-arrange) (3), [Container](#plugins-container-container) (7), [ContainerFx](#plugins-container-containerfx) (12), [Control](#plugins-container-control) (31), [Data](#plugins-container-data) (55), [Default](#plugins-container-default) (2), [Presenter](#plugins-container-presenter) (5), [RealFX](#plugins-container-realfx) (6), [SplineFX](#plugins-container-splinefx) (1), [TextFx](#plugins-container-textfx) (18), [Texture](#plugins-container-texture) (8), [Ticker](#plugins-container-ticker) (1), [Time](#plugins-container-time) (2), [Tools](#plugins-container-tools) (30), [Transformation](#plugins-container-transformation) (3), [VisualDataTools](#plugins-container-visualdatatools) (7).

### Arrange {#plugins-container-arrange}

#### Circle Arrange {#plugin-circlearrange}

Class `CircleArrange` · category Arrange · Legacy and Modern.

Places the children on rings (a circle or an arc), optionally turned towards the centre.

*In OBC:* Approximation: with more than two rings.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Number of Elements | integer | 1 … 1000 | 40 | How many children are placed. |
| Number of Rows | integer | 1 … 50 | 1 | The number of rings. |
| Distribution | choice | Monospace, Equal | Monospace | Equal distance between children, or children spread over the arc. |
| Inner Radius | number | 0 … 10000 | 70 | The radius of the innermost ring. |
| Outer Radius | number | 0 … 10000 | 200 | The radius of the outermost ring. |
| Start Angle | number | -180 … 180 | -180 | Where the arc starts, in degrees. |
| End Angle | number | -180 … 180 | 180 | Where the arc ends, in degrees. |
| Orientate | on/off |  | off | Turn each child towards the centre. |
| Rebuild Containerlist | button |  |  | Reads the children again. |

#### Grid Arrange {#plugin-grid}

Class `Grid` · category Arrange · Legacy and Modern.

Places the children in rows and columns.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Number of Rows | integer | 1 … 1000 | 1 | The number of rows. |
| Number of Columns | integer | 1 … 1000 | 1 | The number of columns. |
| Row Offset | number | -10000 … 10000 | 0 | The distance between rows. |
| Column Offset | number | -10000 … 10000 | 0 | The distance between columns. |
| Start In Corner | choice | Top Left, Top Right, Bottom Left, Bottom Right | Top Left | The corner of the first child. |

#### Time Displace {#plugin-timedisplace}

Class `TimeDisplace` · category Arrange · Legacy and Modern.

Offsets the animation of the children in time by the brightness of an image.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Image | image |  |  | The image. |
| Invert | on/off |  | off | Invert the result. |
| Image Width | integer | 1 … 100000 | 10 | How many pixels across the image is reduced to; each pixel drives one container. |
| Image Height | integer | 1 … 100000 | 10 | How many pixels high the image is reduced to; the pixels are read from the bottom row up. |
| Pixel Reference | choice | Order in Tree, Name of Container | Order in Tree | In which order the containers get the pixels. Order in Tree: as they are in the scene tree; Name of Container: sorted by name. |
| Container Offset | integer | 0 … 255 | 0 | Offset of the placed containers. |
| Search Tree | choice | One Level, Recursive | One Level | Which containers are used. One Level: the animated children; Recursive: all the animated containers below. |
| Threshold Action | choice | None, Skip Pixel, Visible, Invisible | None | What happens at pixels darker than Threshold. None: nothing; Skip Pixel: the pixel is skipped; Visible: only their containers are shown; Invisible: their containers are hidden. |
| Threshold | integer | 0 … 255 | 0 | The limit at which it acts. |
| Stage Range (frames) | number | 0 … 10000000 | 60 | The time offset a white pixel gives, in frames (black gives none). |
| Stage Offset (frames) | number | -10000000 … 10000000 | 0 | A time offset added to every container, in frames. |
| Filter Type | choice | None, Including, Excluding | None | Which containers by name take part. None: all; Including: only those matching Filter String; Excluding: all but those. |
| Filter String | text |  | "\*" | The name pattern for Filter Type, with \* and ? as wildcards. |
| Execute | button |  |  | Runs the plugin's action now. |

### Container {#plugins-container-container}

#### Boundingbox {#plugin-boundingbox}

Class `BoundingBox` · category Container · Legacy and Modern.

Gives its container a bounding box of its own (for Autofollow, Justifier, …).

*In OBC:* Approximation: the box is stored; the renderer still uses the container's own box.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| X Left Bottom Back | number | -1000 … 1000 | -50 | The left edge of the box. |
| Y Left Bottom Back | number | -1000 … 1000 | -50 | The bottom edge of the box. |
| Z Left Bottom Back | number | -1000 … 1000 | -50 | The back edge of the box. |
| X Right Top Front | number | -1000 … 1000 | 50 | The right edge of the box. |
| Y Right Top Front | number | -1000 … 1000 | 50 | The top edge of the box. |
| Z Right Top Front | number | -1000 … 1000 | 50 | The front edge of the box. |
| Set to Standard | button |  |  | Takes the current bounding box. |

#### Cobra {#plugin-cobra}

Class `Cobra` · category Container · Legacy and Modern.

Renames containers by search and replace, with an optional index.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Search pattern | text |  |  | The text to look for in the container names. |
| Search pattern position | choice | Begin, End, Any | Any | Where the search text must be in a name. Begin: at the start; End: at the end; Any: anywhere (the first time it occurs). |
| Replace with | text |  |  | The text that replaces the search text; with Add Index, \# marks where the index goes. |
| Search level | choice | Same, Down, Tree | Same | Which containers are renamed. Same: the ones after this container on its level; Down: its direct children; Tree: this container and everything below it. |
| Add Index | on/off |  | off | Add a running number to every renamed container, in place of the \# signs in Replace with or after it. |
| Starting Index | integer | 0 … 1000000 | 0 | The first index. |
| Reverse Index | on/off |  | off | Count the index down instead of up. |
| Replace | button |  |  | Runs the renaming. |

#### Coco {#plugin-coco}

Class `Coco` · category Container · Legacy and Modern.

Makes copies of its container.

*In OBC:* Approximation: OBC cannot add the copies to the scene tree.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Number of Copies | integer | 1 … 10000 | 10 | How many copies. |
| Scene Tree Level | choice | same, down | same | Where the copies go. same: right after this container, on its level; down: as its first children. |
| Clear Transformation | on/off |  | off | Give the copies no position, rotation or scaling of their own. |
| Starting Index | integer | 0 … 10000 | 0 | The first index. |
| Container Name | text |  | "Copy" | The name of the copies; a running number is added, or fills the \# signs. |
| Execute | button |  |  | Makes the copies. |

#### Colin {#plugin-colin}

Class `Colin` · category Container · Legacy and Modern.

Lines a container up between two other containers (for example a label between two points).

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Container1 (left) | container |  |  | The first container; the line starts at its position. |
| Container2 (right) | container |  |  | The second container; the line ends at its position. |
| HOffset (%) | number | -1000000 … 1000000 | 0 | Moves the container along the line, in percent: 0 is the middle, 100 the first container, -100 the second. |
| VOffset | number | -1000000 … 1000000 | 0 | Moves the container away from the line, at a right angle to it. |
| Z offset | number | -1000000 … 1000000 | 0 | Moves the container in depth. |
| Align container rotation | choice | Off, 2D, 3D | Off | Turns the container along the line. Off: no turn; 2D: in the picture plane only; 3D: also towards the line's depth. |
| Automatic label orientation | on/off |  | on | Keep a turned container readable: never upside down, whatever the direction of the line. |
| Autoscale object | on/off |  | off | Stretch the container's width to the length of the line. |
| Scaling value | number | 0.1 … 10000 | 100 | The width given by Autoscale object, in percent of the length of the line. |

#### Cora {#plugin-cora}

Class `Cora` · category Container · Legacy and Modern.

Sorts the children of its container (by name, position, … or at random).

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Criteria | choice | Name, X, Y, Z, Vis, Alpha, Key, Rand | Name | Sort by name, position, visibility, alpha, key or at random. |
| Mode | choice | Lowest first, Highest first | Lowest first | Ascending or descending. |
| Random Seed | integer | ≥ 1 | 1 | Start value of the random order; another seed gives another order. |
| Random Weight | number | 0 … 1 | 1 | How random the order is. |
| Execute | button |  |  | Sorts. |

#### Corena {#plugin-corena}

Class `Corena` · category Container · Legacy and Modern.

Renames the children of its container with a name and an index.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Name | text |  | "Rename" | The new name of the children; \# signs are filled with the index, padded with zeros. |
| Add Index | on/off |  | on | Add a running number to every name (after it, unless the name has \# signs). |
| Starting Index | integer | 0 … 1000000 | 0 | The first index. |
| Reverse Index | on/off |  | off | Count the index down instead of up. |
| Execute | button |  |  | Renames. |

#### Toggle {#plugin-toggle}

Class `Toggle` · category Container · Legacy and Modern.

The layer of a transition logic scene (see Transition Logic in the renderer chapter): the container becomes a layer with two sides, A and B, each with a placeholder; one side shows the object named current, the other holds the next object, named other. Adding Toggle builds the sides and the four directors <layer>,AX, <layer>,AO, <layer>,BX and <layer>,BO when they are missing. The director named like the container is the layer's director; its stops are the layer's states.

Objects (scenes or merged geometries) are loaded into the layer and kept: loading the same location again reuses the loaded copy. Loaded objects are not saved with the scene.

*In OBC:* Controls video only marks the scene as approximate: video channels are not controlled.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Object | text |  |  | The object to load into the other side: SCENE\*\<folder\>/\<name\>, GEOM\*\<folder\>/\<name\> or a geometry's uuid. Empty: the side's placeholder again. A missing object changes nothing. |
| Show advanced | on/off |  | off | Show the advanced parameters. |
| Auto-continue other object on Switch | on/off |  | on | When switching, the object going out also continues to its next stop (its out animation). |
| State control only | on/off |  | off | Toggle ignores every button and Object. |
| Controls video | on/off |  | off | Stored for compatibility; video channels are not controlled. |
| (text box) | text (several lines) |  | "\# Preload Objects: One object locatio…" | The objects Initialize loads ahead of time, one location per line; lines starting with \# are comments. |
| Director Command | text |  |  | A director command (for example START or CONTINUE) for the two Run director command buttons. |
| Object director preview position | text |  |  | A time for Position object director at preview location. |
| Run director command on other | button |  |  | Runs Director Command on the O director of the other side. |
| Run director command on current | button |  |  | Runs Director Command on the O director of the current side. |
| Switch without animation | button |  |  | Exchanges current and other at once: the new side is shown, the old one hidden, nothing is animated. |
| Dummy | number | -100000000 … 100000000 | 100 | No effect; kept for scene compatibility. |
| Switch | button |  |  | Takes the current object out and brings the other one in, both with their animation. |
| Out | button |  |  | Takes the current object out: its side fades out and the object continues to its out part. |
| In | button |  |  | Brings the current object in: its side fades in and the object plays to its first stop. |
| Switch in | button |  |  | Brings the other object in without taking the current one out. |
| Switch in preview | button |  |  | As Switch without animation, and shows the new object at its stop named pilot1. |
| Default Keyframes | button |  |  | Adds keys to the layer's director that press Out just after each stop and Switch in just before the next one (and the reverse for playing backwards). Pressing it again adds the keys again. |
| Continue | button |  |  | Continues the current object to its next stop, unless its ControlObject has Filter Continues on. |
| Delete Default Keyframes | button |  |  | Removes every key of the Switch, Out and Switch in channels; the channels stay. |
| Initialize | button |  |  | Loads every Preload location on both sides, hidden. |
| Continue Noanim | button |  |  | Moves the current object's directors to their next stop or tag at once. |
| Position object director at preview location | button |  |  | Moves the current object's directors to the time in Object director preview position. |
| Move object director to next stop | button |  |  | Moves the current object's directors to their next stop or tag. |
| Delete containers of all cached objects | button |  |  | Deletes every loaded object; the placeholders come back, hidden. |
| Delete containers of inactive objects | button |  |  | Deletes the loaded objects that are neither current nor other. |

### ContainerFx {#plugins-container-containerfx}

#### CFX 2D Follow {#plugin-cfx2dfollow}

Class `CFx2DFollow` · category ContainerFx · Legacy and Modern.

Container effect: places the children along a 2D Ribbon, one after the other.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Positioning | choice | Relative, Absolute | Relative | How the elements are placed along the shape. |
| Path Position | number | -100000 … 100000 | 0 | Where on the path, in percent. |
| Position Wrap | choice | Interpolate, Clamp, Repeat | Interpolate | Beyond the ends: interpolate, stop at the end or repeat. |
| Kerning Scale | number | -100000 … 100000 | 0 | Extra space between two children along the path (Relative positioning). |
| Scale | number | 0 … 1000000000 | 1 | A scale factor. |
| Align | on/off |  | on | How the elements are aligned to the shape. |
| Mirroring | on/off |  | off | Run the path backwards, so the children are placed from the start against its direction. |
| Translation Offset | number | -100000 … 100000 | 0 | Moves the children sideways off the path, along its normal. |
| Rotation | number | -100000 … 100000 | 0 | A rotation, in degrees. |

#### CFX Alpha {#plugin-cfxalpha}

Class `CFxAlpha` · category ContainerFx · Legacy and Modern.

Container effect: fades the children in or out one after the other as Progress runs.

*In OBC:* Approximation: the Wave and Random orders are close to the original's, not identical.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Progress % | number | 0 … 10000000 | 0 | How far the effect has run (animate it from 0 to 100). |
| Progress Type | choice | Absolute, Relative | Absolute | Absolute: Progress runs over the effect range; Relative: over the whole text or set of children. |
| Direction | choice | Start, End, Random, Static, Wave, Center, 2 Center | Start | The direction or order in which the effect runs. |
| Interpolate | choice | Linear, Soft | Soft | Linear or soft (eased) transition per element. |
| Effect Range | number | 0 … 10000000 | 1 | How many elements change at the same time. |
| Wave Center Size % | number | 0 … 100 | 25 | The width of the wave centre (Wave direction). |
| Random Seed | integer | 1 … 10000 | 1 | Start value of the random order; another seed gives another order. |
| Container Order | choice | Tree, Horizontal, Vertical | Horizontal | The order of the children: as in the tree or by position. |
| Container Direction | choice | Left, Right | Left | The direction of the order of the children. |
| Alpha Begin % | number | 0 … 100 | 0 | The alpha before the effect. |
| Alpha End % | number | 0 … 100 | 100 | The alpha after the effect. |

#### CFX Arrange {#plugin-cfxarrange}

Class `CFxArrange` · category ContainerFx · Legacy and Modern.

Container effect: places the children on a circle, a line or a wave.

*In OBC:* Approximation: some spacing and wave settings are modelled from the documentation.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Offset % | number | -1000000000 … 1000000000 | 0 | Moves the children along the circle or the wave, in percent of a full turn of the circle. |
| Scale % | number | -1000000000 … 1000000000 | 100 | The spacing of the children along the circle or the wave, in percent of their distance in the container (Relative positioning). |
| Shape | choice | Circle, Wave | Circle | The shape the elements are placed on. |
| Diameter | number | 0.1 … 1000000000 | 500 | The diameter. |
| Length | number | 1 … 1000000000 | 300 | The length. |
| Width | number | 1 … 1000000000 | 100 | The width. |
| Height | number | -1000000000 … 1000000000 | 100 | The height. |
| Shift % | number | -1000000000 … 1000000000 | 0 | Kept for scene compatibility; has no effect. |
| Damping | number | -1000000000 … 1000000000 | 0 | Kept for scene compatibility; has no effect. |
| Positioning | choice | Relative, Absolute | Relative | How the elements are placed along the shape. |
| Direction | choice | Clockwise, Counterclockwise | Clockwise | The direction or order in which the effect runs. |
| Orientation | choice | Left, Center, Right | Left | Kept for scene compatibility; has no effect. |
| Rotation | number | -1000000000 … 1000000000 | 0 | A rotation, in degrees. |
| Align | on/off |  | on | How the elements are aligned to the shape. |
| Justify | on/off |  | off | Kept for scene compatibility; has no effect. |
| Bbox offset | number | 0.1 … 1 | 0.4 | The part of a child's width counted when it is turned to the circle (Align) and when Absolute positioning spreads the children. |

#### CFX Color {#plugin-cfxcolor}

Class `CFxColor` · category ContainerFx · Legacy and Modern.

Container effect: changes the colour of the children one after the other.

*In OBC:* Approximation: the Random order is OBC's own.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Progress % | number | 0 … 10000000 | 0 | How far the effect has run (animate it from 0 to 100). |
| Progress Type | choice | Absolute, Relative | Absolute | Absolute: Progress runs over the effect range; Relative: over the whole text or set of children. |
| Direction | choice | Start, End, Random, Static, Wave, Center, 2 Center | Start | The direction or order in which the effect runs. |
| Interpolate | choice | Linear, Soft | Soft | Linear or soft (eased) transition per element. |
| Effect Range | number | 0 … 10000000 | 1 | How many elements change at the same time. |
| Wave Center Size % | number | 0 … 100 | 25 | The width of the wave centre (Wave direction). |
| Random Seed | integer | 1 … 10000 | 1 | Start value of the random order; another seed gives another order. |
| Container Order | choice | Tree, Horizontal, Vertical | Horizontal | The order of the children: as in the tree or by position. |
| Container Direction | choice | Left, Right | Left | The direction of the order of the children. |
| Start | color |  | #0000FF | The colour of the children before the effect. |
| End | color |  | #FF0000 | The value after the effect. |

#### CFX Explode {#plugin-cfxexplode}

Class `CFxExplode` · category ContainerFx · Legacy and Modern.

Container effect: throws the children apart.

*In OBC:* Approximation: the directions and spin come from OBC's own random generator.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Progress % | number | 0 … 10000000 | 0 | How far the effect has run (animate it from 0 to 100). |
| Progress Type | choice | Absolute, Relative | Absolute | Absolute: Progress runs over the effect range; Relative: over the whole text or set of children. |
| Direction | choice | Start, End, Random, Static, Wave, Center, 2 Center | Start | The direction or order in which the effect runs. |
| Interpolate | choice | Linear, Soft | Soft | Linear or soft (eased) transition per element. |
| Effect Range | number | 0 … 10000000 | 1 | How many elements change at the same time. |
| Wave Center Size % | number | 0 … 100 | 25 | The width of the wave centre (Wave direction). |
| Random Seed | integer | 1 … 10000 | 1 | Start value of the random order; another seed gives another order. |
| Container Order | choice | Tree, Horizontal, Vertical | Horizontal | The order of the children: as in the tree or by position. |
| Container Direction | choice | Left, Right | Left | The direction of the order of the children. |
| Duration | number | 0 … 1e06 | 100 | How far the explosion has run when the effect is complete; longer means the children fly further. |
| Opening Angle | number | 0 … 360 | 180 | The angle of the cone the children fly out in, in degrees (360: in every direction). |
| Angle Rotate X | number | -1e06 … 1e06 | 0 | Tilts the direction of the explosion about the x axis, in degrees. |
| Angle Rotate Y | number | -1e06 … 1e06 | 0 | Turns the direction of the explosion in the picture plane, in degrees. |
| Force | number | 0 … 1e06 | 25 | The speed the children fly out with. |
| Force Spread % | number | 0 … 100 | 100 | How much the speed varies from child to child, in percent (0: all equally fast). |
| Use Axis | choice | X, Y, Z, XY, XZ, YZ, XYZ | XYZ | The axes the effect uses. |
| Gravity | number | -1e06 … 1e06 | 0 | Pulls the flying children down (negative values push them up). |
| Use Rotation | on/off |  | on | Turn the elements as they move. |
| Rotation Force | number | 0 … 1e06 | 10 | How fast the children spin as they fly (Use Rotation). |
| Show Force | on/off |  | off | Kept for scene compatibility; has no effect. |
| Explosion Random Seed | integer | 1 … 10000 | 1 | The start value of the random directions and speeds; another seed gives another explosion. |

#### CFX Jitter Alpha {#plugin-cfxjitteralpha}

Class `CFxJitterAlpha` · category ContainerFx · Legacy and Modern.

Container effect: random alpha per child.

*In OBC:* Approximation: OBC's own random generator.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Progress % | number | 0 … 10000000 | 0 | How far the effect has run (animate it from 0 to 100). |
| Progress Type | choice | Absolute, Relative | Absolute | Absolute: Progress runs over the effect range; Relative: over the whole text or set of children. |
| Direction | choice | Start, End, Random, Static, Wave, Center, 2 Center | Start | The direction or order in which the effect runs. |
| Interpolate | choice | Linear, Soft | Soft | Linear or soft (eased) transition per element. |
| Effect Range | number | 0 … 10000000 | 1 | How many elements change at the same time. |
| Wave Center Size % | number | 0 … 100 | 25 | The width of the wave centre (Wave direction). |
| Random Seed | integer | 1 … 10000 | 1 | Start value of the random order; another seed gives another order. |
| Container Order | choice | Tree, Horizontal, Vertical | Horizontal | The order of the children: as in the tree or by position. |
| Container Direction | choice | Left, Right | Left | The direction of the order of the children. |
| Alpha Min % | number | 0 … 100 | 0 | The lowest alpha a child can get, in percent. |
| Alpha Max % | number | 0 … 100 | 100 | The highest alpha a child can get, in percent. |
| Randomness | number | 0 … 100 | 10 | How much the values vary. |

#### CFX Jitter Color {#plugin-cfxjittercolor}

Class `CFxJitterColor` · category ContainerFx · Legacy and Modern.

Container effect: random colour per child.

*In OBC:* Approximation: OBC's own random generator.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Progress % | number | 0 … 10000000 | 0 | How far the effect has run (animate it from 0 to 100). |
| Progress Type | choice | Absolute, Relative | Absolute | Absolute: Progress runs over the effect range; Relative: over the whole text or set of children. |
| Direction | choice | Start, End, Random, Static, Wave, Center, 2 Center | Start | The direction or order in which the effect runs. |
| Interpolate | choice | Linear, Soft | Soft | Linear or soft (eased) transition per element. |
| Effect Range | number | 0 … 10000000 | 1 | How many elements change at the same time. |
| Wave Center Size % | number | 0 … 100 | 25 | The width of the wave centre (Wave direction). |
| Random Seed | integer | 1 … 10000 | 1 | Start value of the random order; another seed gives another order. |
| Container Order | choice | Tree, Horizontal, Vertical | Horizontal | The order of the children: as in the tree or by position. |
| Container Direction | choice | Left, Right | Left | The direction of the order of the children. |
| Randomness | number | 0 … 100 | 10 | How much the values vary. |
| Start | color |  | #0000FF | The colour the random mix starts from. |
| End | color |  | #FF0000 | The value after the effect. |

#### CFX Jitter Position {#plugin-cfxjitterpos}

Class `CFxJitterPos` · category ContainerFx · Legacy and Modern.

Container effect: random offset per child.

*In OBC:* Approximation: OBC's own random generator.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Progress % | number | 0 … 10000000 | 0 | How far the effect has run (animate it from 0 to 100). |
| Progress Type | choice | Absolute, Relative | Absolute | Absolute: Progress runs over the effect range; Relative: over the whole text or set of children. |
| Direction | choice | Start, End, Random, Static, Wave, Center, 2 Center | Start | The direction or order in which the effect runs. |
| Interpolate | choice | Linear, Soft | Soft | Linear or soft (eased) transition per element. |
| Effect Range | number | 0 … 10000000 | 1 | How many elements change at the same time. |
| Wave Center Size % | number | 0 … 100 | 25 | The width of the wave centre (Wave direction). |
| Random Seed | integer | 1 … 10000 | 1 | Start value of the random order; another seed gives another order. |
| Container Order | choice | Tree, Horizontal, Vertical | Horizontal | The order of the children: as in the tree or by position. |
| Container Direction | choice | Left, Right | Left | The direction of the order of the children. |
| Use Axis | choice | X, Y, Z, XY, XZ, YZ, XYZ | XY | The axes the effect uses. |
| Lock Axis | on/off |  | on | Use the same value on every axis. |
| Range | number | 0 … 1e06 | 10 | How far the children may move, on every axis used (Lock Axis on). |
| Randomness | number | 0 … 999.9 | 2 | How much the values vary. |
| Range X | number | 0 … 1e06 | 10 | How far the children may move on x (Lock Axis off). |
| Randomness X | number | 0 … 999.9 | 2 | How much the values vary on X. |
| Range Y | number | 0 … 1e06 | 10 | How far the children may move on y (Lock Axis off). |
| Randomness Y | number | 0 … 999.9 | 2 | How much the values vary on Y. |
| Range Z | number | 0 … 1e06 | 0 | How far the children may move on z (Lock Axis off). |
| Randomness Z | number | 0 … 999.9 | 2 | How much the values vary on Z. |

#### CFX Jitter Scale {#plugin-cfxjitterscale}

Class `CFxJitterScale` · category ContainerFx · Legacy and Modern.

Container effect: random scale per child.

*In OBC:* Approximation: OBC's own random generator.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Progress % | number | 0 … 10000000 | 0 | How far the effect has run (animate it from 0 to 100). |
| Progress Type | choice | Absolute, Relative | Absolute | Absolute: Progress runs over the effect range; Relative: over the whole text or set of children. |
| Direction | choice | Start, End, Random, Static, Wave, Center, 2 Center | Start | The direction or order in which the effect runs. |
| Interpolate | choice | Linear, Soft | Soft | Linear or soft (eased) transition per element. |
| Effect Range | number | 0 … 10000000 | 1 | How many elements change at the same time. |
| Wave Center Size % | number | 0 … 100 | 25 | The width of the wave centre (Wave direction). |
| Random Seed | integer | 1 … 10000 | 1 | Start value of the random order; another seed gives another order. |
| Container Order | choice | Tree, Horizontal, Vertical | Horizontal | The order of the children: as in the tree or by position. |
| Container Direction | choice | Left, Right | Left | The direction of the order of the children. |
| Anchor Horizontal | choice | Left, Center, Right | Center | The horizontal point each element turns or scales about. |
| Anchor Vertical | choice | Top, Center, Bottom | Center | The vertical point each element turns or scales about. |
| Use Axis | choice | X, Y, Z, XY, XZ, YZ, XYZ | XY | The axes the effect uses. |
| Lock Axis | on/off |  | on | Use the same value on every axis. |
| Min | number | 0 … 1e06 | 0.5 | The smallest scale a child can get, on every axis used (Lock Axis on). |
| Max | number | 0 … 1e06 | 1.5 | The largest scale a child can get, on every axis used (Lock Axis on). |
| Randomness | number | 0 … 999.9 | 0.2 | How much the values vary. |
| Min X | number | 0 … 1e06 | 0.5 | The smallest scale on x (Lock Axis off). |
| Max X | number | 0 … 1e06 | 1.5 | The largest scale on x (Lock Axis off). |
| Randomness X | number | 0 … 999.9 | 0.2 | How much the values vary on X. |
| Min Y | number | 0 … 1e06 | 0.5 | The smallest scale on y (Lock Axis off). |
| Max Y | number | 0 … 1e06 | 1.5 | The largest scale on y (Lock Axis off). |
| Randomness Y | number | 0 … 999.9 | 0.2 | How much the values vary on Y. |
| Min Z | number | 0 … 1e06 | 0.5 | The smallest scale on z (Lock Axis off). |
| Max Z | number | 0 … 1e06 | 1.5 | The largest scale on z (Lock Axis off). |
| Randomness Z | number | 0 … 999.9 | 0.1 | How much the values vary on Z. |

#### CFX Rotate {#plugin-cfxrotate}

Class `CFxRotate` · category ContainerFx · Legacy and Modern.

Container effect: turns the children one after the other.

*In OBC:* Approximation: the Random order is OBC's own.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Progress % | number | 0 … 10000000 | 0 | How far the effect has run (animate it from 0 to 100). |
| Progress Type | choice | Absolute, Relative | Absolute | Absolute: Progress runs over the effect range; Relative: over the whole text or set of children. |
| Direction | choice | Start, End, Random, Static, Wave, Center, 2 Center | Start | The direction or order in which the effect runs. |
| Interpolate | choice | Linear, Soft | Soft | Linear or soft (eased) transition per element. |
| Effect Range | number | 0 … 10000000 | 1 | How many elements change at the same time. |
| Wave Center Size % | number | 0 … 100 | 25 | The width of the wave centre (Wave direction). |
| Random Seed | integer | 1 … 10000 | 1 | Start value of the random order; another seed gives another order. |
| Container Order | choice | Tree, Horizontal, Vertical | Horizontal | The order of the children: as in the tree or by position. |
| Container Direction | choice | Left, Right | Left | The direction of the order of the children. |
| Anchor Horizontal | choice | Left, Center, Right | Center | The horizontal point each element turns or scales about. |
| Anchor Vertical | choice | Top, Center, Bottom | Center | The vertical point each element turns or scales about. |
| Use Axis | choice | X, Y, Z | X | The axes the effect uses. |
| Begin | number | -1e06 … 1e06 | -90 | The value before the effect. |
| End | number | -1e06 … 1e06 | 0 | The value after the effect. |

#### CFX Scale {#plugin-cfxscale}

Class `CFxScale` · category ContainerFx · Legacy and Modern.

Container effect: scales the children one after the other.

*In OBC:* Approximation: the Random order is OBC's own.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Progress % | number | 0 … 10000000 | 0 | How far the effect has run (animate it from 0 to 100). |
| Progress Type | choice | Absolute, Relative | Absolute | Absolute: Progress runs over the effect range; Relative: over the whole text or set of children. |
| Direction | choice | Start, End, Random, Static, Wave, Center, 2 Center | Start | The direction or order in which the effect runs. |
| Interpolate | choice | Linear, Soft | Soft | Linear or soft (eased) transition per element. |
| Effect Range | number | 0 … 10000000 | 1 | How many elements change at the same time. |
| Wave Center Size % | number | 0 … 100 | 25 | The width of the wave centre (Wave direction). |
| Random Seed | integer | 1 … 10000 | 1 | Start value of the random order; another seed gives another order. |
| Container Order | choice | Tree, Horizontal, Vertical | Horizontal | The order of the children: as in the tree or by position. |
| Container Direction | choice | Left, Right | Left | The direction of the order of the children. |
| Anchor Horizontal | choice | Left, Center, Right | Center | The horizontal point each element turns or scales about. |
| Anchor Vertical | choice | Top, Center, Bottom | Center | The vertical point each element turns or scales about. |
| Use Axis | choice | X, Y, Z, XY, XZ, YZ, XYZ | Y | The axes the effect uses. |
| Lock Axis | on/off |  | on | Use the same value on every axis. |
| Begin | number | 0 … 1e06 | 0 | The value before the effect. |
| End | number | 0 … 1e06 | 1 | The value after the effect. |
| Begin X | number | 0 … 1e06 | 0 | The X value before the effect. |
| End X | number | 0 … 1e06 | 1 | The X value after the effect. |
| Begin Y | number | 0 … 1e06 | 0 | The Y value before the effect. |
| End Y | number | 0 … 1e06 | 1 | The Y value after the effect. |
| Begin Z | number | 0 … 1e06 | 0 | The Z value before the effect. |
| End Z | number | 0 … 1e06 | 1 | The Z value after the effect. |

#### CFX++ {#plugin-cfxplusplus}

Class `CFxPlusPlus` · category ContainerFx · Legacy and Modern.

Container effect: moves, scales and turns the children along curves as Progress runs.

*In OBC:* Approximation: without a Pathfinder on the container the default curve is used.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Progress % | number | 0 … 10000000 | 0 | How far the effect has run (animate it from 0 to 100). |
| Progress Type | choice | Absolute, Relative | Absolute | Absolute: Progress runs over the effect range; Relative: over the whole text or set of children. |
| Direction | choice | Start, End, Random, Static, Wave, Center, 2 Center | Start | The direction or order in which the effect runs. |
| Interpolate | choice | Linear, Soft | Soft | Linear or soft (eased) transition per element. |
| Effect Range | number | 0 … 10000000 | 1 | How many elements change at the same time. |
| Wave Center Size % | number | 0 … 100 | 25 | The width of the wave centre (Wave direction). |
| Random Seed | integer | 1 … 10000 | 1 | Start value of the random order; another seed gives another order. |
| Container Order | choice | Tree, Horizontal, Vertical | Horizontal | The order of the children: as in the tree or by position. |
| Container Direction | choice | Left, Right | Left | The direction of the order of the children. |
| Path Position | number | -100000 … 100000 | 0 | Where on the path, in percent. |
| Scheme Type | choice | In -\> In, In -\> Out, Out -\> In, Out -\> Out | In -\> Out | Where the children sit on the path. In -\> In and In -\> Out: they start at Path Position and spread forward; Out -\> In and Out -\> Out: they spread backwards and end at Path Position. |
| Position Wrap | choice | Extrapolate, Clamp, Repeat, ContainerFx | Extrapolate | Beyond the ends: interpolate, stop at the end or repeat. |
| Scale x curve | text |  | "0.0 0.5 1.0 0.5" | The curve of the x scale over the effect. |
| Scale y curve | text |  | "0.0 0.5 1.0 0.5" | The curve of the y scale over the effect. |
| Scale Z curve | text |  | "0.0 0.5 1.0 0.5" | The curve of the Z scale over the effect. |
| Scale x curve | text |  | "0.0 0.5 1.0 0.5" | The curve of the x scale over the effect. |
| Scale y curve | text |  | "0.0 0.5 1.0 0.5" | The curve of the y scale over the effect. |
| Scale Z curve | text |  | "0.0 0.5 1.0 0.5" | The curve of the Z scale over the effect. |
| Alpha curve | text |  | "0.0 1.0 1.0 1.0" | The curve of the alpha over the path, as pairs of path position (0 to 1) and alpha (0 to 1). |
| Rotate X | number | -360 … 360 | 0 | Kept for scene compatibility; has no effect. |
| Rotate Y | number | -360 … 360 | 0 | Kept for scene compatibility; has no effect. |
| Rotate Z | number | -360 … 360 | 0 | Kept for scene compatibility; has no effect. |
| Offset | number | -1e06 … 1e06 | 0 | An offset. |
| Spread % | number | 0 … 1e06 | 50 | How much of the path the children are spread over, in percent, from the first child to the last. |
| Auto Align | integer | 0 … 2 | 0 | Above 0, turns every child to the direction of the path. |
| Max X Scale | number | 0 … 1000 | 2 | The x scale a child gets where the x scale curve is 1. |
| Max Y Scale | number | 0 … 1000 | 2 | The y scale a child gets where the y scale curve is 1. |
| Max Z Scale | number | 0 … 1000 | 2 | The z scale a child gets where the z scale curve is 1. |
| Max X Rotation | number | 0 … 3600 | 360 | The rotation about x, in degrees, a child gets where its rotation curve is 1. |
| Max Y Rotation | number | 0 … 3600 | 360 | The rotation about y, in degrees, a child gets where its rotation curve is 1. |
| Max Z Rotation | number | 0 … 3600 | 360 | The rotation about z, in degrees, a child gets where its rotation curve is 1. |
| Color | text |  | "0.0 1.0 1.0 1.0 1.0 1.0 1.0 1.0" | The colour. |
| EnablePosition | choice | Off, Spline, Global | Spline | Off: the children keep their own positions; Spline and Global: they are placed on the path. |
| EnableScale | choice | Off, Spline, Global | Spline | Off: the children keep their own scale; Spline and Global: they are scaled by the scale curves. |
| EnableRotation | choice | Off, Spline, Global | Spline | Off: the children keep their own rotation; Spline and Global: they are turned by the rotation curves. |
| EnableColor | choice | Off, Spline, Global | Spline | Off: the children keep their own colour; Spline and Global: children without a material take the colour curve. |
| EnableAlpha | choice | Off, Spline, Global | Spline | Off: the children keep their own alpha; Spline and Global: they take the alpha curve. |
| Return Value | text |  |  | Kept for scene compatibility; has no effect. |
| scale\_x\_spline | button |  |  | Kept for scene compatibility; has no effect. |
| scale\_y\_spline | button |  |  | Kept for scene compatibility; has no effect. |
| scale\_z\_spline | button |  |  | Kept for scene compatibility; has no effect. |
| rotation\_x\_spline | button |  |  | Kept for scene compatibility; has no effect. |
| rotation\_y\_spline | button |  |  | Kept for scene compatibility; has no effect. |
| rotation\_z\_spline | button |  |  | Kept for scene compatibility; has no effect. |
| alpha\_spline | button |  |  | Kept for scene compatibility; has no effect. |
| reset\_rotation\_x | button |  |  | Kept for scene compatibility; has no effect. |
| reset\_rotation\_x | button |  |  | Kept for scene compatibility; has no effect. |
| reset\_rotation\_x | button |  |  | Kept for scene compatibility; has no effect. |
| reset\_scale\_x | button |  |  | Kept for scene compatibility; has no effect. |
| reset\_scale\_x | button |  |  | Kept for scene compatibility; has no effect. |
| reset\_scale\_x | button |  |  | Kept for scene compatibility; has no effect. |
| reset\_alpha | button |  |  | Kept for scene compatibility; has no effect. |

### Control {#plugins-container-control}

#### Control Action {#plugin-controlaction}

Class `ControlAction` · category Control · Legacy and Modern.

Template field: a value from the template runs an action (commands).

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Field Identifier | text |  |  | The id of the template field (the name OBC Control and templates use). |
| Description | text |  |  | The label of the field in a template. |
| Show Only in Expert Mode | on/off |  | off | Show the field only in the expert view of a template. |
| Input value | text |  | "0" | The value the template writes; the plugin passes it on. |
| Notify Only When Value Change | on/off |  | off | Run the action only when the input differs from the previous one. |
| Action Type | choice | Viz Command, ControlObject Command | Viz Command | What the action is: commands, a director, a script. |
| Action | text |  |  | The commands run. |

#### Control ActionTable {#plugin-controlactiontable}

Class `ControlActionTable` · category Control · Legacy and Modern.

Template field: runs the action of the row whose value matches the input.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Field Identifier | text |  |  | The id of the template field (the name OBC Control and templates use). |
| Description | text |  |  | The label of the field in a template. |
| Show Only in Expert Mode | on/off |  | off | Show the field only in the expert view of a template. |
| Input value | text |  | "0" | The value the template writes; the plugin passes it on. |
| Notify Only When Value Change | on/off |  | off | Run the actions only when the input differs from the previous one. |
| Action Type | choice | Viz Command, ControlObject Command | Viz Command | What the action is: commands, a director, a script. |
| Value 1 … Value 10 | text |  |  | One for each of 10 entries. |
| Action 1 … Action 10 | text |  |  | The commands run. |
| Default Action | text |  |  | The action run when no row's value matches the input. |

#### Control Bars {#plugin-controlbars}

Class `ControlBars` · category Control · Legacy and Modern.

Template fields for the values of the bars below.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Field Identifier | text |  |  | The id of the template field (the name OBC Control and templates use). |
| Description | text |  |  | The label of the field in a template. |
| Show Only in Expert Mode | on/off |  | off | Show the field only in the expert view of a template. |
| First Bar Field ID | integer | 0 … 99 | 0 | The number of the first bar field; the fields are numbered from here (00, 01, …). |
| Last Bar Field ID | integer | 0 … 99 | 10 | The number of the last bar field. |
| Expose Bars Max/Total value | on/off |  | on | Also offer the maximum (total) value of the bars as a template field. |

#### Control Chart {#plugin-controlchart}

Class `ControlChart` · category Control · Legacy and Modern.

Template field: a table of values for a chart.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Field Identifier | text |  |  | The id of the template field (the name OBC Control and templates use). |
| Description | text |  |  | The label of the field in a template. |
| Show Only in Expert Mode | on/off |  | off | Show the field only in the expert view of a template. |
| Custom column identifiers | on/off |  | off | Kept for scene compatibility; has no effect. |
| Column identifiers | text |  | "Y" | Kept for scene compatibility; has no effect. |
| Custom Number of exposed Rows | on/off |  | off | Show the number of rows set below instead of the chart's current number of values. |
| Number of exposed Rows | integer | 0 … 65536 | 0 | The number of rows the template shows (filled in from the chart unless set by hand). |
| Mutable Number of Rows | on/off |  | on | Let the template add and remove rows. |
| Custom minimum Number of Rows | on/off |  | off | Use the minimum number of rows set below instead of 0. |
| Minimum Number of Rows | integer | 0 … 65536 | 0 | The fewest rows the template allows. |
| Custom maximum Number of Rows | on/off |  | off | Use the maximum number of rows set below instead of the chart's own limit. |
| Maximum Number of Rows | integer | 0 … 65536 | 0 | The most rows the template allows. |
| Refresh | button |  |  | Reads the inputs again. |

#### Control Clock {#plugin-controlclock}

Class `ControlClock` · category Control · Legacy and Modern.

Template field: controls a clock (start, stop, limit, direction).

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Field Identifier | text |  |  | The id of the template field (the name OBC Control and templates use). |
| Description | text |  |  | The label of the field in a template. |
| Show Only in Expert Mode | on/off |  | off | Show the field only in the expert view of a template. |
| Expose limit | on/off |  | off | Kept for scene compatibility; has no effect. |
| Expose direction | on/off |  | off | Kept for scene compatibility; has no effect. |
| Action | choice | Set, Set & Start | Set | The commands run. |
| Input value | text |  |  | The value the template writes; the plugin passes it on. |
| Refresh | button |  |  | Reads the inputs again. |

#### Control Condition {#plugin-controlcondition}

Class `ControlCondition` · category Control · Legacy and Modern.

Template field: runs commands when the input meets a condition (otherwise, optionally, others).

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Field Identifier | text |  |  | The id of the template field (the name OBC Control and templates use). |
| Description | text |  |  | The label of the field in a template. |
| Show Only in Expert Mode | on/off |  | off | Show the field only in the expert view of a template. |
| Input value | text |  | "0" | The value the template writes; the plugin passes it on. |
| Format | choice | Number, Text | Text | How the value is read (one number, a vector, …). |
| Condition | choice | \<, \>, \<=, \>=, = | = | How the input is compared with Arguments as numbers (with the Text format only equality counts). |
| Arguments | text |  |  | The value the input is compared with. |
| Action Type | choice | Viz Command, ControlObject Command | Viz Command | What the action is: commands, a director, a script. |
| Action | text |  |  | The commands run. |
| Use else commands | on/off |  | off | Run the else action when the condition does not hold. |
| Else Action | text |  |  | The commands run when the condition does not hold, separated by semicolons. |

#### Control Container {#plugin-controlcontainer}

Class `ControlContainer` · category Control · Legacy and Modern.

Template fields for its container: visibility, object, position, rotation, scale.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Field Identifier | text |  |  | The id of the template field (the name OBC Control and templates use). |
| Description | text |  |  | The label of the field in a template. |
| Show Only in Expert Mode | on/off |  | off | Show the field only in the expert view of a template. |
| Expose Visibility | on/off |  | off | Let the template switch the container on and off. |
| Expose Object | on/off |  | off | Let the template change the container's object (geometry). |
| Expose X Position | on/off |  | off | Let the template change the X position. |
| Minimum X Position | number | -1000000 … 1000000 | -1000000 | The smallest X position the template allows. |
| Maximum X Position | number | -1000000 … 1000000 | 1000000 | The largest X position the template allows. |
| Expose Y Position | on/off |  | off | Let the template change the Y position. |
| Minimum Y Position | number | -1000000 … 1000000 | -1000000 | The smallest Y position the template allows. |
| Maximum Y Position | number | -1000000 … 1000000 | 1000000 | The largest Y position the template allows. |
| Expose Z Position | on/off |  | off | Let the template change the Z position. |
| Minimum Z Position | number | -1000000 … 1000000 | -1000000 | The smallest Z position the template allows. |
| Maximum Z Position | number | -1000000 … 1000000 | 1000000 | The largest Z position the template allows. |
| Position Stop Keyframe | text |  |  | The name of a stop key frame; the template then changes the position stored in that key instead of the container's own. |
| Expose X Rotation | on/off |  | off | Let the template change the X rotation. |
| Minimum X Rotation | number | -1000000 … 1000000 | -360 | The smallest X rotation the template allows. |
| Maximum X Rotation | number | -1000000 … 1000000 | 360 | The largest X rotation the template allows. |
| Expose Y Rotation | on/off |  | off | Let the template change the Y rotation. |
| Minimum Y Rotation | number | -1000000 … 1000000 | -360 | The smallest Y rotation the template allows. |
| Maximum Y Rotation | number | -1000000 … 1000000 | 360 | The largest Y rotation the template allows. |
| Expose Z Rotation | on/off |  | off | Let the template change the Z rotation. |
| Minimum Z Rotation | number | -1000000 … 1000000 | -360 | The smallest Z rotation the template allows. |
| Maximum Z Rotation | number | -1000000 … 1000000 | 360 | The largest Z rotation the template allows. |
| Rotation Stop Keyframe | text |  |  | The name of a stop key frame; the template then changes the rotation stored in that key instead of the container's own. |
| Expose X Scaling | on/off |  | off | Let the template change the X scaling. |
| Minimum X Scaling | number | -1000000 … 1000000 | 0 | The smallest X scaling the template allows. |
| Maximum X Scaling | number | -1000000 … 1000000 | 1000000 | The largest X scaling the template allows. |
| Expose Y Scaling | on/off |  | off | Let the template change the Y scaling. |
| Minimum Y Scaling | number | -1000000 … 1000000 | 0 | The smallest Y scaling the template allows. |
| Maximum Y Scaling | number | -1000000 … 1000000 | 1000000 | The largest Y scaling the template allows. |
| Expose Z Scaling | on/off |  | off | Let the template change the Z scaling. |
| Minimum Z Scaling | number | -1000000 … 1000000 | 0 | The smallest Z scaling the template allows. |
| Maximum Z Scaling | number | -1000000 … 1000000 | 1000000 | The largest Z scaling the template allows. |
| Scaling Stop Keyframe | text |  |  | The name of a stop key frame; the template then changes the scaling stored in that key instead of the container's own. |

#### Control Data Pool {#plugin-controldatapool}

Class `ControlDatapool` · category Control · Legacy and Modern.

Template field whose value is written to a DataPool field.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Field Identifier | text |  |  | The id of the template field (the name OBC Control and templates use). |
| Description | text |  |  | The label of the field in a template. |
| Show Only in Expert Mode | on/off |  | off | Show the field only in the expert view of a template. |
| DataPool variable | text |  |  | The DataPool field the template's value is written to (Variable). |
| Variable scope | choice | Local, Global | Global | Global: write the value to the DataPool field; Local: the value is not visible in the DataPool. |
| Input value | text |  |  | The value the template writes; the plugin passes it on. |
| Control type | choice | Variable, Field Name | Variable | Variable: the value is written to the DataPool variable; Field Name: the value becomes the field name of the container's Data Structure. |
| Copy Values only | on/off |  | off | Kept for scene compatibility; has no effect. |
| DP node type | choice | DataObject, DataStructure | DataObject | Kept for scene compatibility; has no effect. |
| Variable type | choice | Text, Number, Image, Object, Material | Text | The kind of value the template edits: text, a number, an image, an object or a material. |
| Minimum | number | -1000 … 1000 | -25 | The smallest number the template allows (Number). |
| Maximum | number | -1000 … 1000 | 25 | The largest number the template allows (Number). |
| Prefix | text |  |  | Text put before the value. |
| Suffix | text |  |  | Text put after the value. |
| Refresh | button |  |  | Reads the inputs again. |

#### Control DataAction {#plugin-controldataaction}

Class `ControlDataAction` · category Control · Legacy and Modern.

Template field: binds the container's Data Action to another field (prefix and suffix).

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Field Identifier | text |  |  | The id of the template field (the name OBC Control and templates use). |
| Description | text |  |  | The label of the field in a template. |
| Show Only in Expert Mode | on/off |  | off | Show the field only in the expert view of a template. |
| Input value | text |  | "1.0" | The value the template writes; the plugin passes it on. |
| Prefix | text |  |  | Text put before the value. |
| Postfix | text |  |  | Text put after the input to make the field name the container's Data Action listens to. |

#### Control DPObject {#plugin-controldpobject}

Class `ControlDPObject` · category Control · Legacy and Modern.

Template field for a DataPool object, with its structure.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Field Identifier | text |  |  | The id of the template field (the name OBC Control and templates use). |
| Description | text |  |  | The label of the field in a template. |
| Show Only in Expert Mode | on/off |  | off | Show the field only in the expert view of a template. |
| Input value is: | choice | Object to COPY, Object to LINK, Direct VALUES | Object to COPY | Kept for scene compatibility; has no effect. |
| Input value | text |  |  | The value the template writes; the plugin passes it on. |
| Direct VALUES | text |  |  | Kept for scene compatibility; has no effect. |
| Value is from table | on/off |  | off | Kept for scene compatibility; has no effect. |
| Table Name | text |  |  | Kept for scene compatibility; has no effect. |

#### Control Geom {#plugin-controlgeom}

Class `ControlGeom` · category Control · Legacy and Modern.

Template field: loads a geometry asset into the container.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Field Identifier | text |  |  | The id of the template field (the name OBC Control and templates use). |
| Description | text |  |  | The label of the field in a template. |
| Show Only in Expert Mode | on/off |  | off | Show the field only in the expert view of a template. |
| Geom location prefix | text |  |  | Text put before the input to make the location of the object loaded, such as a folder. |
| Input value | text |  |  | The value the template writes; the plugin passes it on. |
| Deny Browsing Upwards | on/off |  | off | Do not let the template pick assets above the given folder. |
| Refresh | button |  |  | Reads the inputs again. |

#### Control Hide-In-Range {#plugin-controlhideinrange}

Class `ControlHideInRange` · category Control · Legacy and Modern.

Template field: shows or hides its container when the input is inside a range.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Field Identifier | text |  |  | The id of the template field (the name OBC Control and templates use). |
| Description | text |  |  | The label of the field in a template. |
| Show Only in Expert Mode | on/off |  | off | Show the field only in the expert view of a template. |
| Input value | text |  |  | The value the template writes; the plugin passes it on. |
| Lower range bound | number |  | -10 | The lowest input that counts as in the range. |
| Upper range bound | number |  | 10 | The highest input that counts as in the range. |
| Expose range bound | on/off |  | off | Also offer the two range bounds as template fields. |
| Visibility in range | choice | Hide, Show | Show | Show: the container is visible while the input is in the range; Hide: it is hidden then. |

#### Control Hide-On-Empty {#plugin-controlhideonempty}

Class `ControlHideOnEmpty` · category Control · Legacy and Modern.

Template field: hides its container when the input is empty (or zero).

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Field Identifier | text |  |  | The id of the template field (the name OBC Control and templates use). |
| Description | text |  |  | The label of the field in a template. |
| Show Only in Expert Mode | on/off |  | off | Show the field only in the expert view of a template. |
| Input value | text |  |  | The value the template writes; the plugin passes it on. |
| Treat input as numerical (hide on zero) | on/off |  | on | Also hide the container when the input is 0. |

#### Control Image {#plugin-controlimage}

Class `ControlImage` · category Control · Legacy and Modern.

Template field: the container's texture image, with its position and scale.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Field Identifier | text |  |  | The id of the template field (the name OBC Control and templates use). |
| Description | text |  |  | The label of the field in a template. |
| Show Only in Expert Mode | on/off |  | off | Show the field only in the expert view of a template. |
| Expose Image Position | on/off |  | off | Let the template move the image. |
| Expose Image Scaling | on/off |  | off | Let the template scale the image. |
| Set MaterialDefinition BaseColor | on/off |  | off | In Modern scenes, put the image in the base colour. |
| Set MaterialDefinition Emissive | on/off |  | off | In Modern scenes, put the image in the emissive colour. |
| Set TextureSlot properties | on/off |  | off | Put the image in a texture slot. |
| Deny Browsing Upwards | on/off |  | off | Do not let the template pick assets above the given folder. |
| Expose as text | on/off |  | off | Show the field as a text (the image's path). |
| Image location prefix | text |  |  | The folder the images are chosen from. |
| Input value | text |  |  | The value the template writes; the plugin passes it on. |
| Input Texture Postion | text |  |  | The position the template writes. |
| Input Texture Scaling | text |  |  | The scaling the template writes. |
| Use shared memory placeholders | on/off |  | off | Kept for scene compatibility; has no effect. |
| Default Image | image |  |  | The image when the field is empty. |
| Slot Container | container |  |  | The container of the texture slot. |
| Slot Name | text |  |  | The name of the texture slot. |
| Refresh | button |  |  | Reads the inputs again. |

#### Control Keyframe {#plugin-controlkeyframe}

Class `ControlKeyframe` · category Control · Legacy and Modern.

Template field: the value of a named key frame (for example the length of a bar).

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Field Identifier | text |  |  | The id of the template field (the name OBC Control and templates use). |
| Description | text |  |  | The label of the field in a template. |
| Show Only in Expert Mode | on/off |  | off | Show the field only in the expert view of a template. |
| Expose time | on/off |  | off | Let the template change the key frame's time too. |
| Control parent | on/off |  | off | Use the parent container's director. |
| Minimum input | number |  | 0 | The input that maps to the minimum value. |
| Maximum input | number |  | 100 | The input that maps to the maximum value. |
| Minimum value | number |  | 0 | The value written for the minimum input. |
| Maximum value | number |  | 100 | The value written for the maximum input. |
| Input value | text |  | "1.0" | The value the template writes; the plugin passes it on. |
| Keyframe time | text |  |  | The time the template writes. |
| Keyframe | text |  |  | The key frame the value goes to. |

#### Control List {#plugin-controllist}

Class `ControlList` · category Control · Legacy and Modern.

Template field: a table of rows for the sub-containers.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Field Identifier | text |  |  | The id of the template field (the name OBC Control and templates use). |
| Description | text |  |  | The label of the field in a template. |
| Show Only in Expert Mode | on/off |  | off | Show the field only in the expert view of a template. |
| Custom Number of exposed Rows | on/off |  | off | Show only the number of rows set below; the other rows are hidden. |
| Number of exposed Rows | integer | 0 … 65536 | 0 | The number of rows shown (filled in with the number of rows unless set by hand). |
| Mutable Number of Rows | on/off |  | on | Let the template add and remove rows; off: the template always has Number of exposed Rows rows. |
| Custom minimum Number of Rows | on/off |  | off | Use the minimum number of rows set below instead of 0. |
| Minimum Number of Rows | integer | 0 … 65536 | 0 | The fewest rows the template allows. |
| Custom maximum Number of Rows | on/off |  | off | Use the maximum number of rows set below instead of the number of rows in the scene. |
| Maximum Number of Rows | integer | 0 … 65536 | 65536 | The most rows the template allows. |
| Refresh | button |  |  | Reads the inputs again. |

#### Control Material {#plugin-controlmaterial}

Class `ControlMaterial` · category Control · Legacy and Modern.

Template field: the container's material.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Field Identifier | text |  |  | The id of the template field (the name OBC Control and templates use). |
| Description | text |  |  | The label of the field in a template. |
| Show Only in Expert Mode | on/off |  | off | Show the field only in the expert view of a template. |
| Material | text |  |  | The material given to the container: a material of the database (in Modern scenes a material definition). |
| Deny Browsing Upwards | on/off |  | off | Do not let the template pick assets above the given folder. |

#### Control Multi-Hop {#plugin-controlmultihop}

Class `ControlMultiHop` · category Control · Legacy and Modern.

Template field: the XML of a hops manager.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Field Identifier | text |  |  | The id of the template field (the name OBC Control and templates use). |
| Description | text |  |  | The label of the field in a template. |
| Show Only in Expert Mode | on/off |  | off | Show the field only in the expert view of a template. |
| XML | text |  |  | Kept for scene compatibility; has no effect. |
| Refresh | button |  |  | Reads the inputs again. |

#### Control Number {#plugin-controlnum}

Class `ControlNum` · category Control · Legacy and Modern.

Template field: a number, formatted (separators, sign, decimals) into a text.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Field Identifier | text |  |  | The id of the template field (the name OBC Control and templates use). |
| Description | text |  |  | The label of the field in a template. |
| Show Only in Expert Mode | on/off |  | off | Show the field only in the expert view of a template. |
| Minimum input | number |  | 0 | The input that maps to the minimum value. |
| Maximum input | number |  | 100 | The input that maps to the maximum value. |
| Input value | text |  | "1.0" | The value the template writes; the plugin passes it on. |
| Show verbatim | on/off |  | off | Write the input exactly as given, without formatting it as a number. |
| Thousand separator | text |  | "," | The text between the thousands (1,000,000). |
| Plus prefix | text |  |  | The text put before positive numbers. |
| Minus prefix | text |  | "-" | The text put before negative numbers. |
| Suffix | text |  |  | Text put after the value. |
| Decimal point | text |  | "." | The text between the whole number and the decimals. |
| Decimal Places | integer | 0 … 8 | 2 | The number of decimals. |
| Leading zero | on/off |  | on | Write the 0 before the decimal point of numbers below 1 (0.5 instead of .5). |
| Zero replacement | text |  |  | The text written instead of a zero value (empty: the number). |
| Under replacement | text |  |  | The text written when the input is below Minimum input (empty: the minimum is written). |
| Over replacement | text |  |  | The text written when the input is above Maximum input (empty: the maximum is written). |

#### Control Object {#plugin-controlobject}

Class `ControlObject` · category Control · Legacy and Modern.

The root of a template: holds the list of the scene's template fields and answers the commands that fill them. OBC Control reads the fields from it.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Description | text |  |  | The name of the template. |
| Transition Logic | on/off |  | off | Use the scene as a layer of a transition logic set. |
| Layer identifier | text |  |  | The layer of the transition logic. |
| State identifier | text |  |  | The state of the transition logic. |
| Background scene | text |  |  | The background scene of the transition logic. |
| Filter Continues | on/off |  | off | Skip continue points that only a filter would use. |
| Viz Layer | choice | FRONT, MIDDLE, BACK | MIDDLE | The layer the scene plays in: front, middle or back. |
| Use All Directors | on/off |  | on | Play every director on take, not only the default one. |
| Show advanced | on/off |  | off | Show the advanced parameters. |
| Enable GFX subscene | on/off |  | off | Take fields from a subscene too. |
| Subscene field definition | choice | Merge, Merged subfield, Subfields | Merge | How the subscene's fields appear: merged or as subfields. |
| Subscene field id/prefix | text |  | "gfx" | The prefix of the subscene's fields. |
| Use custom duration | on/off |  | off | Give the template a fixed duration. |
| Duration | number | ≥ 0 | 5 | The duration, in seconds. |
| Bind with Unreal Engine | on/off |  | off | Kept for scene compatibility; has no effect. |
| Refresh UE Control Objects | button |  |  | Kept for scene compatibility; has no effect. |
| Namespace prefix | text |  |  | A prefix for the field ids. |
| Script (deprecated) | text |  |  | Kept for scene compatibility; has no effect. |
| Channel | text |  |  | The channel name of the template. |
| (text box) | text (several lines) |  | "\# Format: \#   key:location:type:min:m…" | Extra template fields written by hand, one per line as key:location:type:min:max:maxchar:description; lines starting with \# are comments. |
| Remap fields | on/off |  | off | Map field ids to other names. |
| (text box) | text (several lines) |  |  | Kept for scene compatibility; has no effect. |
| Input command/request | text |  |  | The command interface: a request to the template. |
| Result | text |  |  | The answer to the request. |
| Error | text |  |  | The error of the request. |
| Pending Result Chunks | integer | 0 … 100000 | 0 | Kept for scene compatibility; has no effect. |
| (text box) | text (several lines) |  |  | Kept for scene compatibility; has no effect. |
| Store Stop Points | button |  |  | Remembers the stop points of the directors. |
| Restore Stop Points | button |  |  | Restores the remembered stop points. |

#### Control Omo {#plugin-controlomo}

Class `ControlOmo` · category Control · Legacy and Modern.

Template field: which child an Omo plugin shows.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Field Identifier | text |  |  | The id of the template field (the name OBC Control and templates use). |
| Description | text |  |  | The label of the field in a template. |
| Show Only in Expert Mode | on/off |  | off | Show the field only in the expert view of a template. |
| Minimum value | integer | 0 … 1000 | 0 | The value written for the minimum input. |
| Maximum value | integer | 0 … 1000 | 1000 | The value written for the maximum input. |

#### Control Parameter {#plugin-controlparameter}

Class `ControlParameter` · category Control · Legacy and Modern.

Template field: any property of the container (position, a plugin parameter, …), with scaling of the input.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Field Identifier | text |  |  | The id of the template field (the name OBC Control and templates use). |
| Description | text |  |  | The label of the field in a template. |
| Show Only in Expert Mode | on/off |  | off | Show the field only in the expert view of a template. |
| Parameter | text |  | "TRANSFORMATION\*SCALING\*Y (for example)" | The property the value goes to. |
| Input value | text |  | "1.0" | The value the template writes; the plugin passes it on. |
| Data Type | choice | Text, Integer, Float, Image, Object, Material | Float | The kind of value: text, integer, number, image, object or material. |
| Use shared memory placeholders | on/off |  | off | Kept for scene compatibility; has no effect. |
| Normalize | on/off |  | off | Map the input from the input range to the value range. |
| Minimum input | number | -100000000 … 100000000 | 0 | The input that maps to the minimum value. |
| Maximum input | number | -100000000 … 100000000 | 100 | The input that maps to the maximum value. |
| Minimum value | number | -100000000 … 100000000 | 0 | The value written for the minimum input. |
| Maximum value | number | -100000000 … 100000000 | 100 | The value written for the maximum input. |
| Prefix | text |  |  | Text put before the value. |
| Suffix | text |  |  | Text put after the value. |
| Control parent | on/off |  | off | Write to the parent container instead. |
| Control scene | on/off |  | off | Write to the scene instead. |

#### Control Payload {#plugin-controlpayload}

Class `ControlPayload` · category Control · Legacy and Modern.

Template field: one value split over the fields below.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Field Identifier | text |  |  | The id of the template field (the name OBC Control and templates use). |
| Description | text |  |  | The label of the field in a template. |
| Show Only in Expert Mode | on/off |  | off | Show the field only in the expert view of a template. |
| (text box) | text (several lines) |  |  | The payload the template sends: values for several fields of the containers below, as \<payload\>\<field name="id"\>\<value\>…\</value\>\</field\>…\</payload\>. |

#### Control Pie {#plugin-controlpie}

Class `ControlPie` · category Control · Legacy and Modern.

Template fields for the values of the pie slices below.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Field Identifier | text |  |  | The id of the template field (the name OBC Control and templates use). |
| Description | text |  |  | The label of the field in a template. |
| Show Only in Expert Mode | on/off |  | off | Show the field only in the expert view of a template. |
| First Slice Field ID | integer | 0 … 99 | 0 | The number of the first slice field; the fields are numbered from here (00, 01, …). |
| Last Slice Field ID | integer | 0 … 99 | 10 | The number of the last slice field. |
| Expose Pie Max/Total value | on/off |  | on | Also offer the maximum (total) value of the pie as a template field. |

#### Control Scaling {#plugin-controlscaling}

Class `ControlScaling` · category Control · Legacy and Modern.

Template field: the container's scaling from a normalised input.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Field Identifier | text |  |  | The id of the template field (the name OBC Control and templates use). |
| Description | text |  |  | The label of the field in a template. |
| Show Only in Expert Mode | on/off |  | off | Show the field only in the expert view of a template. |
| Minimum input | number | -100000000 … 100000000 | 0 | The input that maps to the minimum value. |
| Maximum input | number | -100000000 … 100000000 | 100 | The input that maps to the maximum value. |
| Minimum scaling | number | -100000000 … 100000000 | 0 | The scaling written for Minimum input. |
| Maximum scaling | number | -100000000 … 100000000 | 100 | The scaling written for Maximum input. |
| Control X | on/off |  | on | Set the X scaling. |
| Control Y | on/off |  | on | Set the Y scaling. |
| Control Z | on/off |  | on | Set the Z scaling. |
| Input value | text |  | "1.0" | The value the template writes; the plugin passes it on. |
| Stop Keyframe | text |  |  | The name of a stop key frame of the scaling; the template then changes the value stored in that key instead of the container's own scaling. |

#### Control SignContainer {#plugin-controlsigncontainer}

Class `ControlSignContainer` · category Control · Legacy and Modern.

Template field: shows one of the children by the sign of the input (positive, zero, negative).

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Field Identifier | text |  |  | The id of the template field (the name OBC Control and templates use). |
| Description | text |  |  | The label of the field in a template. |
| Show Only in Expert Mode | on/off |  | off | Show the field only in the expert view of a template. |
| Input value | text |  | "1.0" | The value the template writes; the plugin passes it on. |

#### Control SoftClip {#plugin-controlsoftclip}

Class `ControlSoftclip` · category Control · Legacy and Modern.

Template field: the clip of a SoftClip plugin.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Field Identifier | text |  |  | The id of the template field (the name OBC Control and templates use). |
| Description | text |  |  | The label of the field in a template. |
| Show Only in Expert Mode | on/off |  | off | Show the field only in the expert view of a template. |

#### Control Stoppoint {#plugin-controlstoppoint}

Class `ControlStoppoint` · category Control · Legacy and Modern.

Template field: the time of a stop point of a director.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Field Identifier | text |  |  | The id of the template field (the name OBC Control and templates use). |
| Description | text |  |  | The label of the field in a template. |
| Show Only in Expert Mode | on/off |  | off | Show the field only in the expert view of a template. |
| Stoppoint | text |  |  | The name of the stop point to move. |
| Director | text |  |  | The name of the director that has the stop point. |
| Stop time | number | ≥ 0 | 0 | The time the stop point is moved to, in seconds; this is the value the template sets. |

#### Control Text {#plugin-controltext}

Class `ControlText` · category Control · Legacy and Modern.

Template field: the container's text, with limits and letter and line spacing.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Field Identifier | text |  |  | The id of the template field (the name OBC Control and templates use). |
| Description | text |  |  | The label of the field in a template. |
| Show Only in Expert Mode | on/off |  | off | Show the field only in the expert view of a template. |
| Maximal characters | integer | -1 … 65536 | -1 | The longest text allowed (0: no limit). |
| Upper Case | on/off |  | off | Turn the text into capitals. |
| Expose letter spacing | on/off |  | off | Let the template change the letter spacing. |
|   ↳ All values | on/off |  | off | Allow any value. |
|   ↳ Minimum percentage | number | 0 … 10000 | 0 | The smallest spacing, in percent. |
|   ↳ Maximum percentage | number | 0 … 10000 | 500 | The largest spacing, in percent. |
|   ↳ Minimum relative | number | -200 … 200 | -5 | The smallest relative spacing. |
|   ↳ Maximum relative | number | -200 … 200 | 5 | The largest relative spacing. |
|   ↳ Minimum absolute | number | -1000 … 1000 | -25 | The smallest absolute spacing. |
|   ↳ Maximum absolute | number | -1000 … 1000 | 25 | The largest absolute spacing. |
| Expose line spacing | on/off |  | off | Let the template change the line spacing. |
|   ↳ All values | on/off |  | off | Allow any value. |
|   ↳ Minimum percentage | number | 0 … 10000 | 0 | The smallest spacing, in percent. |
|   ↳ Maximum percentage | number | 0 … 10000 | 500 | The largest spacing, in percent. |
|   ↳ Minimum relative | number | -200 … 200 | -5 | The smallest relative spacing. |
|   ↳ Maximum relative | number | -200 … 200 | 5 | The largest relative spacing. |
|   ↳ Minimum absolute | number | -5000 … 5000 | -250 | The smallest absolute spacing. |
|   ↳ Maximum absolute | number | -5000 … 5000 | 250 | The largest absolute spacing. |
| Expose Font | on/off |  | off | Let the template change the font. |
|   ↳ Deny Browsing Upwards | on/off |  | off | Do not let the template pick assets above the given folder. |
| Expose alignment | on/off |  | off | Let the template change the alignment. |
|   ↳ All values | on/off |  | off | Allow any value. |
| Single line | on/off |  | on | The text has one line. |
| Use formatted text | on/off |  | off | The text carries formatting (fonts, colours, …). |
|   ↳ Escape formatted text | on/off |  | on | Escape the formatting characters. |
|   ↳ Include default property values | on/off |  | off | Write the default formatting too. |
| Input value(UTF8) | text |  |  | The text the template writes. |
| Input value | text |  |  | The value the template writes; the plugin passes it on. |
| Use shared memory placeholders | on/off |  | off | Replace placeholders with values from shared memory. |
| Simulate classic commands | on/off |  | on | Accept the commands of the older text fields. |
| Refresh | button |  |  | Reads the inputs again. |

#### Field Renamer {#plugin-fieldrenamer}

Class `FieldRenamer` · category Control · Legacy and Modern.

Renumbers the field ids of the Control plugins below.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Begin from ID | text |  | "0100" | The lowest field id that is renumbered. |
| End at ID | text |  | "0110" | The highest field id that is renumbered. |
|   ↳ Follow changes | on/off |  | on | Kept for scene compatibility; has no effect. |
| Padding | integer | 0 … 9 | 4 | How many digits the new ids get, filled with leading zeros (0: no padding). |
| Method | choice | Set, Shift | Set | Set: the lowest id becomes Set lowest ID to and the others follow; Shift: every id is moved by Shift IDs by. |
|   ↳ Set lowest ID to | text |  | "1100" | The new id of Begin from ID (Method Set). |
|   ↳ Shift IDs by | integer | -99999 … 99999 | 1000 | How much every id is moved (Method Shift). |
| Execute | button |  |  | Runs the plugin's action now. |

#### PlaceHolder {#plugin-placeholder}

Class `Placeholder` · category Control · Legacy and Modern.

Marks a container as a placeholder for compositing.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Sort Order | integer | 0 … 256 | 0 | Kept for scene compatibility; has no effect. |
| Description | text |  |  | The label of the field in a template. |

### Data {#plugins-container-data}

#### Data 3D Object {#plugin-data3dobject}

Class `Data3DObject` · category Data · Legacy and Modern.

Data: a data field chooses a geometry asset to load into the container.

*In OBC:* Approximation: the asset is not loaded.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Field Name | text |  |  | The DataPool field the plugin reads. |
| Notify Only On Change | on/off |  | off | React only when the field's value changes, not on every assignment. |
| Use Other Container | on/off |  | off | Act on another container instead of this one. |
|   ↳ Which | choice | PARENT, GrPARENT, GrGrPARENT, REMOTE | PARENT | Which other container: the parent, a child, … (with Use Other Container). |
|       ↳ Remote Container | container |  |  | The other container (with Use Other Container). |
| Use Conversion Table | on/off |  | off | Map the value through a conversion table first. |
|   ↳ Conversion Table Name | text |  |  | The conversion table (OBC does not read conversion table files). |
| Start Animation After Copy | on/off |  | off | Start the animation of the loaded object once it is in the container. |
| Prefix | text |  |  | Text put before the value. |
| Prefix is Folder (=Append /) | on/off |  | off | Treat Prefix as a folder, so a slash is put between it and the value. |
| Suffix | text |  |  | Text put after the value. |
| Default Object | text |  |  | The object loaded when the one named by the field is not found. |

#### Data Action {#plugin-dataaction}

Class `DataAction` · category Data · Legacy and Modern.

Data: runs an action (commands) every time a data field is assigned.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Field Name | text |  |  | The DataPool field the plugin reads. |
| Notify Only On Change | on/off |  | off | React only when the field's value changes, not on every assignment. |
| Action | text |  |  | The commands. |
| Set to Mute | on/off |  | off | Mute the plugin, so the action does not run. |

#### Data Action Table {#plugin-dataactiontable}

Class `DataActionTable` · category Data · Legacy and Modern.

Data: runs the action of the row whose value matches the data field.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Field Name | text |  |  | The DataPool field the plugin reads. |
| Notify Only On Change | on/off |  | off | React only when the field's value changes, not on every assignment. |
| Numeric Values Only | on/off |  | off | Compare as numbers (5, 5.0 and 05 match the same row) instead of as exact text. |
| Value1 … Value20 | text |  |  | One for each of 20 entries. |
| Action1 … Action20 | text |  |  | The commands run. |
| Default Action | text |  |  | The action run when no row matches the value. |

#### Data Alpha {#plugin-dataalpha}

Class `DataAlpha` · category Data · Legacy and Modern.

Data: a data field sets the container's alpha.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Field Name | text |  |  | The DataPool field the plugin reads. |
| Notify Only On Change | on/off |  | off | React only when the field's value changes, not on every assignment. |
| Use Other Container | on/off |  | off | Act on another container instead of this one. |
|   ↳ Which | choice | PARENT, GrPARENT, GrGrPARENT, REMOTE | PARENT | Which other container: the parent, a child, … (with Use Other Container). |
|       ↳ Remote Container | container |  |  | The other container (with Use Other Container). |
| Use Conversion Table | on/off |  | off | Map the value through a conversion table first. |
|   ↳ Conversion Table Name | text |  |  | The conversion table (OBC does not read conversion table files). |
| Data Min | number | -100000000 … 100000000 | 0 | The data value that maps to the minimum. |
| Data Max | number | -10000000 … 100000000 | 100 | The data value that maps to the maximum. |
| Value Min | number | -10000 … 10000 | 0 | The value written for Data Min. |
| Value Max | number | -10000 … 10000 | 100 | The value written for Data Max. |
| Clamp | on/off |  | off | Keep the result between the minimum and the maximum. |

#### Data Array {#plugin-dataarray}

Class `DataArray` · category Data · Legacy and Modern.

Data: makes child objects of a DataPool array type.

*In OBC:* Approximation: structure types and the children are not created.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Field Name | text |  |  | The DataPool field the plugin reads. |
| Notify Only On Change | on/off |  | off | React only when the field's value changes, not on every assignment. |
| Use Other Container | on/off |  | off | Act on another container instead of this one. |
|   ↳ Which | choice | PARENT, GrPARENT, GrGrPARENT, REMOTE | PARENT | Which other container: the parent, a child, … (with Use Other Container). |
|       ↳ Remote Container | container |  |  | The other container (with Use Other Container). |
| Use Conversion Table | on/off |  | off | Map the value through a conversion table first. |
|   ↳ Conversion Table Name | text |  |  | The conversion table (OBC does not read conversion table files). |
| Type | list | OBJECT TYPES NOT DEFINED | OBJECT TYPES NOT DEFINED | The DataPool structure type whose objects are made as children. |
| Type String (View Only) | text |  |  | The structure of the type, for reading only. |
| (text box) | text (several lines) |  | "Fields" | The fields of the chosen type, for reading only. |

#### Data Arrow {#plugin-dataarrow}

Class `DataArrow` · category Data · Legacy and Modern.

Data: a data field sets the points of an Arrow geometry.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Field Name | text |  |  | The DataPool field the plugin reads. |
| Notify Only On Change | on/off |  | off | React only when the field's value changes, not on every assignment. |
| Use Other Container | on/off |  | off | Act on another container instead of this one. |
|   ↳ Which | choice | PARENT, GrPARENT, GrGrPARENT, REMOTE | PARENT | Which other container: the parent, a child, … (with Use Other Container). |
|       ↳ Remote Container | container |  |  | The other container (with Use Other Container). |
| Use Conversion Table | on/off |  | off | Map the value through a conversion table first. |
|   ↳ Conversion Table Name | text |  |  | The conversion table (OBC does not read conversion table files). |
| Format | choice | Point1, Point2, Point1&2 | Point1 | How the value is read (one number, a vector, …). |
| Data Min | number | -100000000 … 100000000 | 0 | The data value that maps to the minimum. |
| Data Max | number | -10000000 … 100000000 | 100 | The data value that maps to the maximum. |
| Position Min | number | -10000 … 10000 | 0 | The position for Data Min. |
| Position Max | number | -10000 … 10000 | 100 | The position for Data Max. |
| Clamp | on/off |  | off | Keep the result between the minimum and the maximum. |

#### Data Camera {#plugin-datacamera}

Class `DataCamera` · category Data · Legacy and Modern.

Data: a data field sets a camera of the scene.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Field Name | text |  |  | The DataPool field the plugin reads. |
| Notify Only On Change | on/off |  | off | React only when the field's value changes, not on every assignment. |
| Use Other Container | on/off |  | off | Act on another container instead of this one. |
|   ↳ Which | choice | PARENT, GrPARENT, GrGrPARENT, REMOTE | PARENT | Which other container: the parent, a child, … (with Use Other Container). |
|       ↳ Remote Container | container |  |  | The other container (with Use Other Container). |
| Use Conversion Table | on/off |  | off | Map the value through a conversion table first. |
|   ↳ Conversion Table Name | text |  |  | The conversion table (OBC does not read conversion table files). |
| Set Current | on/off |  | on | Also make the camera the current camera. |
| Function | choice | Position, Target, None | None | Kept for scene compatibility; has no effect. |

#### Data Center {#plugin-datacenter}

Class `DataCenter` · category Data · Legacy and Modern.

Data: a data field sets the container's centre.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Field Name | text |  |  | The DataPool field the plugin reads. |
| Notify Only On Change | on/off |  | off | React only when the field's value changes, not on every assignment. |
| Use Other Container | on/off |  | off | Act on another container instead of this one. |
|   ↳ Which | choice | PARENT, GrPARENT, GrGrPARENT, REMOTE | PARENT | Which other container: the parent, a child, … (with Use Other Container). |
|       ↳ Remote Container | container |  |  | The other container (with Use Other Container). |
| Use Conversion Table | on/off |  | off | Map the value through a conversion table first. |
|   ↳ Conversion Table Name | text |  |  | The conversion table (OBC does not read conversion table files). |
| Format | choice | X, Y, Z, X Y, X Z, Y Z, X Y Z | X Y Z | How the value is read (one number, a vector, …). |
| Incremental Change | on/off |  | off | Add the value to the current one instead of replacing it. |
| Data Min | number | -100000000 … 100000000 | 0 | The data value that maps to the minimum. |
| Data Max | number | -100000000 … 100000000 | 100 | The data value that maps to the maximum. |
| Center Min | number | -10000000 … 10000000 | 0 | The centre written for Data Min. |
| Center Max | number | -10000000 … 10000000 | 100 | The centre written for Data Max. |
| Clamp | on/off |  | off | Keep the result between the minimum and the maximum. |

#### Data Condition {#plugin-datacondition}

Class `DataCondition` · category Data · Legacy and Modern.

Data: runs an action when a data field meets a condition.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Field Name | text |  |  | The DataPool field the plugin reads. |
| Notify Only On Change | on/off |  | off | React only when the field's value changes, not on every assignment. |
| Use Other Container | on/off |  | off | Act on another container instead of this one. |
|   ↳ Which | choice | PARENT, GrPARENT, GrGrPARENT, REMOTE | PARENT | Which other container: the parent, a child, … (with Use Other Container). |
|       ↳ Remote Container | container |  |  | The other container (with Use Other Container). |
| Use Conversion Table | on/off |  | off | Map the value through a conversion table first. |
|   ↳ Conversion Table Name | text |  |  | The conversion table (OBC does not read conversion table files). |
| Format | choice | Number, Text, X Y, X Y Z | Number | How the value is read (one number, a vector, …). |
| Condition | choice | \<, \>, \<=, \>=, =, Between, True, False, If | \>= | How the value is compared with Arguments. Between: from the first number up to (not including) the second; True and If: always holds; False: never holds. |
| Arguments | text |  |  | The value to compare with; two numbers separated by a space for Between, \$(F) reads field F. |
| Compare Vectors | on/off |  | off | Kept for scene compatibility; has no effect. |
| Precision | number | 0 … 1000 | 0.001 | How close two numbers must be to count as equal (=). |
| Do Once on Condition Change | on/off |  | off | Act only when the result of the condition changes, not on every value. |
| Action Type | choice | Command, Show, Hide | Command | What the action is: commands, a director, a script. |
| Action | text |  |  | The commands run. |
| Else | on/off |  | off | Run the else action when the condition does not hold. |
| Else Action Type | choice | Command, Show, Hide | Command | What the else action does. Command: runs Else Action; Show: shows the container; Hide: hides it. |
| Else Action | text |  |  | The commands run when the condition does not hold (Command type). |

#### Data Countdown {#plugin-datacountdown}

Class `DataCountdown` · category Data · Legacy and Modern.

Data: the time left to a target date and time as data fields, with an action when it is reached.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Field Name | text |  |  | The DataPool field the plugin reads. |
| Notify Only On Change | on/off |  | off | React only when the field's value changes, not on every assignment. |
| DP Variables Prefix | text |  | "CD1" | The start of the names of the fields written (PREFIX\_DAYS, PREFIX\_HOURS, PREFIX\_MINS, PREFIX\_SECS, …). |
| DP Variables Scope | choice | Local, Global | Global | Kept for scene compatibility; has no effect. |
| Target Day in month | integer | 1 … 31 | 1 | The day of the month of the target, in local time. |
| Target Month | integer | 1 … 12 | 1 | The month of the target. |
| Target Year | integer | 1970 … 2050 | 1970 | The year of the target. |
| Target Hour | integer | 0 … 23 | 0 | The hour of the target, in local time. |
| Target Minute | integer | 0 … 59 | 0 | The minute of the target. |
| Target Second | integer | 0 … 59 | 0 | The second of the target. |
| Leading Zero All | on/off |  | on | Write hours, minutes and seconds with two digits (07). |
| Leading Zero Minutes, Seconds | on/off |  | off | Write minutes and seconds with two digits (07). |
| Action On Time | text |  |  | The action run once when the target is reached. |
| Action On T-offset | text |  |  | The action run once when the time left reaches Offset (Seconds). |
| Offset (Seconds) | integer | -5000 … 5000 | 0 | The time left, in seconds, at which Action On T-offset runs. |
| Stop on Time | on/off |  | off | Stay at zero once the target has passed instead of counting up. |
| Set Target (Now + Offset) | button |  |  | Sets the target to the current time plus Target Offset. |
| Offset Units | choice | Hours, Minutes, Seconds | Minutes | The unit of Target Offset. |
| Target Offset | number | -999999 … 999999 | 0 | The time added to now by Set Target (Now + Offset). |

#### Data Counter {#plugin-datacounter}

Class `DataCounter` · category Data · Legacy and Modern.

Data: counts the assignments of a data field into another field.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Field Name | text |  |  | The DataPool field the plugin reads. |
| Notify Only On Change | on/off |  | off | React only when the field's value changes, not on every assignment. |
| Use Other Container | on/off |  | off | Act on another container instead of this one. |
|   ↳ Which | choice | PARENT, GrPARENT, GrGrPARENT, REMOTE | PARENT | Which other container: the parent, a child, … (with Use Other Container). |
|       ↳ Remote Container | container |  |  | The other container (with Use Other Container). |
| Use Conversion Table | on/off |  | off | Map the value through a conversion table first. |
|   ↳ Conversion Table Name | text |  |  | The conversion table (OBC does not read conversion table files). |
| From | integer |  | 0 | The first count; the count starts again here after passing To. |
| To | integer |  | 10000 | The highest count. |
| Step | integer | 0 … 100000 | 1 | How much the count goes up on every assignment of the field (0: stays at From). |
| Output Field | text |  |  | The DataPool field the count is written to. |
| Output Scope | choice | Local, Global | Global | Global: write the count to the DataPool field; Local: the count is not visible in the DataPool. |

#### Data Director {#plugin-datadirector}

Class `DataDirector` · category Data · Legacy and Modern.

Data: a data field starts, stops or moves a director.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Field Name | text |  |  | The DataPool field the plugin reads. |
| Notify Only On Change | on/off |  | off | React only when the field's value changes, not on every assignment. |
| Use Other Container | on/off |  | off | Act on another container instead of this one. |
|   ↳ Which | choice | PARENT, GrPARENT, GrGrPARENT, REMOTE | PARENT | Which other container: the parent, a child, … (with Use Other Container). |
|       ↳ Remote Container | container |  |  | The other container (with Use Other Container). |
| Use Conversion Table | on/off |  | off | Map the value through a conversion table first. |
|   ↳ Conversion Table Name | text |  |  | The conversion table (OBC does not read conversion table files). |
| Use the container's director | on/off |  | on | Control the director that animates the container; off: the director named in the scene's stored settings (Default when none). |

#### Data Dispatcher {#plugin-datadispatcher}

Class `DataDispatcher` · category Data · Legacy and Modern.

Data: distributes the members of a data structure to parameters.

*In OBC:* Approximation: the members are not distributed.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Field Name | text |  |  | The DataPool field the plugin reads. |
| Notify Only On Change | on/off |  | off | React only when the field's value changes, not on every assignment. |
| Use Other Container | on/off |  | off | Act on another container instead of this one. |
|   ↳ Which | choice | PARENT, GrPARENT, GrGrPARENT, REMOTE | PARENT | Which other container: the parent, a child, … (with Use Other Container). |
|       ↳ Remote Container | container |  |  | The other container (with Use Other Container). |
| Use Conversion Table | on/off |  | off | Map the value through a conversion table first. |
|   ↳ Conversion Table Name | text |  |  | The conversion table (OBC does not read conversion table files). |
| Parameter Type | choice | Geometry, Function | Geometry | Where the parameter is: a built-in property, a geometry, a function plugin, … |
| Function Name | text |  |  | The plugin that has the parameter. |

#### Data Draw Mask {#plugin-datadrawmask}

Class `DataDrawMask` · category Data · Legacy and Modern.

Data: a data field into the draw mask.

*In OBC:* Approximation: the target is not known; nothing changes.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Field Name | text |  |  | The DataPool field the plugin reads. |
| Notify Only On Change | on/off |  | off | React only when the field's value changes, not on every assignment. |
| Use Other Container | on/off |  | off | Act on another container instead of this one. |
|   ↳ Which | choice | PARENT, GrPARENT, GrGrPARENT, REMOTE | PARENT | Which other container: the parent, a child, … (with Use Other Container). |
|       ↳ Remote Container | container |  |  | The other container (with Use Other Container). |
| Use Conversion Table | on/off |  | off | Map the value through a conversion table first. |
|   ↳ Conversion Table Name | text |  |  | The conversion table (OBC does not read conversion table files). |

#### Data Feedback {#plugin-datafeedback}

Class `DataFeedback` · category Data · Legacy and Modern.

Data: sends a data field to a network destination.

*In OBC:* Approximation: no connection is opened.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Field Name | text |  |  | The DataPool field the plugin reads. |
| Notify Only On Change | on/off |  | off | React only when the field's value changes, not on every assignment. |
| Use Other Container | on/off |  | off | Act on another container instead of this one. |
|   ↳ Which | choice | PARENT, GrPARENT, GrGrPARENT, REMOTE | PARENT | Which other container: the parent, a child, … (with Use Other Container). |
|       ↳ Remote Container | container |  |  | The other container (with Use Other Container). |
| Use Conversion Table | on/off |  | off | Map the value through a conversion table first. |
|   ↳ Conversion Table Name | text |  |  | The conversion table (OBC does not read conversion table files). |
| Destination Host | text |  | "localhost" | The computer the value is sent to. |
| Destination Port | integer | 0 … 65536 | 7777 | The network port the value is sent to. |
| Connection Type | choice | UDP, TCP | UDP | Send over UDP or over a TCP connection. |
| Connect | button |  |  | Opens the TCP connection. |
| Message | text |  |  | A fixed text sent instead of the field's value. |
| Add EOL (CR & LF) to TCP | on/off |  | off | End each TCP message with a carriage return and a line feed. |
| Add Delimiter to TCP | on/off |  | off | End each TCP message with the character set below. |
|   ↳ ASCII Of Delimiter | integer | 0 … 255 | 10 | The character code (ASCII) of the delimiter. |
| Read (and ignore) TCP Replies | on/off |  | off | Read the replies of the TCP destination and throw them away. |

#### Data Geom {#plugin-datageom}

Class `DataGeom` · category Data · Legacy and Modern.

Data: a data field chooses a geometry for the container.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Field Name | text |  |  | The DataPool field the plugin reads. |
| Notify Only On Change | on/off |  | off | React only when the field's value changes, not on every assignment. |
| Use Other Container | on/off |  | off | Act on another container instead of this one. |
|   ↳ Which | choice | PARENT, GrPARENT, GrGrPARENT, REMOTE | PARENT | Which other container: the parent, a child, … (with Use Other Container). |
|       ↳ Remote Container | container |  |  | The other container (with Use Other Container). |
| Use Conversion Table | on/off |  | off | Map the value through a conversion table first. |
|   ↳ Conversion Table Name | text |  |  | The conversion table (OBC does not read conversion table files). |
| Group Parent | container |  |  | The container whose children hold the geometries to choose from; the value picks the child by its index (0 is the first). |
| Container Index Offset | integer | -1000 … 1000 | 0 | Added to the value before it picks the child. |
| Copy Container | on/off |  | off | Copy the whole chosen child container under this one (replacing a previous copy) instead of only its geometry. |
| Start Animation After Copy | on/off |  | off | Kept for scene compatibility; has no effect. |

#### Data Graph {#plugin-datagraph}

Class `DataGraph` · category Data · Legacy and Modern.

Data: a data field sets the points of a Graph geometry.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Field Name | text |  |  | The DataPool field the plugin reads. |
| Notify Only On Change | on/off |  | off | React only when the field's value changes, not on every assignment. |
| Use Other Container | on/off |  | off | Act on another container instead of this one. |
|   ↳ Which | choice | PARENT, GrPARENT, GrGrPARENT, REMOTE | PARENT | Which other container: the parent, a child, … (with Use Other Container). |
|       ↳ Remote Container | container |  |  | The other container (with Use Other Container). |
| Use Conversion Table | on/off |  | off | Map the value through a conversion table first. |
|   ↳ Conversion Table Name | text |  |  | The conversion table (OBC does not read conversion table files). |
| Format | choice | X, Y, X Y | Y | How the value is read (one number, a vector, …). |
| Data Min | number | -100000000 … 100000000 | 0 | The data value that maps to the minimum. |
| Data Max | number | -10000000 … 100000000 | 100 | The data value that maps to the maximum. |
| Position Min | number | -10000 … 10000 | 0 | The position for Data Min. |
| Position Max | number | -10000 … 10000 | 100 | The position for Data Max. |
| Clamp | on/off |  | off | Keep the result between the minimum and the maximum. |
| Normalize | on/off |  | off | Use the smallest and largest Y values of the data as Data Min and Data Max. |

#### Data Graph Point {#plugin-datagraphpoint}

Class `DataGraphPoint` · category Data · Legacy and Modern.

Data: a data field sets one point of a Graph geometry.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Field Name | text |  |  | The DataPool field the plugin reads. |
| Notify Only On Change | on/off |  | off | React only when the field's value changes, not on every assignment. |
| Use Other Container | on/off |  | off | Act on another container instead of this one. |
|   ↳ Which | choice | PARENT, GrPARENT, GrGrPARENT, REMOTE | PARENT | Which other container: the parent, a child, … (with Use Other Container). |
|       ↳ Remote Container | container |  |  | The other container (with Use Other Container). |
| Use Conversion Table | on/off |  | off | Map the value through a conversion table first. |
|   ↳ Conversion Table Name | text |  |  | The conversion table (OBC does not read conversion table files). |
| Use DataPool Container | on/off |  | off | Take the Graph container from the DataPool field set in Container Field instead of Graph Container. |
| Graph Container | container |  |  | The container with the Graph geometry (empty: this container). |
| Container Field | text |  |  | The DataPool field that names the Graph container (with Use DataPool Container). |
| Graph Point Id | integer | -1 … 300 | 1 | The number of the point to set (1 is the first; 0 or less sets nothing). |
| Point Offset | integer | 0 … 299 | 0 | Added to Graph Point Id to choose the point. |
| Format | choice | X, Y, W, X Y, X Y W | Y | How the value is read (one number, a vector, …). |
| Data Min | number | -100000000 … 100000000 | 0 | The data value that maps to the minimum. |
| Data Max | number | -10000000 … 100000000 | 100 | The data value that maps to the maximum. |
| Position Min | number | -10000 … 10000 | 0 | The position for Data Min. |
| Position Max | number | -10000 … 10000 | 100 | The position for Data Max. |
| Clamp | on/off |  | off | Keep the result between the minimum and the maximum. |

#### Data Image {#plugin-dataimage}

Class `DataImage` · category Data · Legacy and Modern.

Data: a data field chooses the container's texture image.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Field Name | text |  |  | The DataPool field the plugin reads. |
| Notify Only On Change | on/off |  | off | React only when the field's value changes, not on every assignment. |
| Use Other Container | on/off |  | off | Act on another container instead of this one. |
|   ↳ Which | choice | PARENT, GrPARENT, GrGrPARENT, REMOTE | PARENT | Which other container: the parent, a child, … (with Use Other Container). |
|       ↳ Remote Container | container |  |  | The other container (with Use Other Container). |
| Use Conversion Table | on/off |  | off | Map the value through a conversion table first. |
|   ↳ Conversion Table Name | text |  |  | The conversion table (OBC does not read conversion table files). |
| Prefix | text |  |  | Text put before the value. |
| Prefix is Folder (=Append /) | on/off |  | off | The prefix is a folder of the database. |
| Suffix | text |  |  | Text put after the value. |
| Set MaterialDefinition BaseColor | on/off |  | off | In Modern scenes, put the image in the base colour. |
| Set MaterialDefinition Emissive | on/off |  | off | In Modern scenes, put the image in the emissive colour. |
| Default Image | image |  |  | The image when the field is empty. |
| Hide on Empty | on/off |  | off | Hide the container when the field is empty. |
| Hide on Default | on/off |  | off | Hide the container when the default image is used. |
| Check for Image Existence | on/off |  | on | Check that the image exists before using it. |

#### Data In Range {#plugin-datainrange}

Class `DataInRange` · category Data · Legacy and Modern.

Data: writes the text of the range a value falls in into another field.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Field Name | text |  |  | The DataPool field the plugin reads. |
| Notify Only On Change | on/off |  | off | React only when the field's value changes, not on every assignment. |
| Result Field Name | text |  |  | The DataPool field the text of the matching range is written to. |
| Result Field Scope | choice | Local, Global | Local | Global: write the result to the DataPool field; Local: the result is not visible in the DataPool. |
| Range Descriptions | choice |  | 0 | A heading for the range list below; it has no setting of its own. |
| (text box) | text (several lines) |  | "\#A range description will be somethin…" | The ranges and their texts, each as \[a,b\]=text; (\[ \] includes the end, ( ) leaves it out); lines starting with \# are comments. |

#### Data Interpolate {#plugin-datainterpolate}

Class `DataInterpolate` · category Data · Legacy and Modern.

Data: writes a value scaled between ranges into another field.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Field Name | text |  |  | The DataPool field the plugin reads. |
| Notify Only On Change | on/off |  | off | React only when the field's value changes, not on every assignment. |
| Result Field Name | text |  |  | The DataPool field the result is written to. |
| Result Field Scope | choice | Local, Global | Local | Global: write the result to the DataPool field; Local: the result is not visible in the DataPool. |
| Range Descriptions | choice |  | 0 | A heading for the range list below; it has no setting of its own. |
| Type | choice | Two, Ten | Two | Two: the result is the value times 2; Ten: the value times 10. |
| (text box) | text (several lines) |  | "\#A range description will be somethin…" | Kept for scene compatibility; has no effect. |

#### Data Key {#plugin-datakey}

Class `DataKey` · category Data · Legacy and Modern.

Data: keyboard input into a data field.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Field Name | text |  |  | The DataPool field the plugin reads. |
| Notify Only On Change | on/off |  | off | React only when the field's value changes, not on every assignment. |
| Use Other Container | on/off |  | off | Act on another container instead of this one. |
|   ↳ Which | choice | PARENT, GrPARENT, GrGrPARENT, REMOTE | PARENT | Which other container: the parent, a child, … (with Use Other Container). |
|       ↳ Remote Container | container |  |  | The other container (with Use Other Container). |
| Use Conversion Table | on/off |  | off | Map the value through a conversion table first. |
|   ↳ Conversion Table Name | text |  |  | The conversion table (OBC does not read conversion table files). |

#### Data Key Text {#plugin-datakeytext}

Class `DataKeyText` · category Data · Legacy and Modern.

Data: keyboard text input into a text, with actions on focus, change and Enter.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Click To Focus | on/off |  | on | Kept for scene compatibility; has no effect. |
| On Focus | choice | No effect, VIZ Action, DataPool Action | No effect | Kept for scene compatibility; has no effect. |
| Action | text |  |  | The commands run. |
| On Defocus | choice | No effect, VIZ Action, DataPool Action | No effect | Kept for scene compatibility; has no effect. |
| Action | text |  |  | The commands run. |
| On Enter | choice | No effect, VIZ Action, DataPool Action, New Line | New Line | Kept for scene compatibility; has no effect. |
| Action | text |  |  | The commands run. |
| Defocus on Enter | on/off |  | on | Kept for scene compatibility; has no effect. |
| On Change | choice | No effect, VIZ Action, DataPool Action | No effect | Kept for scene compatibility; has no effect. |
| Action | text |  |  | The commands run. |

#### Data Key Time {#plugin-datakeytime}

Class `DataKeyTime` · category Data · Legacy and Modern.

Data: a data field moves a key frame in time.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Field Name | text |  |  | The DataPool field the plugin reads. |
| Notify Only On Change | on/off |  | off | React only when the field's value changes, not on every assignment. |
| Use Other Container | on/off |  | off | Act on another container instead of this one. |
|   ↳ Which | choice | PARENT, GrPARENT, GrGrPARENT, REMOTE | PARENT | Which other container: the parent, a child, … (with Use Other Container). |
|       ↳ Remote Container | container |  |  | The other container (with Use Other Container). |
| Use Conversion Table | on/off |  | off | Map the value through a conversion table first. |
|   ↳ Conversion Table Name | text |  |  | The conversion table (OBC does not read conversion table files). |
| KeyFrame Type | choice | Key Frame, Stop/Pause, Action, Pause Length | Key Frame | The kind of key. Key Frame: its time is set; Stop/Pause: its time is set in whole frames, never below 0; Action and Pause Length: nothing is changed. |
| Director Name | text |  |  | Kept for scene compatibility; has no effect. |
| Channel Name | text |  |  | Kept for scene compatibility; has no effect. |
| Keyframe Name | text |  |  | The name of the key frame to change. |
| Time Format | choice | Frames, Seconds | Frames | How the time value is given (frames, seconds, …). |
| Time Data Min | number | -100000000 … 100000000 | 0 | The data value that maps to Time Value Min. |
| Time Data Max | number | -10000000 … 100000000 | 100 | The data value that maps to Time Value Max. |
| Time Value Min | number | -10000 … 10000 | 0 | The key time written for Time Data Min, in the unit of Time Format. |
| Time Value Max | number | -10000 … 10000 | 100 | The key time written for Time Data Max, in the unit of Time Format. |
| Clamp | on/off |  | off | Keep the result between the minimum and the maximum. |

#### Data Keyframe {#plugin-datakeyframe}

Class `DataKeyFrame` · category Data · Legacy and Modern.

Data: a data field sets the value (and time) of a named key frame.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Field Name | text |  |  | The DataPool field the plugin reads. |
| Notify Only On Change | on/off |  | off | React only when the field's value changes, not on every assignment. |
| Use Other Container | on/off |  | off | Act on another container instead of this one. |
|   ↳ Which | choice | PARENT, GrPARENT, GrGrPARENT, REMOTE | PARENT | Which other container: the parent, a child, … (with Use Other Container). |
|       ↳ Remote Container | container |  |  | The other container (with Use Other Container). |
| Use Conversion Table | on/off |  | off | Map the value through a conversion table first. |
|   ↳ Conversion Table Name | text |  |  | The conversion table (OBC does not read conversion table files). |
| Keyframe Name | text |  |  | The name of the key frame to change. |
| Reset Keyframe | text |  |  | The key frame to reset. |
| Time Format | choice | Frames, Seconds | Frames | How the time value is given (frames, seconds, …). |
| Time Data Min | number | -100000000 … 100000000 | 0 | The data value for the earliest time. |
| Time Data Max | number | -10000000 … 100000000 | 100 | The data value for the latest time. |
| Time Value Min | number | -10000 … 10000 | 0 | The earliest time. |
| Time Value Max | number | -10000 … 10000 | 100 | The latest time. |
| Time Clamp | on/off |  | off | Keep the time between the two. |
| Value Format | choice | X (V1), Y (V2), Z (V3), X Y, X Z, Y Z, X Y Z | X (V1) | Which components of the key frame the value sets. |
| Update All Keyframes | on/off |  | off | Update every key frame of that name. |
| Data Min | number | -100000000 … 100000000 | 0 | The data value that maps to the minimum. |
| Data Max | number | -10000000 … 100000000 | 100 | The data value that maps to the maximum. |
| Value Min | number | -10000 … 10000 | 0 | The value written for Data Min. |
| Value Max | number | -10000 … 10000 | 100 | The value written for Data Max. |
| Clamp | on/off |  | off | Keep the result between the minimum and the maximum. |

#### Data Keyframe 2 {#plugin-datakeyframe2}

Class `DataKeyFrame2` · category Data · Legacy and Modern.

Data: a data field sets the value (and time) of a named key frame (second version).

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Field Name | text |  |  | The DataPool field the plugin reads. |
| Notify Only On Change | on/off |  | off | React only when the field's value changes, not on every assignment. |
| Use Other Container | on/off |  | off | Act on another container instead of this one. |
|   ↳ Which | choice | PARENT, GrPARENT, GrGrPARENT, REMOTE | PARENT | Which other container: the parent, a child, … (with Use Other Container). |
|       ↳ Remote Container | container |  |  | The other container (with Use Other Container). |
| Use Conversion Table | on/off |  | off | Map the value through a conversion table first. |
|   ↳ Conversion Table Name | text |  |  | The conversion table (OBC does not read conversion table files). |
| Keyframe Name | text |  |  | The name of the key frame to change. |
| Reset Keyframe | text |  |  | The key frame to reset. |
| Time Format | choice | Frames, Seconds | Frames | How the time value is given (frames, seconds, …). |
| Time Data Min | number | -100000000 … 100000000 | 0 | The data value for the earliest time. |
| Time Data Max | number | -10000000 … 100000000 | 100 | The data value for the latest time. |
| Time Value Min | number | -10000 … 10000 | 0 | The earliest time. |
| Time Value Max | number | -10000 … 10000 | 100 | The latest time. |
| Time Clamp | on/off |  | off | Keep the time between the two. |
| Value Format | choice | X (V1), Y (V2), Z (V3), X Y, X Z, Y Z, X Y Z | X (V1) | Which components of the key frame the value sets. |
| Update All Keyframes | on/off |  | off | Update every key frame of that name. |
| Data Min | number | -100000000 … 100000000 | 0 | The data value that maps to the minimum. |
| Data Max | number | -10000000 … 100000000 | 100 | The data value that maps to the maximum. |
| Value Min | number | -10000 … 10000 | 0 | The value written for Data Min. |
| Value Max | number | -10000 … 10000 | 100 | The value written for Data Max. |
| Clamp | on/off |  | off | Keep the result between the minimum and the maximum. |

#### Data Link Image {#plugin-dataluimage}

Class `DataLUImage` · category Data · Legacy and Modern.

Data: a data field looks up an image in a table of values and images.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Field Name | text |  |  | The DataPool field the plugin reads. |
| Notify Only On Change | on/off |  | off | React only when the field's value changes, not on every assignment. |
| Use Other Container | on/off |  | off | Act on another container instead of this one. |
|   ↳ Which | choice | PARENT, GrPARENT, GrGrPARENT, REMOTE | PARENT | Which other container: the parent, a child, … (with Use Other Container). |
|       ↳ Remote Container | container |  |  | The other container (with Use Other Container). |
| Use Conversion Table | on/off |  | off | Map the value through a conversion table first. |
|   ↳ Conversion Table Name | text |  |  | The conversion table (OBC does not read conversion table files). |
| Value0 … Value19 | text |  |  | One for each of 20 entries. |
| Image0 … Image19 | image |  |  | The image. |

#### Data Lookup {#plugin-datalookup}

Class `DataLookup` · category Data · Legacy and Modern.

Data: looks up a value in DataPool objects.

*In OBC:* Approximation: DataPool object types are not defined in OBC; nothing is found.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Field Name | text |  |  | The DataPool field the plugin reads. |
| Notify Only On Change | on/off |  | off | React only when the field's value changes, not on every assignment. |
| Use Other Container | on/off |  | off | Act on another container instead of this one. |
|   ↳ Which | choice | PARENT, GrPARENT, GrGrPARENT, REMOTE | PARENT | Which other container: the parent, a child, … (with Use Other Container). |
|       ↳ Remote Container | container |  |  | The other container (with Use Other Container). |
| Use Conversion Table | on/off |  | off | Map the value through a conversion table first. |
|   ↳ Conversion Table Name | text |  |  | The conversion table (OBC does not read conversion table files). |
| Source | text |  |  | The DataPool objects searched for the value. |
| Attribute | text |  |  | The field of the objects compared with the value. |
| Target | text |  |  | The DataPool field the result of the lookup is written to. |
| Find Until | on/off |  | off | Search on until the nearest match instead of only an exact one. |
| Return Key | on/off |  | off | Return the key of the object found instead of its data. |

#### Data Manipulate {#plugin-datamanipulate}

Class `DataManipulate` · category Data · Legacy and Modern.

Data: dragging or turning a container with the mouse writes data fields.

*In OBC:* Approximation: the interactive manipulation is not implemented.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Virtual Manipulation | on/off |  | off | Write the manipulation only to the data fields below; the container itself does not move. |
| Virtual Position FieldName | text |  |  | The DataPool field the position is written to (Virtual Manipulation). |
| Virtual Rotation FieldName | text |  |  | The DataPool field the rotation is written to (Virtual Manipulation). |
| Virtual Scale FieldName | text |  |  | The DataPool field the scaling is written to (Virtual Manipulation). |
| Single Button | on/off |  | off | Use one mouse button for the manipulation chosen in Single Button Mode. |
| Single Button Mode | choice | Move, Rotate, Scale | Move | What the single button does: move, rotate or scale. |
| Navigation Model | choice | Cartesian, Polar | Cartesian | How dragging moves the container. Cartesian: along the axes; Polar: around a centre. |
| Other Container is Hot Area | on/off |  | off | Start the manipulation by clicking another container (Hot Area Container). |
| Hot Area Container | container |  |  | The container clicked to manipulate this one. |
| Is Moveable | on/off |  | off | Let the container be moved with the mouse. |
| Movement | choice | 3D, 2D | 3D | 3D: the container moves on all axes; 2D: only in the screen plane. |
| Limit Move X | on/off |  | off | Keep the X position between Move Min X and Move Max X. |
|   ↳ Move Min X | number |  | -100 | The smallest X position. |
|   ↳ Move Max X | number |  | 100 | The largest X position. |
| Limit Move Y | on/off |  | off | Keep the Y position between Move Min Y and Move Max Y. |
|   ↳ Move Min Y | number |  | -100 | The smallest Y position. |
|   ↳ Move Max Y | number |  | 100 | The largest Y position. |
| Limit Move Z | on/off |  | off | Keep the Z position between Move Min Z and Move Max Z. |
|   ↳ Move Min Z | number |  | -100 | The smallest Z position. |
|   ↳ Move Max Z | number |  | 100 | The largest Z position. |
| Is Rotationable | on/off |  | off | Let the container be turned with the mouse. |
| Limit Rotate X | on/off |  | off | Keep the X rotation between Rotate Min X and Rotate Max X. |
|   ↳ Rotate Min X | number |  | -180 | The smallest X rotation, in degrees. |
|   ↳ Rotate Max X | number |  | 180 | The largest X rotation, in degrees. |
| Limit Rotate Y | on/off |  | off | Keep the Y rotation between Rotate Min Y and Rotate Max Y. |
|   ↳ Rotate Min Y | number |  | -180 | The smallest Y rotation, in degrees. |
|   ↳ Rotate Max Y | number |  | 180 | The largest Y rotation, in degrees. |
| Limit Rotate Z | on/off |  | off | Keep the Z rotation between Rotate Min Z and Rotate Max Z. |
|   ↳ Rotate Min Z | number |  | -180 | The smallest Z rotation, in degrees. |
|   ↳ Rotate Max Z | number |  | 180 | The largest Z rotation, in degrees. |
| Rotation Sensitivity | number | ≥ 0 | 50 | How far the container turns for a mouse movement. |
| Is Scaleable | on/off |  | off | Let the container be scaled with the mouse. |
| Limit Scale | on/off |  | off | Keep the scaling between Min Scale and Max Scale. |
|   ↳ Min Scale | number | ≥ 0 | 1 | The smallest scaling. |
|   ↳ Max Scale | number | ≥ 0 | 2 | The largest scaling. |
| Scale Sensitivity | number | ≥ 0 | 50 | How much the container scales for a mouse movement. |
| Writeable | on/off |  | off | Write the result of the manipulation to the data fields. |
| Show Bounding Box | on/off |  | on | Draw the bounding box of the container while it is manipulated. |

#### Data Material {#plugin-datamaterial}

Class `DataMaterial` · category Data · Legacy and Modern.

Data: a data field sets the container's material colours.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Field Name | text |  |  | The DataPool field the plugin reads. |
| Notify Only On Change | on/off |  | off | React only when the field's value changes, not on every assignment. |
| Use Other Container | on/off |  | off | Act on another container instead of this one. |
|   ↳ Which | choice | PARENT, GrPARENT, GrGrPARENT, REMOTE | PARENT | Which other container: the parent, a child, … (with Use Other Container). |
|       ↳ Remote Container | container |  |  | The other container (with Use Other Container). |
| Use Conversion Table | on/off |  | off | Map the value through a conversion table first. |
|   ↳ Conversion Table Name | text |  |  | The conversion table (OBC does not read conversion table files). |
| Advanced Color Control | on/off |  | off | The value holds only the colour (or alpha, or material) for the property chosen below, written in the Color Format, instead of keywords such as DIFFUSE r g b. |
| Color Property Mode | choice | COLOR, AMBIENT, DIFFUSE, SPECULAR, EMISSION, ALPHA, MATERIAL | COLOR | The material property the value sets (Advanced Color Control); COLOR sets the diffuse colour, ALPHA the alpha, MATERIAL a whole material. |
| Color Format | choice | R G B (int), R G B (float), RGBA (hex), ARGB (hex), RGB (hex), R G B A (int), R G B A (float), A R G B (int), A R G B (float) | R G B (int) | How the colour in the value is written: three or four numbers from 0 to 255 (int) or 0 to 1 (float), or one hexadecimal number. |
| Prefix | text |  |  | Text put before the value. |

#### Data Material Gradient {#plugin-datamaterialgradient}

Class `DataMaterialGradient` · category Data · Legacy and Modern.

Data: a data field picks a colour between two colours (or from an image).

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Field Name | text |  |  | The DataPool field the plugin reads. |
| Notify Only On Change | on/off |  | off | React only when the field's value changes, not on every assignment. |
| Use Other Container | on/off |  | off | Act on another container instead of this one. |
|   ↳ Which | choice | PARENT, GrPARENT, GrGrPARENT, REMOTE | PARENT | Which other container: the parent, a child, … (with Use Other Container). |
|       ↳ Remote Container | container |  |  | The other container (with Use Other Container). |
| Use Conversion Table | on/off |  | off | Map the value through a conversion table first. |
|   ↳ Conversion Table Name | text |  |  | The conversion table (OBC does not read conversion table files). |
| Color | choice | Ambient, Diffuse, Specular, Emission | Diffuse | The colour. |
| Data Min | number | -100000000 … 100000000 | 0 | The data value that maps to the minimum. |
| Data Max | number | -10000000 … 100000000 | 100 | The data value that maps to the maximum. |
| Color Source | choice | Plugin, Palette | Plugin | Plugin: the colour runs from Min Color to Max Color; Palette: the colour is taken from the palette image. |
|   ↳ Min Color | color |  | #FFFFFF | The colour for Data Min (Plugin). |
|   ↳ Max Color | color |  | #FFFFFF | The colour for Data Max (Plugin). |
|   ↳ Image | image |  |  | The image. |
|   ↳ Palette Min (%) | number | 0 … 100 | 0 | Where in the palette image, in percent of its width, the colour for Data Min is taken. |
|   ↳ Palette Max (%) | number | 0 … 100 | 100 | Where in the palette image, in percent of its width, the colour for Data Max is taken. |

#### Data Material Index {#plugin-datamaterialindex}

Class `DataMaterialIndex` · category Data · Legacy and Modern.

Data: a data field chooses a row of the scene's Data Material Table.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Field Name | text |  |  | The DataPool field the plugin reads. |
| Notify Only On Change | on/off |  | off | React only when the field's value changes, not on every assignment. |
| Use Other Container | on/off |  | off | Act on another container instead of this one. |
|   ↳ Which | choice | PARENT, GrPARENT, GrGrPARENT, REMOTE | PARENT | Which other container: the parent, a child, … (with Use Other Container). |
|       ↳ Remote Container | container |  |  | The other container (with Use Other Container). |
| Use Conversion Table | on/off |  | off | Map the value through a conversion table first. |
|   ↳ Conversion Table Name | text |  |  | The conversion table (OBC does not read conversion table files). |
| Table Offset | integer | 0 … 255 | 0 | Added to the value to choose the row of the scene's material table. |

#### Data Math {#plugin-datamath}

Class `DataMath` · category Data · Legacy and Modern.

Data: arithmetic on two data fields into a third.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Argument 1 | text |  |  | The first data field. |
| Argument 2 | text |  |  | The second data field. |
| Result | text |  |  | The data field the result is written to. |
| Operation | choice | +, -, \*, /, Div, Mod, \^, AND, OR, Cos, Sin, Rnd, … (18) | + | The operation. |
| Decimal Places | integer | 0 … 8 | 3 | The decimals of the result. |

#### Data Math Object {#plugin-datamathobject}

Class `DataMathObject` · category Data · Legacy and Modern.

Data: an operation (arithmetic, logic, text, statistics) on data fields.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Field Name | text |  |  | The DataPool field the plugin reads. |
| Notify Only On Change | on/off |  | off | React only when the field's value changes, not on every assignment. |
| Second Argument | text |  |  | The DataPool field that holds the second argument. |
| Second Argument Scope | choice | Local, Global | Local | Global: read the second argument from the DataPool field; Local: the second argument is 0. |
| Result | text |  |  | The DataPool field the result is written to. |
| Result Scope | choice | Local, Global | Local | Global: write the result to the DataPool field; Local: the result is not visible in the DataPool. |
| Operation Type | choice | FLT, INT, BOOL, MATH, STAT, MISC, TEXT | FLT | The kind of operation: on decimal numbers, whole numbers, true/false values, a mathematical, statistical or other function, or on text. |
|   ↳ Floating Numbers Opertions | choice | +, -, \*, /, \^ | + | The operation on decimal numbers: add, subtract, multiply, divide (by 0 gives 0) or raise to a power. |
|   ↳ Integer Numbers Opertions | choice | DIV, MOD, ++, -- | DIV | The operation on whole numbers. DIV: whole-number division; MOD: the remainder; ++: the first argument plus 1; --: minus 1. |
|   ↳ Boolean Opertions | choice | AND, OR, XOR, NOT, NAND, NOR | AND | The logic operation; 0 is false, any other number true; NOT uses the first argument only. |
|   ↳ Mathematical Functions | choice | COS, SIN, RND, ABS | COS | The function of the first argument. COS and SIN: in radians; RND: a random number from 0 up to the argument plus 1; ABS: the value without its sign. |
|   ↳ Statistical Functions | choice | MIN, MAX, AVG | MIN | The smallest, the largest or the average of the two arguments. |
|   ↳ Miscellaneous | choice | Time, TC, Length | Time | Time: no usable result; TC: the first argument divided by 25 plus the second; Length: the number of characters of the first argument plus the second. |
|   ↳ Text Opertions | choice | Trim | Trim | Trim: leading spaces are removed and the options below cut the text. |
|       ↳ No Delimiter -\> Empty String | on/off |  | off | An empty text when the delimiter is not found. |
|       ↳ Remove Prefix Until (including) | on/off |  | off | Remove everything up to the Sub String. |
|         ↳ Sub String | text |  | "\[" | The text to look for. |
|       ↳ Remove Suffix From (including) | on/off |  | off | Remove everything from the Sub String on. |
|         ↳ Sub String | text |  | "\]" | The text to look for. |
|       ↳ Choose an Entry | on/off |  | off | Take one entry of a list. |
|         ↳ Delimiter | text |  | "::" | The character between the entries. |
|         ↳ Number | integer | -999 … 999 | 1 | Which entry (negative: from the end). |
|       ↳ Choose Characters | on/off |  | off | Take some characters only. |
|         ↳ Range | text |  | "1-5" | Which characters, e.g. 1-5. |
|       ↳ Choose Lines | on/off |  | off | Take some lines only. |
|         ↳ Range | text |  | "2-3" | Which lines, e.g. 2-3. |
| Operation Order | choice | Res = 1 Op 2, Res = 2 Op 1 | Res = 1 Op 2 | Res = 1 Op 2: the field value comes first; Res = 2 Op 1: the second argument comes first. |
| Decimal Places | integer | 0 … 8 | 3 | The number of decimals. |

#### Data Min Max {#plugin-dataminmax}

Class `DataMinMax` · category Data · Legacy and Modern.

Data: the smallest and the largest value of a data array.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Field Name | text |  |  | The DataPool field the plugin reads. |
| Notify Only On Change | on/off |  | off | React only when the field's value changes, not on every assignment. |
| Use Other Container | on/off |  | off | Act on another container instead of this one. |
|   ↳ Which | choice | PARENT, GrPARENT, GrGrPARENT, REMOTE | PARENT | Which other container: the parent, a child, … (with Use Other Container). |
|       ↳ Remote Container | container |  |  | The other container (with Use Other Container). |
| Use Conversion Table | on/off |  | off | Map the value through a conversion table first. |
|   ↳ Conversion Table Name | text |  |  | The conversion table (OBC does not read conversion table files). |
| Min Destination Field | text |  |  | The DataPool field the smallest element of the array field is written to. |
| Max Destination Field | text |  |  | The DataPool field the largest element of the array field is written to. |

#### Data Multi Parameter {#plugin-datamultiparam}

Class `DataMultiParam` · category Data · Legacy and Modern.

Data: one data field split into several parameters.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Field Name | text |  |  | The DataPool field the plugin reads. |
| Notify Only On Change | on/off |  | off | React only when the field's value changes, not on every assignment. |
| Use Other Container | on/off |  | off | Act on another container instead of this one. |
|   ↳ Which | choice | PARENT, GrPARENT, GrGrPARENT, REMOTE | PARENT | Which other container: the parent, a child, … (with Use Other Container). |
|       ↳ Remote Container | container |  |  | The other container (with Use Other Container). |
| Use Conversion Table | on/off |  | off | Map the value through a conversion table first. |
|   ↳ Conversion Table Name | text |  |  | The conversion table (OBC does not read conversion table files). |
| (text box) | text (several lines) |  |  | The parameters set, one line per item of the value: GEOMETRY \<geometry\> \<parameter\> or FUNCTION \<plugin\> \<parameter\>. |
| Separator | text |  | "\|" | The character between the items of the value. |

#### Data Number {#plugin-datanumber}

Class `DataNumber` · category Data · Legacy and Modern.

Data: a data field as a formatted number text.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Field Name | text |  |  | The DataPool field the plugin reads. |
| Notify Only On Change | on/off |  | off | React only when the field's value changes, not on every assignment. |
| Use Other Container | on/off |  | off | Act on another container instead of this one. |
|   ↳ Which | choice | PARENT, GrPARENT, GrGrPARENT, REMOTE | PARENT | Which other container: the parent, a child, … (with Use Other Container). |
|       ↳ Remote Container | container |  |  | The other container (with Use Other Container). |
| Use Conversion Table | on/off |  | off | Map the value through a conversion table first. |
|   ↳ Conversion Table Name | text |  |  | The conversion table (OBC does not read conversion table files). |
| Negative Numbers Display | choice | -123, (123), 123 | -123 | How negative numbers are written: with a minus sign, in brackets or without a sign. |
| Positive Numbers Display | choice | 123, +123 | 123 | How positive numbers are written: without a sign or with a plus sign. |
| Zero     Number  Display | choice | 0, +0 | 0 | How zero is written: 0 or +0. |
| Decimal Separator | choice | Point, Comma, System | Point | The character before the decimals: a point or a comma (System: a comma). |
| Replace Zero | on/off |  | off | Write the text below instead of a value of exactly zero. |
| Replace Zero by | text |  | "-" | The text written for zero (Replace Zero). |
| Decimal Places | integer | 0 … 6 | 0 | The number of decimals. |
| Force Fraction | on/off |  | off | Always write the decimals, also for whole numbers (5.00 instead of 5). |
| Use Thousand separator | on/off |  | off | Group the digits in thousands (1,000,000). |
| Thousand Separator | choice | Point, Comma, System | Comma | The character between the thousands: a point or a comma (System: a comma). |
| Data Min | number | -100000 … 100000 | 0 | The data value that maps to the minimum. |
| Data Max | number | -10000 … 100000 | 100 | The data value that maps to the maximum. |
| Value Min | number | -10000 … 10000 | 0 | The value written for Data Min. |
| Value Max | number | -10000 … 10000 | 100 | The value written for Data Max. |
| Clamp | on/off |  | off | Keep the result between the minimum and the maximum. |
| Prefix | text |  |  | Text put before the value. |
| Suffix | text |  |  | Text put after the value. |

#### Data Object {#plugin-dataobject}

Class `DataObject` · category Data · Legacy and Modern.

Data: a data field of a DataPool object type.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Field Name | text |  |  | The DataPool field the plugin reads. |
| Notify Only On Change | on/off |  | off | React only when the field's value changes, not on every assignment. |
| Type | list | OBJECT TYPES NOT DEFINED | OBJECT TYPES NOT DEFINED | The DataPool object type of the field (OBC defines no object types). |
| Type String (View Only) | text |  |  | The structure of the type, for reading only. |
| (text box) | text (several lines) |  | "Fields" | The fields of the chosen type, for reading only. |

#### Data Object Tracker {#plugin-dataobjecttracker}

Class `DataObjectTracker` · category Data · Legacy and Modern.

Data: writes a property of a container (position, …) into a DataPool object field.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Use Other Container | on/off |  | off | Act on another container instead of this one. |
|   ↳ Which | choice | PARENT, GrPARENT, GrGrPARENT, REMOTE | PARENT | Which other container: the parent, a child, … (with Use Other Container). |
|       ↳ Remote Container | container |  |  | The other container (with Use Other Container). |
| Destination Field | text |  |  | Kept for scene compatibility; has no effect. |
| Use Object Container | on/off |  | off | Kept for scene compatibility; has no effect. |
|   ↳ Which | choice | PARENT, GrPARENT, GrGrPARENT, REMOTE | PARENT | Which other container: the parent, a child, … (with Use Other Container). |
|   ↳ Data Object Container | container |  |  | Kept for scene compatibility; has no effect. |
| Track Type | choice | Position, Rotation, Scaling, BBox Size, Screen Pos, Visible | Position | Kept for scene compatibility; has no effect. |
| Format | choice | X, Y, Z, X Y, X Z, Y Z, X Y Z | X Y Z | How the value is read (one number, a vector, …). |
| Track when hidden | on/off |  | on | Kept for scene compatibility; has no effect. |
| Always Update | on/off |  | off | Kept for scene compatibility; has no effect. |
| Offset X | number | -10000 … 10000 | 0 | An offset on X. |
| Offset Y | number | -10000 … 10000 | 0 | An offset on Y. |
| Offset Z | number | -10000 … 10000 | 0 | An offset on Z. |
| Scale X | number | -10000 … 10000 | 1 | A scale on X. |
| Scale Y | number | -10000 … 10000 | 1 | A scale on Y. |
| Scale Z | number | -10000 … 10000 | 1 | A scale on Z. |
| Absolute Values | on/off |  | off | Kept for scene compatibility; has no effect. |

#### Data Parameter {#plugin-dataparameter}

Class `DataParameter` · category Data · Legacy and Modern.

Data: a data field sets any parameter of a plugin or built-in property.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Field Name | text |  |  | The DataPool field the plugin reads. |
| Notify Only On Change | on/off |  | off | React only when the field's value changes, not on every assignment. |
| Use Other Container | on/off |  | off | Act on another container instead of this one. |
|   ↳ Which | choice | PARENT, GrPARENT, GrGrPARENT, REMOTE | PARENT | Which other container: the parent, a child, … (with Use Other Container). |
|       ↳ Remote Container | container |  |  | The other container (with Use Other Container). |
| Use Conversion Table | on/off |  | off | Map the value through a conversion table first. |
|   ↳ Conversion Table Name | text |  |  | The conversion table (OBC does not read conversion table files). |
| Parameter Type | choice | Geometry, Function, Scene, Shader, Script, Scene Script | Geometry | Where the parameter is: a built-in property, a geometry, a function plugin, … |
| Function Name | text |  |  | The plugin that has the parameter. |
| Parameter Name | text |  |  | The parameter to write. |
| Data Min | number | -100000000 … 100000000 | 0 | The data value that maps to the minimum. |
| Data Max | number | -10000000 … 100000000 | 100 | The data value that maps to the maximum. |
| Value Min | number | -10000 … 10000 | 0 | The value written for Data Min. |
| Value Max | number | -10000 … 10000 | 100 | The value written for Data Max. |
| Clamp | on/off |  | off | Keep the result between the minimum and the maximum. |

#### Data Parameter Tracker {#plugin-dataparamtracker}

Class `DataParamTracker` · category Data · Legacy and Modern.

Data: writes the value of a parameter into a data field at every frame.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Output Field Name | text |  |  | The DataPool field the parameter's value is written to. |
| Use Other Container | on/off |  | off | Act on another container instead of this one. |
|   ↳ Which | choice | PARENT, GrPARENT, GrGrPARENT, REMOTE | PARENT | Which other container: the parent, a child, … (with Use Other Container). |
|       ↳ Remote Container | container |  |  | The other container (with Use Other Container). |
| Use Object Container | on/off |  | off | Kept for scene compatibility; has no effect. |
|   ↳ Which | choice | PARENT, GrPARENT, GrGrPARENT, REMOTE | PARENT | Which other container: the parent, a child, … (with Use Other Container). |
| Data Object Container | container |  |  | Kept for scene compatibility; has no effect. |
| Parameter Type | choice | Geometry, Function, Alpha | Geometry | Where the parameter is: a built-in property, a geometry, a function plugin, … |
| Function Name | text |  |  | The plugin that has the parameter. |
| Parameter Name | text |  | "text" | The parameter to write. |
| Always Update | on/off |  | on | Write the value in every frame; off: only when it changes. |

#### Data Position {#plugin-dataposition}

Class `DataPosition` · category Data · Legacy and Modern.

Data: a data field sets the container's position.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Field Name | text |  |  | The DataPool field the plugin reads. |
| Notify Only On Change | on/off |  | off | React only when the field's value changes, not on every assignment. |
| Use Other Container | on/off |  | off | Act on another container instead of this one. |
|   ↳ Which | choice | PARENT, GrPARENT, GrGrPARENT, REMOTE | PARENT | Which other container: the parent, a child, … (with Use Other Container). |
|       ↳ Remote Container | container |  |  | The other container (with Use Other Container). |
| Use Conversion Table | on/off |  | off | Map the value through a conversion table first. |
|   ↳ Conversion Table Name | text |  |  | The conversion table (OBC does not read conversion table files). |
| Format | choice | X, Y, Z, X Y, X Z, Y Z, X Y Z, LL, LLZ, Sphere | Y | How the value is read (one number, a vector, …). |
| Incremental Change | on/off |  | off | Add the value to the current one instead of replacing it. |
| Sphere Radius | number | 0 … 1e06 | 100 | The radius of the globe for the Sphere format, which turns latitude, longitude and an optional altitude into a position on it. |
| Separate Parameters | on/off |  | off | Give each axis its own data and position range (the X, Y and Z settings below) instead of the common ones. |
| Data Min | number | -100000000 … 100000000 | 0 | The data value that maps to the minimum. |
| Data Max | number | -10000000 … 100000000 | 100 | The data value that maps to the maximum. |
| Position Min | number | -10000 … 10000 | 0 | The position for Data Min. |
| Position Max | number | -10000 … 10000 | 100 | The position for Data Max. |
| X Min | number | -100000000 … 100000000 | 0 | The data value that maps to X Position Min (Separate Parameters). |
| X Max | number | -10000000 … 100000000 | 100 | The data value that maps to X Position Max (Separate Parameters). |
| X Position Min | number | -10000 … 10000 | 0 | The X position written for X Min (Separate Parameters). |
| X Position Max | number | -10000 … 10000 | 100 | The X position written for X Max (Separate Parameters). |
| Y Min | number | -100000000 … 100000000 | 0 | The data value that maps to Y Position Min (Separate Parameters). |
| Y Max | number | -10000000 … 100000000 | 100 | The data value that maps to Y Position Max (Separate Parameters). |
| Y Position Min | number | -10000 … 10000 | 0 | The Y position written for Y Min (Separate Parameters). |
| Y Position Max | number | -10000 … 10000 | 100 | The Y position written for Y Max (Separate Parameters). |
| Z Min | number | -100000000 … 100000000 | 0 | The data value that maps to Z Position Min (Separate Parameters). |
| Z Max | number | -10000000 … 100000000 | 100 | The data value that maps to Z Position Max (Separate Parameters). |
| Z Position Min | number | -10000 … 10000 | 0 | The Z position written for Z Min (Separate Parameters). |
| Z Position Max | number | -10000 … 10000 | 100 | The Z position written for Z Max (Separate Parameters). |
| Clamp | on/off |  | off | Keep the result between the minimum and the maximum. |

#### Data Rotation {#plugin-datarotation}

Class `DataRotation` · category Data · Legacy and Modern.

Data: a data field sets the container's rotation.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Field Name | text |  |  | The DataPool field the plugin reads. |
| Notify Only On Change | on/off |  | off | React only when the field's value changes, not on every assignment. |
| Use Other Container | on/off |  | off | Act on another container instead of this one. |
|   ↳ Which | choice | PARENT, GrPARENT, GrGrPARENT, REMOTE | PARENT | Which other container: the parent, a child, … (with Use Other Container). |
|       ↳ Remote Container | container |  |  | The other container (with Use Other Container). |
| Use Conversion Table | on/off |  | off | Map the value through a conversion table first. |
|   ↳ Conversion Table Name | text |  |  | The conversion table (OBC does not read conversion table files). |
| Format | choice | X, Y, Z, X Y, X Z, Y Z, X Y Z | Z | How the value is read (one number, a vector, …). |
| Incremental Change | on/off |  | off | Add the value to the current one instead of replacing it. |
| Data Min | number | -100000000 … 100000000 | 0 | The data value that maps to the minimum. |
| Data Max | number | -100000000 … 100000000 | 100 | The data value that maps to the maximum. |
| Rotation Min | number | -10000000 … 10000000 | 0 | The rotation, in degrees, written for Data Min. |
| Rotation Max | number | -10000000 … 10000000 | 100 | The rotation, in degrees, written for Data Max. |
| Clamp | on/off |  | off | Keep the result between the minimum and the maximum. |

#### Data Scale {#plugin-datascale}

Class `DataScale` · category Data · Legacy and Modern.

Data: a data field sets the container's scaling.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Field Name | text |  |  | The DataPool field the plugin reads. |
| Notify Only On Change | on/off |  | off | React only when the field's value changes, not on every assignment. |
| Use Other Container | on/off |  | off | Act on another container instead of this one. |
|   ↳ Which | choice | PARENT, GrPARENT, GrGrPARENT, REMOTE | PARENT | Which other container: the parent, a child, … (with Use Other Container). |
|       ↳ Remote Container | container |  |  | The other container (with Use Other Container). |
| Use Conversion Table | on/off |  | off | Map the value through a conversion table first. |
|   ↳ Conversion Table Name | text |  |  | The conversion table (OBC does not read conversion table files). |
| Format | choice | X, Y, Z, X Y, X Z, Y Z, X Y Z | X Y Z | How the value is read (one number, a vector, …). |
| Incremental Change | on/off |  | off | Add the value to the current one instead of replacing it. |
| Data Min | number | -100000000 … 100000000 | 0 | The data value that maps to the minimum. |
| Data Max | number | -100000000 … 100000000 | 100 | The data value that maps to the maximum. |
| Scale Min | number | -10000000 … 10000000 | 0 | The scaling written for Data Min. |
| Scale Max | number | -10000000 … 10000000 | 100 | The scaling written for Data Max (results below 0 become 0). |
| Clamp | on/off |  | off | Keep the result between the minimum and the maximum. |

#### Data Selector {#plugin-dataselector}

Class `DataSelector` · category Data · Legacy and Modern.

Data: a data field chooses which child is visible.

*In OBC:* Approximation: the dissolve between children is not animated.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Field Name | text |  |  | The DataPool field the plugin reads. |
| Notify Only On Change | on/off |  | off | React only when the field's value changes, not on every assignment. |
| Use Other Container | on/off |  | off | Act on another container instead of this one. |
|   ↳ Which | choice | PARENT, GrPARENT, GrGrPARENT, REMOTE | PARENT | Which other container: the parent, a child, … (with Use Other Container). |
|       ↳ Remote Container | container |  |  | The other container (with Use Other Container). |
| Use Conversion Table | on/off |  | off | Map the value through a conversion table first. |
|   ↳ Conversion Table Name | text |  |  | The conversion table (OBC does not read conversion table files). |
| First Container Is | choice | 0, 1 | 0 | The value that shows the first child: 0 or 1. |
| Value ReScaling | on/off |  | off | Map the value from Data Min … Data Max onto the children first, instead of using it as the child number. |
| Data Min | number | -100000000 … 100000000 | 0 | The data value that maps to the minimum. |
| Data Max | number | -10000000 … 100000000 | 100 | The data value that maps to the maximum. |
| Switch All ON Until Value | on/off |  | off | Show every child up to the chosen one, not only the chosen one. |
| Enable Dissolve | on/off |  | off | Fade between the children instead of switching at once. |
|   ↳ Dissolve Time (frames) | integer | 1 … 1000 | 50 | How long the fade takes, in frames. |
|   ↳ Turn Off on Alpha=0 | on/off |  | off | Switch a child off once it has faded out completely. |
|   ↳ Dissolve on Rewind | on/off |  | on | Fade also when the scene is reset to its start. |

#### Data Structure {#plugin-datastructure}

Class `DataStructure` · category Data · Legacy and Modern.

Data: registers a structure field of the DataPool.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Field Name | text |  |  | The DataPool field the plugin reads. |
| Notify Only On Change | on/off |  | off | React only when the field's value changes, not on every assignment. |
| Use Other Container | on/off |  | off | Act on another container instead of this one. |
|   ↳ Which | choice | PARENT, GrPARENT, GrGrPARENT, REMOTE | PARENT | Which other container: the parent, a child, … (with Use Other Container). |
|       ↳ Remote Container | container |  |  | The other container (with Use Other Container). |
| Use Conversion Table | on/off |  | off | Map the value through a conversion table first. |
|   ↳ Conversion Table Name | text |  |  | The conversion table (OBC does not read conversion table files). |

#### Data Switch {#plugin-dataswitch}

Class `DataSwitch` · category Data · Legacy and Modern.

Data: a data field switches the container on or off.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Field Name | text |  |  | The DataPool field the plugin reads. |
| Notify Only On Change | on/off |  | off | React only when the field's value changes, not on every assignment. |
| Use Other Container | on/off |  | off | Act on another container instead of this one. |
|   ↳ Which | choice | PARENT, GrPARENT, GrGrPARENT, REMOTE | PARENT | Which other container: the parent, a child, … (with Use Other Container). |
|       ↳ Remote Container | container |  |  | The other container (with Use Other Container). |
| Use Conversion Table | on/off |  | off | Map the value through a conversion table first. |
|   ↳ Conversion Table Name | text |  |  | The conversion table (OBC does not read conversion table files). |
| Value Role | choice | Default (1/0), Show, Hide | Default (1/0) | Default (1/0): 1 shows the container, anything else hides it; Show: shown only when the field equals Value; Hide: hidden when the field equals Value. |
| Value | text |  |  | The value compared with the field (Show and Hide). |

#### Data Table {#plugin-datatable}

Class `DataTable` · category Data · Legacy and Modern.

Data: an array of DataPool objects.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Table Name | text |  | "Table" | Kept for scene compatibility; has no effect. |
| Type | list | NO OBJECT TYPES DEFINED | NO OBJECT TYPES DEFINED | The DataPool object type of the table's entries (OBC defines no object types). |
| Type String (View Only) | text |  |  | The structure of the type, for reading only. |
| (text box) | text (several lines) |  | "Fields" | The fields of the chosen type, for reading only. |

#### Data Temo {#plugin-datatemo}

Class `DataTemo` · category Data · Legacy and Modern.

Data: a data field chooses the tile of a tiled texture (with Temo).

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Field Name | text |  |  | The DataPool field the plugin reads. |
| Notify Only On Change | on/off |  | off | React only when the field's value changes, not on every assignment. |
| Use Other Container | on/off |  | off | Act on another container instead of this one. |
|   ↳ Which | choice | PARENT, GrPARENT, GrGrPARENT, REMOTE | PARENT | Which other container: the parent, a child, … (with Use Other Container). |
|       ↳ Remote Container | container |  |  | The other container (with Use Other Container). |
| Use Conversion Table | on/off |  | off | Map the value through a conversion table first. |
|   ↳ Conversion Table Name | text |  |  | The conversion table (OBC does not read conversion table files). |
| Format | choice | X, Y, X Y | X | How the value is read (one number, a vector, …). |
| Matrix Width (Cells in row) | integer | 1 … 999999 | 1 | The number of tiles across the texture. |
| Matrix Height (Cells in column) | integer | 1 … 999999 | 1 | The number of tiles down the texture. |

#### Data Text {#plugin-datatext}

Class `DataText` · category Data · Legacy and Modern.

Data: a data field sets the container's text.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Field Name | text |  |  | The DataPool field the plugin reads. |
| Notify Only On Change | on/off |  | off | React only when the field's value changes, not on every assignment. |
| Use Other Container | on/off |  | off | Act on another container instead of this one. |
|   ↳ Which | choice | PARENT, GrPARENT, GrGrPARENT, REMOTE | PARENT | Which other container: the parent, a child, … (with Use Other Container). |
|       ↳ Remote Container | container |  |  | The other container (with Use Other Container). |
| Use Conversion Table | on/off |  | off | Map the value through a conversion table first. |
|   ↳ Conversion Table Name | text |  |  | The conversion table (OBC does not read conversion table files). |
| Prefix | text |  |  | Text put before the value. |
| Suffix | text |  |  | Text put after the value. |
| Rebuild Now | integer | 0 … 1 | 0 | Rebuild the text at once. |
| Trim Options | on/off |  | off | Show the options that cut the value. |
|   ↳ No Delimiter -\> Empty String | on/off |  | off | An empty text when the delimiter is not found. |
|   ↳ Remove Prefix Until (including) | on/off |  | off | Remove everything up to the Sub String. |
|       ↳ Sub String | text |  | "\[" | The text to look for. |
|   ↳ Remove Suffix From (including) | on/off |  | off | Remove everything from the Sub String on. |
|       ↳ Sub String | text |  | "\]" | The text to look for. |
|   ↳ Choose an Entry | on/off |  | off | Take one entry of a list. |
|       ↳ Delimiter | text |  | "::" | The character between the entries. |
|       ↳ Number | integer | -999 … 999 | 1 | Which entry (negative: from the end). |
|   ↳ Choose Characters | on/off |  | off | Take some characters only. |
|       ↳ Range | text |  | "1-5" | Which characters or lines, e.g. 1-5. |
|   ↳ Choose Lines | on/off |  | off | Take some lines only. |
|       ↳ Range | text |  | "2-3" | Which characters or lines, e.g. 1-5. |
| Replace back slash n by EOL | on/off |  | off | Turn \\n into line breaks. |
| Replace back slash Quotation by Quotation | on/off |  | off | Turn \\" into ". |
| Convert Case | choice | None, Lower, Upper, Word, Sentence | None | Change the case of the text. |
|   ↳ Use Unicode for Conversion | on/off |  | off | Change the case of every alphabet, not only of ASCII. |

#### Data Text Kerning {#plugin-datatextkerning}

Class `DataTextKerning` · category Data · Legacy and Modern.

Data: a data field sets the text's kerning.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Field Name | text |  |  | The DataPool field the plugin reads. |
| Notify Only On Change | on/off |  | off | React only when the field's value changes, not on every assignment. |
| Use Other Container | on/off |  | off | Act on another container instead of this one. |
|   ↳ Which | choice | PARENT, GrPARENT, GrGrPARENT, REMOTE | PARENT | Which other container: the parent, a child, … (with Use Other Container). |
|       ↳ Remote Container | container |  |  | The other container (with Use Other Container). |
| Use Conversion Table | on/off |  | off | Map the value through a conversion table first. |
|   ↳ Conversion Table Name | text |  |  | The conversion table (OBC does not read conversion table files). |

#### Data Texture {#plugin-datatexture}

Class `DataTexture` · category Data · Legacy and Modern.

Data: a data field of texture commands.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Field Name | text |  |  | The DataPool field the plugin reads. |
| Notify Only On Change | on/off |  | off | React only when the field's value changes, not on every assignment. |
| Use Other Container | on/off |  | off | Act on another container instead of this one. |
|   ↳ Which | choice | PARENT, GrPARENT, GrGrPARENT, REMOTE | PARENT | Which other container: the parent, a child, … (with Use Other Container). |
|       ↳ Remote Container | container |  |  | The other container (with Use Other Container). |
| Use Conversion Table | on/off |  | off | Map the value through a conversion table first. |
|   ↳ Conversion Table Name | text |  |  | The conversion table (OBC does not read conversion table files). |

#### Data Time {#plugin-datatime}

Class `DataTime` · category Data · Legacy and Modern.

Data: a time value broken down into data fields (hours, minutes, day names, …).

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Field Name | text |  |  | The DataPool field the plugin reads. |
| Notify Only On Change | on/off |  | off | React only when the field's value changes, not on every assignment. |
| DP Variables Prefix | text |  | "T1" | The start of the names of the fields written (PREFIX\_DAY, PREFIX\_HOUR, PREFIX\_MIN, PREFIX\_DAYNAME, …). |
| DP Variables Scope | choice | Local, Global | Local | Kept for scene compatibility; has no effect. |
| Input Is Machine Time | on/off |  | off | Use the computer's current local time instead of the field's value. |
| DP Variables Update Mode | choice | On Input Field Change, On Time Change (Continuous) | On Input Field Change | On Input Field Change: the fields are written when the input field is assigned; On Time Change (Continuous): the computer's current time is written in every frame. |
| Input Field Format | choice | Minutes, Seconds, MiliSeconds, ISO 8601 | Minutes | How the input is given: a count of minutes, seconds or milliseconds since 1 January 1970 (UTC), or an ISO 8601 date and time text. |
| Output Field Time Zone | choice | Original TZ, Machine TZ, UTC | Original TZ | The time zone of the fields for ISO 8601 input. Original TZ: the zone written in the text; Machine TZ: the computer's zone; UTC. |
| Output Field Time Zone | choice | As Is, UTC-\>Local, Local-\>UTC | As Is | The time zone of the fields for numeric input. As Is: UTC; UTC-\>Local: turned into the computer's local time; Local-\>UTC: the other way. |
| Offset Field | choice | Days, Hours, Minutes, Seconds, MiliSeconds | Hours | The unit of Offset, which is added to the input time. |
| Offset | integer | -999999 … 999999 | 0 | An offset. |
| Leading Zero | on/off |  | off | Write day, month, hours, minutes and seconds with two digits (07). |
| Day Names | text |  |  | Own names of the days from Sunday on, separated by commas or spaces (empty: English names). |
| Month Names | text |  |  | Own names of the months from January on, separated by commas or spaces (empty: English names). |
| Hour Names | text |  |  | Own names of the hours from 0 on, separated by commas or spaces (empty: the hour number). |
| Replace Yesterday by | text |  |  | The relative day name for yesterday (empty: Yesterday). |
| Replace Today by | text |  |  | The relative day name for today (empty: Today). |
| Replace Tomorrow by | text |  |  | The relative day name for tomorrow (empty: Tomorrow). |
| Initialize | button |  |  | Reads the current state again and recomputes. |
| Reset | button |  |  | Back to the defaults. |
| Week Director | text |  |  | Kept for scene compatibility; has no effect. |

#### Data Timer {#plugin-datatimer}

Class `DataTimer` · category Data · Legacy and Modern.

Data: runs a DataPool action periodically.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Field Name | text |  |  | The DataPool field the plugin reads. |
| Notify Only On Change | on/off |  | off | React only when the field's value changes, not on every assignment. |
| Action | text |  |  | The commands run. |
| Enabled | on/off |  | off | Run the action repeatedly. |
| Interval - in miliseconds | integer | 100 … 86400000 | 1000 | The time between two runs of the action, in milliseconds. |

#### Data World Position {#plugin-datawposition}

Class `DataWPosition` · category Data · Legacy and Modern.

Data: a data field into a world (map) position.

*In OBC:* Approximation: map positions are not modelled.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Field Name | text |  |  | The DataPool field the plugin reads. |
| Notify Only On Change | on/off |  | off | React only when the field's value changes, not on every assignment. |
| Use Other Container | on/off |  | off | Act on another container instead of this one. |
|   ↳ Which | choice | PARENT, GrPARENT, GrGrPARENT, REMOTE | PARENT | Which other container: the parent, a child, … (with Use Other Container). |
|       ↳ Remote Container | container |  |  | The other container (with Use Other Container). |
| Use Conversion Table | on/off |  | off | Map the value through a conversion table first. |
|   ↳ Conversion Table Name | text |  |  | The conversion table (OBC does not read conversion table files). |
| Format | choice | Long Lat \[Altitude\], Lat Long \[Altitude\] | Long Lat \[Altitude\] | How the value is read (one number, a vector, …). |

### Default {#plugins-container-default}

#### Magnifier Controller {#plugin-globalmagnifiercontroller}

Class `GlobalMagnifierController` · category Default · Legacy.

Drives a global magnifier effect.

*In OBC:* Stored only: OBC has no global magnifier; nothing is drawn.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Scale | number | 1 … 100 | 2 | A scale factor. |
| Ellipsis | number | -10 … 10 | 0 | How elliptic the magnifier is (0: round). |
| Alpha | number | 0 … 100 | 100 | The transparency (100: opaque). |
| Active | on/off |  | on | Switch it on. |

#### Trio Scroll Element {#plugin-trioscrollelement}

Class `TrioScrollElement` · category Default · Legacy and Modern.

The spaces and ease points of one element of a Trio Scroll.

*In OBC:* Approximation: only the extra spaces are used; the ease points and the prototype are stored.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Prototype | text |  |  | Kept for scene compatibility; has no effect. |
| Extra Space before Element | number | -1000 … 1000 | 0 | Extra space in front of this element in the scroll. |
| Extra Space after Element | number | -1000 … 1000 | 0 | Extra space after this element in the scroll. |
| Easepoint 0 Enabled | on/off |  | off | Kept for scene compatibility; has no effect. |
| Identifier | text |  | "0" | Kept for scene compatibility; has no effect. |
| Slow Down Length (EaseOut) | number | 0 … 10000 | 100 | Kept for scene compatibility; has no effect. |
| Speed Up Length (EaseIn) | number | 0 … 10000 | 100 | Kept for scene compatibility; has no effect. |
| Pause Time in Seconds, or -1 (indefinitely) | number | -1 … 10000 | -1 | Kept for scene compatibility; has no effect. |
| Element Alignment (0.5 for center) | number | -1000 … 1000 | 0.5 | Kept for scene compatibility; has no effect. |
| Scroll Area Alignment (0.5 for center) | number | -1000 … 1000 | 0.5 | Kept for scene compatibility; has no effect. |
| Easepoint 1 Enabled | on/off |  | off | Kept for scene compatibility; has no effect. |
| Identifier | text |  | "1" | Kept for scene compatibility; has no effect. |
| Slow Down Length (EaseOut) | number | 0 … 10000 | 100 | Kept for scene compatibility; has no effect. |
| Speed Up Length (EaseIn) | number | 0 … 10000 | 100 | Kept for scene compatibility; has no effect. |
| Pause Time in Seconds, or -1 (indefinitely) | number | -1 … 10000 | -1 | Kept for scene compatibility; has no effect. |
| Element Alignment (0.5 for center) | number | -1000 … 1000 | 0.5 | Kept for scene compatibility; has no effect. |
| Scroll Area Alignment (0.5 for center) | number | -1000 … 1000 | 0.5 | Kept for scene compatibility; has no effect. |
| Easepoint 2 Enabled | on/off |  | off | Kept for scene compatibility; has no effect. |
| Identifier | text |  | "2" | Kept for scene compatibility; has no effect. |
| Slow Down Length (EaseOut) | number | 0 … 10000 | 100 | Kept for scene compatibility; has no effect. |
| Speed Up Length (EaseIn) | number | 0 … 10000 | 100 | Kept for scene compatibility; has no effect. |
| Pause Time in Seconds, or -1 (indefinitely) | number | -1 … 10000 | -1 | Kept for scene compatibility; has no effect. |
| Element Alignment (0.5 for center) | number | -1000 … 1000 | 0.5 | Kept for scene compatibility; has no effect. |
| Scroll Area Alignment (0.5 for center) | number | -1000 … 1000 | 0.5 | Kept for scene compatibility; has no effect. |
| Easepoint 3 Enabled | on/off |  | off | Kept for scene compatibility; has no effect. |
| Identifier | text |  | "3" | Kept for scene compatibility; has no effect. |
| Slow Down Length (EaseOut) | number | 0 … 10000 | 100 | Kept for scene compatibility; has no effect. |
| Speed Up Length (EaseIn) | number | 0 … 10000 | 100 | Kept for scene compatibility; has no effect. |
| Pause Time in Seconds, or -1 (indefinitely) | number | -1 … 10000 | -1 | Kept for scene compatibility; has no effect. |
| Element Alignment (0.5 for center) | number | -1000 … 1000 | 0.5 | Kept for scene compatibility; has no effect. |
| Scroll Area Alignment (0.5 for center) | number | -1000 … 1000 | 0.5 | Kept for scene compatibility; has no effect. |
| Easepoint 4 Enabled | on/off |  | off | Kept for scene compatibility; has no effect. |
| Identifier | text |  | "4" | Kept for scene compatibility; has no effect. |
| Slow Down Length (EaseOut) | number | 0 … 10000 | 100 | Kept for scene compatibility; has no effect. |
| Speed Up Length (EaseIn) | number | 0 … 10000 | 100 | Kept for scene compatibility; has no effect. |
| Pause Time in Seconds, or -1 (indefinitely) | number | -1 … 10000 | -1 | Kept for scene compatibility; has no effect. |
| Element Alignment (0.5 for center) | number | -1000 … 1000 | 0.5 | Kept for scene compatibility; has no effect. |
| Scroll Area Alignment (0.5 for center) | number | -1000 … 1000 | 0.5 | Kept for scene compatibility; has no effect. |

### Presenter {#plugins-container-presenter}

#### Bar {#plugin-bar}

Class `Bar` · category Presenter · Legacy and Modern.

Presenter: maps a value onto its container's position, rotation, scale or a parameter, as one bar of a chart.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Standalone | on/off |  | off | Use the plugin's own Value instead of the one given by a Bar Values or Bar Value plugin above it; without either nothing is shown. |
| Bar Min | number | -9999999 … 9999999 | 0 | The value of the smallest bar. |
| Bar Max | number | -9999999 … 9999999 | 100 | The value of the largest bar. |
| Value | number | -9999999 … 9999999 | 0 | The value shown. |
| Obj Min | number | -9999999 … 9999999 | 0 | What the container gets for the Bar Min value (the low end of the output range). |
| Obj Max | number | -9999999 … 9999999 | 100 | What the container gets for the Bar Max value (the high end of the output range). |
| Param Type | choice | Param, Position, Rotation, Scale, Alpha, Text | Param | What the value drives. Param: a geometry parameter named in Param Name; Position, Rotation, Scale: that transformation of the container; Text: the container's text; Alpha: nothing yet. |
| Param Name | text |  |  | The name of the geometry parameter set by the value (Param Type Param). |
| Position | choice | X, Y, Z | X | The axis of the position set by the value (Param Type Position). |
| Rotation | choice | X, Y, Z | X | A rotation, in degrees. |
| Scale | choice | All, X, Y, Z | All | A scale factor. |
| Text | choice | Integer, Float, Formatted | Integer | How the value is written as text (Param Type Text). Integer: rounded to a whole number; Float: two decimals; Formatted: not written. |
| Initialize | button |  |  | Reads the current state again and recomputes. |

#### Bar Value {#plugin-barvalue}

Class `BarValue` · category Presenter · Legacy and Modern.

Presenter: one value that the Bar plugins below it show, with a threshold that can run a command.

*In OBC:* Approximation: the threshold commands are not run.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Bar Min | number | -9999999 … 9999999 | 0 | Kept for scene compatibility; has no effect. |
| Bar Max | number | -9999999 … 9999999 | 100 | The value of the largest bar, given to every Bar plugin below. |
| Value | number | -9999999 … 9999999 | 0 | The value given to every Bar plugin below. |
| control counters | on/off |  | on | Kept for scene compatibility; has no effect. |
| Type | choice | Off, Up, Down | Off | Kept for scene compatibility; has no effect. |
| Threshold | number | -9999999 … 9999999 | 0 | The limit at which it acts. |
| Command | text |  |  | Kept for scene compatibility; has no effect. |
| Type | choice | Off, Up, Down | Off | Kept for scene compatibility; has no effect. |
| Threshold | number | -9999999 … 9999999 | 0 | The limit at which it acts. |
| Command | text |  |  | Kept for scene compatibility; has no effect. |
| Type | choice | Off, Up, Down | Off | Kept for scene compatibility; has no effect. |
| Threshold | number | -9999999 … 9999999 | 0 | The limit at which it acts. |
| Command | text |  |  | Kept for scene compatibility; has no effect. |
| Type | choice | Off, Up, Down | Off | Kept for scene compatibility; has no effect. |
| Threshold | number | -9999999 … 9999999 | 0 | The limit at which it acts. |
| Command | text |  |  | Kept for scene compatibility; has no effect. |
| Type | choice | Off, Up, Down | Off | Kept for scene compatibility; has no effect. |
| Threshold | number | -9999999 … 9999999 | 0 | The limit at which it acts. |
| Command | text |  |  | Kept for scene compatibility; has no effect. |

#### Bar Values {#plugin-barvalues}

Class `BarValues` · category Presenter · Legacy and Modern.

Presenter: the values of up to 25 bars, for the Bar plugins of the children.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Num Bars | integer | 1 … 25 | 1 | How many bars. |
| Auto Max | choice | Manual, Auto | Manual | Take the largest value as the maximum. |
| Bar Max | number | -9999999 … 9999999 | 100 | The value of the largest bar, given to every bar (Auto Max Manual). |
| Bar Min | number | -9999999 … 9999999 | 0 | The value of the smallest bar, given to every bar. |
| Scale | number | 0 … 1 | 1 | A scale factor. |
| Bar Animation | number | 0 … 24 | 1 | Grows the bars one after another; each whole step fully raises one more bar (0: none, Num Bars: all). |
| Bar Value  1 … Bar Value  25 | number | 0 … 999999 | 1 | One for each of 25 entries. |

#### Pie Slice {#plugin-pieslice}

Class `PieSlice` · category Presenter · Legacy and Modern.

Presenter: one slice of a pie, with an offset and a text.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Obj Min | number | 0 … 360 | 0 | An extra turn of the slice, in degrees, added to where it starts. |
| Obj Max | number | 0 … 360 | 360 | Kept for scene compatibility; has no effect. |
| Offset | number | 0 … 100000 | 0 | An offset. |
| Text Offset | number | -100000 … 100000 | 0 | How far from the centre the slice's text is placed, along the middle of the slice. |
| Control Text Values | choice | No, Integer, Float, Formatted | No | Write the slice's value into its first text child. No: leave the text; Integer: a whole number; Float: two decimals; Formatted: not written. |
| Initialize | button |  |  | Reads the current state again and recomputes. |

#### Pie Values {#plugin-pievalues}

Class `PieValues` · category Presenter · Legacy and Modern.

Presenter: the values of up to 20 pie slices.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Pie Min | number | -9999999 … 9999999 | 0 | The value at the start of the full circle; together with Pie Max it sets how many degrees one unit takes. |
| Pie Max | number | -9999999 … 9999999 | 100 | The value of the full circle (360 degrees), counted from Pie Min. |
| Min Value | number | -9999999 … 9999999 | 0 | Where the first slice starts, in values. |
| Max Value | number | -9999999 … 9999999 | 100 | Where the slices stop, in values; slices beyond it are cut off. |
| Scale | number | 0 … 1 | 1 | A scale factor. |
| Slice | number | 0 … 19 | 19 | Grows the slices one after another; each whole step fully opens one more slice. |
| Value 0 … Value 19 | number | 0 … 9999999 | 0 | One for each of 20 entries. |

### RealFX {#plugins-container-realfx}

#### Collider Source {#plugin-rfxcollidersrc}

Class `RfxColliderSrc` · category RealFX · Legacy.

Collider Source: makes its container an obstacle for particles with a Collider Target, as a sphere or a box around its geometry.

*In OBC:* Approximation: close to the original.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Object Type | choice | Auto, Sphere, Box | Auto | Auto: a sphere for a Sphere geometry, else a box. Sphere or Box: that shape. |
| Bounce | number | 0 … 200 | 50 | How much speed the particles keep when they bounce, in percent. |
| Random | number | 0 … 200 | 20 | How much the bounce direction varies, in percent. |
| Flag1 … Flag8 | on/off |  | on | Acts on targets that have the same flag on (Flag2 … Flag8 alike). |

#### Collider Target {#plugin-rfxcollidertgt}

Class `RFxColliderTgt` · category RealFX · Legacy and Modern (acts in Legacy scenes only).

Collider Target: lets the particles of an RFxSmoke on the same container bounce off, or die on, containers that have a Collider Source.

*In OBC:* Approximation: close to the original.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Flag1 … Flag8 | on/off |  | on | Collide with sources that have the same flag on (Flag2 … Flag8 alike). |
| Bounce | on/off |  | on | On: particles bounce off the obstacles. Off: they die when they hit one. |
| Proximity Fade | on/off |  | off | Fade the particles out as they come close to an obstacle. |
| Fade Range | number | 0 … 100 | 20 | The distance over which they fade, in percent of the obstacle's size. |

#### Lat Long {#plugin-rfxlatlong}

Class `RFxLatLong` · category RealFX · Legacy and Modern (acts in Legacy scenes only).

Lat Long: wraps the particles of an RFxSmoke on the same container around a globe; they are born between a longitude and latitude range at a height above it.

*In OBC:* Approximation: close to the original.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Radius | number | 5 … 1000 | 100 | The globe's radius. |
| Spawn Min Long | number | -360 … 360 | 0 | The western edge of the birth area, in degrees. |
| Spawn Max Long | number | -360 … 360 | 50 | The eastern edge of the birth area, in degrees. |
| Spawn Min Lat | number | -90 … 90 | 0 | The southern edge of the birth area, in degrees. |
| Spawn Max Lat | number | -90 … 90 | 50 | The northern edge of the birth area, in degrees. |
| Update From Globe | on/off |  | on | Take the radius from a Globe geometry on the container or its parent. |
| Spawn Min Alt | number | -1000 … 1000 | 1 | The lowest birth height above the globe. |
| Spawn Max Alt | number | -1000 … 1000 | 1 | The highest birth height above the globe. |
| Orientation | choice | Horizontal, Radial | Horizontal | How the sprites lie on the globe. |
| Trim Radius | number | -1000 … 1000 | 0 | Particles closer to the centre than the radius plus this are hidden. |
| Normalize Size | on/off |  | off | Scale the particle sizes with the globe radius (100 = unchanged). |

#### Magnet {#plugin-rfxmagnet}

Class `RFxMagnet` · category RealFX · Legacy and Modern (acts in Legacy scenes only).

Pulls the particles of an RFxSmoke on the same container towards a point (pushes them away with a negative amount).

*In OBC:* Approximation: close to the original.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Amount | number | -2000 … 2000 | 200 | The strength of the pull. |
| Center X | number | -1e06 … 1e06 | 0 | The magnet's position along x. |
| Center Y | number | -1e06 … 1e06 | 0 | The magnet's position along y. |
| Center Z | number | -1e06 … 1e06 | 0 | The magnet's position along z. |
| Power Law | number | -2 … 3 | 0 | How fast the pull weakens with the distance (0: not at all, 2: with its square). |
| Min Distance Clamp | number | 0 … 99999.9 | 1 | Closer than this, the pull stops growing. |

#### Turbulance {#plugin-rfxturb}

Class `RFxTurb` · category RealFX · Legacy and Modern (acts in Legacy scenes only).

Turbulance: swirls the particles of an RFxSmoke on the same container with a smooth random flow field.

*In OBC:* Approximation: the flow field is close to the original's.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Amount | number | -2000 … 2000 | 200 | The strength of the swirls. |
| Inertia | number | 5 … 1000 | 100 | How slowly the particles follow the flow (larger: smoother). |
| Wavelength | number | 1 … 2000 | 25 | The size of the swirls, in units. |
| Update Rate | number | 1 … 2000 | 100 | How fast the flow field changes over time. |

#### Vortex {#plugin-rfxvortex}

Class `RFxVortex` · category RealFX · Legacy and Modern (acts in Legacy scenes only).

Turns the particles of an RFxSmoke on the same container around an axis.

*In OBC:* Approximation: close to the original.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Amount | number | -2000 … 2000 | 200 | The speed of the turn. |
| Inertia | number | 5 … 1000 | 100 | How slowly the particles take up the turn. |
| Center X | number | -1e06 … 1e06 | 0 | The axis position along x. |
| Center Y | number | -1e06 … 1e06 | 0 | The axis position along y. |
| Center Z | number | -1e06 … 1e06 | 0 | The axis position along z. |
| Rot X | number | -1e06 … 1e06 | 0 | Tilts the axis (straight up) about x, in degrees. |
| Rot Y | number | -1e06 … 1e06 | 0 | Turns the axis about y, in degrees. |

### SplineFX {#plugins-container-splinefx}

#### 2D Follow {#plugin-2dfollow}

Class `2DFollow` · category SplineFX · Legacy and Modern.

Places its container on a 2D Ribbon at a position along the ribbon's path, optionally turned with the path.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Progress Mode | choice | By Length, By Control Points | By Length | Path Position counts along the length or by control points. |
| Path Position | number | -100000 … 100000 | 0 | Where on the path the container is, in percent. |
| Path Position | number | -100000 … 100000 | 1 | Where on the path the container is, in percent. |
| Position Wrap | choice | Interpolate, Clamp, Repeat | Interpolate | Beyond the ends: interpolate, stop at the end or repeat. |
| Set Remote Container | on/off |  | off | Follow the ribbon of 2DRibbon Container (off: the parent's). |
|   ↳ 2DRibbon Container | container |  |  | The container with the 2D Ribbon. |
| Translation Offset | number | -1000 … 1000 | 0 | Moves the container off the path. |
| Keep Orientation | on/off |  | on | Do not turn with the path. |
| Orientation Offset | number | -180 … 180 | 0 | An extra rotation, in degrees. |

### TextFx {#plugins-container-textfx}

#### ConvertCase {#plugin-convertcase}

Class `ConvertCase` · category TextFx · Legacy.

Writes its text into the container's text in capitals or small letters.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Text Case | choice | Upper, Lower | Upper | Capitals or small letters. |
| (text box) | text (several lines) |  |  | The text written into the container, in capitals or small letters as set by Text Case. |

#### Mark Text {#plugin-marktext}

Class `MarkText` · category TextFx · Legacy.

Highlights the parts of a text that match a word or a regular expression.

*In OBC:* Approximation: the highlight bar is not drawn.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| (text box) | text (several lines) |  | "Text to Mark" | The word or regular expression to look for in the text. |
| Multiple Marks | on/off |  | off | Mark every match, not only the first. |
| Marks Spaces | on/off |  | off | Let the highlight run across the spaces between marked characters. |
| Use Regular Expression | on/off |  | off | Read the search text as a regular expression instead of plain text. |
|   ↳ Only Matched Group | on/off |  | on | Mark only the parts of a match in brackets (the groups), not the whole match. |
|   ↳ Case Insensitive | on/off |  | off | Kept for scene compatibility; has no effect. |
|   ↳ Grammar | choice | ECMA, Basic, Extended, Awk, Grep, Egrep | ECMA | The kind of regular expression: ECMA, Basic, Extended, Awk, Grep or Egrep. |
| Mark | choice | Front, Shadow, Both, None | Front | Which layer of the marked characters gets the mark: the Front of the text, its Shadow, Both, or None. |
| Size | number | 0.1 … 100 | 5 | Kept for scene compatibility; has no effect. |
| Position | number | -100 … 100 | -5 | Kept for scene compatibility; has no effect. |
| Depth | number | -100 … 100 | 0.2 | The depth. |
| Foreground Color | color |  | #FF9900 | Kept for scene compatibility; has no effect. |
| Background Color | color |  | #FF9900 | Kept for scene compatibility; has no effect. |

#### TFX Alpha {#plugin-tfxalpha}

Class `TFxAlpha` · category TextFx · Legacy and Modern.

Text effect: fades the characters in or out one after the other as Progress runs.

*In OBC:* Approximation: the Random and sorted orders are OBC's own.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Progress % | number | 0 … 10000000 | 0 | How far the effect has run (animate it from 0 to 100). |
| Progress Type | choice | Absolute, Relative | Absolute | Absolute: Progress runs over the effect range; Relative: over the whole text or set of children. |
| Direction | choice | Start, End, Random, Static, Wave, Center, 2 Center | Start | The direction or order in which the effect runs. |
| Interpolate | choice | Linear, Soft | Soft | Linear or soft (eased) transition per element. |
| Effect Range | number | 0 … 10000000 | 1 | How many elements change at the same time. |
| Wave Center Size % | number | 0 … 100 | 25 | The width of the wave centre (Wave direction). |
| Random Seed | integer | 1 … 10000 | 1 | Start value of the random order; another seed gives another order. |
| Ignore Space | on/off |  | on | Spaces do not take part in the effect. |
| Ignore Newline | on/off |  | on | Line breaks do not take part in the effect. |
| Text Order | choice | As Is, Horizontal, Vertical | As Is | The order of the characters: as typed, by horizontal or by vertical position. |
| Text Direction | choice | Left To Right, Right To Left | Left To Right | Left to right or right to left (or top to bottom and back). |
| Text Direction | choice | Up To Down, Down To Up | Up To Down | Left to right or right to left (or top to bottom and back). |
| Effect What | choice | FG, BG, Both | Both | The text itself (FG), its background (BG) or both. |
| Alpha Begin % | number | 0 … 100 | 0 | The alpha before the effect. |
| Alpha End % | number | 0 … 100 | 100 | The alpha after the effect. |

#### TFX Arrange {#plugin-tfxarrange}

Class `TFxArrange` · category TextFx · Legacy and Modern.

Text effect: places the characters on a circle or a wave.

*In OBC:* Approximation: some wave and scale settings are modelled from the documentation.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Offset % | number | -1000000000 … 1000000000 | 0 | Turns the characters further around the circle, in percent of a full turn. |
| Scale % | number | -1000000000 … 1000000000 | 100 | Kept for scene compatibility; has no effect. |
| Shape | choice | Circle, Wave | Circle | The shape the elements are placed on. |
| Diameter | number | 0.1 … 1000000000 | 500 | The diameter. |
| Length | number | 1 … 1000000000 | 300 | The length. |
| Width | number | 1 … 1000000000 | 100 | The width. |
| Height | number | -1000000000 … 1000000000 | 100 | The height. |
| Shift % | number | -1000000000 … 1000000000 | 0 | Moves the wave along the text, in percent of the wave length. |
| Damping | number | -1000000000 … 1000000000 | 0 | How fast the wave height dies away along the text (0: the same height everywhere). |
| Positioning | choice | Relative, Absolute | Relative | How the elements are placed along the shape. |
| Direction | choice | Clockwise, Counterclockwise | Clockwise | The direction or order in which the effect runs. |
| Rotation | number | -1000000000 … 1000000000 | 0 | A rotation, in degrees. |
| Align | on/off |  | on | How the elements are aligned to the shape. |
| Justify | on/off |  | off | Kept for scene compatibility; has no effect. |

#### TFX Color {#plugin-tfxcolor}

Class `TFxColor` · category TextFx · Legacy and Modern.

Text effect: changes the colour of the characters one after the other.

*In OBC:* Approximation: the Random and sorted orders are OBC's own.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Progress % | number | 0 … 10000000 | 0 | How far the effect has run (animate it from 0 to 100). |
| Progress Type | choice | Absolute, Relative | Absolute | Absolute: Progress runs over the effect range; Relative: over the whole text or set of children. |
| Direction | choice | Start, End, Random, Static, Wave, Center, 2 Center | Start | The direction or order in which the effect runs. |
| Interpolate | choice | Linear, Soft | Soft | Linear or soft (eased) transition per element. |
| Effect Range | number | 0 … 10000000 | 1 | How many elements change at the same time. |
| Wave Center Size % | number | 0 … 100 | 25 | The width of the wave centre (Wave direction). |
| Random Seed | integer | 1 … 10000 | 1 | Start value of the random order; another seed gives another order. |
| Ignore Space | on/off |  | on | Spaces do not take part in the effect. |
| Ignore Newline | on/off |  | on | Line breaks do not take part in the effect. |
| Text Order | choice | As Is, Horizontal, Vertical | As Is | The order of the characters: as typed, by horizontal or by vertical position. |
| Text Direction | choice | Left To Right, Right To Left | Left To Right | Left to right or right to left (or top to bottom and back). |
| Text Direction | choice | Up To Down, Down To Up | Up To Down | Left to right or right to left (or top to bottom and back). |
| Color Begin | color |  | #FFFFFF | The colour (and alpha) of the characters before the effect. |
| Color End | color |  | #FFFFFF | The colour (and alpha) of the characters after the effect. |

#### TFX Emote {#plugin-tfxemoticons}

Class `TFxEmoticons` · category TextFx · Legacy and Modern.

Text effect: draws containers in place of tokens in the text (emoticons).

*In OBC:* Approximation: the containers are not drawn at the tokens.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Autoscale | on/off |  | off | Scale the space a token takes to the height of the text's capital letters. |
| UTF-8 Encoding | on/off |  | off | Also match tokens that contain non-ASCII characters. |
| Update Emoticons | button |  |  | Kept for scene compatibility; has no effect. |
| Container  1 … Container  9 | container |  |  | One for each of 9 entries. |
| Token  1 … Token  9 | text |  |  | One for each of 9 entries. |
| PreCache  1 … PreCache  9 | integer | 0 … 1000 | 0 | One for each of 9 entries. |
| Container 10 … Container 20 | container |  |  | One for each of 11 entries. |
| Token 10 … Token 20 | text |  |  | One for each of 11 entries. |
| PreCache 10 … PreCache 20 | integer | 0 … 1000 | 0 | One for each of 11 entries. |

#### TFX Explode {#plugin-tfxexplode}

Class `TFxExplode` · category TextFx · Legacy and Modern.

Text effect: the characters fly apart.

*In OBC:* Approximation: the directions are OBC's own.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Progress % | number | 0 … 10000000 | 0 | How far the effect has run (animate it from 0 to 100). |
| Progress Type | choice | Absolute, Relative | Absolute | Absolute: Progress runs over the effect range; Relative: over the whole text or set of children. |
| Direction | choice | Start, End, Random, Static, Wave, Center, 2 Center | Start | The direction or order in which the effect runs. |
| Interpolate | choice | Linear, Soft | Soft | Linear or soft (eased) transition per element. |
| Effect Range | number | 0 … 10000000 | 1 | How many elements change at the same time. |
| Wave Center Size % | number | 0 … 100 | 25 | The width of the wave centre (Wave direction). |
| Random Seed | integer | 1 … 10000 | 1 | Start value of the random order; another seed gives another order. |
| Ignore Space | on/off |  | on | Spaces do not take part in the effect. |
| Ignore Newline | on/off |  | on | Line breaks do not take part in the effect. |
| Text Order | choice | As Is, Horizontal, Vertical | As Is | The order of the characters: as typed, by horizontal or by vertical position. |
| Text Direction | choice | Left To Right, Right To Left | Left To Right | Left to right or right to left (or top to bottom and back). |
| Text Direction | choice | Up To Down, Down To Up | Up To Down | Left to right or right to left (or top to bottom and back). |
| Duration | number | 0 … 1e06 | 100 | How far the characters fly by the end of the effect (the flight time). |
| Opening Angle | number | 0 … 360 | 180 | How wide the cone of flight directions is, in degrees (360: all directions). |
| Angle Rotate X | number | -1e06 … 1e06 | 0 | Tilts the cone of flight directions around the x axis, in degrees. |
| Angle Rotate Y | number | -1e06 … 1e06 | 0 | Turns the cone of flight directions around the y axis, in degrees. |
| Force | number | 0 … 1e06 | 25 | How fast the characters fly away. |
| Force Spread % | number | 0 … 100 | 100 | How much the speed differs from character to character, in percent. |
| Use Axis | choice | X, Y, Z, XY, XZ, YZ, XYZ | XYZ | The axes the effect uses. |
| Gravity | number | -1e06 … 1e06 | 0 | Pulls the flying characters down (negative values pull them up). |
| Use Rotation | on/off |  | on | Turn the elements as they move. |
| Rotation Force | number | 0 … 1e06 | 10 | How much the characters spin as they fly. |
| Show Force | on/off |  | off | Kept for scene compatibility; has no effect. |
| Explosion Random Seed | integer | 1 … 10000 | 1 | The seed of the random directions; another number gives another explosion. |

#### TFX Jitter Alpha {#plugin-tfxjitteralpha}

Class `TFxJitterAlpha` · category TextFx · Legacy and Modern.

Text effect: random alpha per character.

*In OBC:* Approximation: OBC's own random generator.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Progress % | number | 0 … 10000000 | 0 | How far the effect has run (animate it from 0 to 100). |
| Progress Type | choice | Absolute, Relative | Absolute | Absolute: Progress runs over the effect range; Relative: over the whole text or set of children. |
| Direction | choice | Start, End, Random, Static, Wave, Center, 2 Center | Start | The direction or order in which the effect runs. |
| Interpolate | choice | Linear, Soft | Soft | Linear or soft (eased) transition per element. |
| Effect Range | number | 0 … 10000000 | 1 | How many elements change at the same time. |
| Wave Center Size % | number | 0 … 100 | 25 | The width of the wave centre (Wave direction). |
| Random Seed | integer | 1 … 10000 | 1 | Start value of the random order; another seed gives another order. |
| Ignore Space | on/off |  | on | Spaces do not take part in the effect. |
| Ignore Newline | on/off |  | on | Line breaks do not take part in the effect. |
| Text Order | choice | As Is, Horizontal, Vertical | As Is | The order of the characters: as typed, by horizontal or by vertical position. |
| Text Direction | choice | Left To Right, Right To Left | Left To Right | Left to right or right to left (or top to bottom and back). |
| Text Direction | choice | Up To Down, Down To Up | Up To Down | Left to right or right to left (or top to bottom and back). |
| Effect What | choice | FG, BG, Both | FG | The text itself (FG), its background (BG) or both. |
| Alpha Min % | number | 0 … 100 | 0 | The lowest alpha a character can get, in percent. |
| Alpha Max % | number | 0 … 100 | 100 | The highest alpha a character can get, in percent; also the alpha before the effect. |
| Randomness | number | 0 … 100 | 10 | How much the values vary. |

#### TFX Jitter Position {#plugin-tfxjitterpos}

Class `TFxJitterPos` · category TextFx · Legacy and Modern.

Text effect: random offset per character.

*In OBC:* Approximation: OBC's own random generator.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Progress % | number | 0 … 10000000 | 0 | How far the effect has run (animate it from 0 to 100). |
| Progress Type | choice | Absolute, Relative | Absolute | Absolute: Progress runs over the effect range; Relative: over the whole text or set of children. |
| Direction | choice | Start, End, Random, Static, Wave, Center, 2 Center | Start | The direction or order in which the effect runs. |
| Interpolate | choice | Linear, Soft | Soft | Linear or soft (eased) transition per element. |
| Effect Range | number | 0 … 10000000 | 1 | How many elements change at the same time. |
| Wave Center Size % | number | 0 … 100 | 25 | The width of the wave centre (Wave direction). |
| Random Seed | integer | 1 … 10000 | 1 | Start value of the random order; another seed gives another order. |
| Ignore Space | on/off |  | on | Spaces do not take part in the effect. |
| Ignore Newline | on/off |  | on | Line breaks do not take part in the effect. |
| Text Order | choice | As Is, Horizontal, Vertical | As Is | The order of the characters: as typed, by horizontal or by vertical position. |
| Text Direction | choice | Left To Right, Right To Left | Left To Right | Left to right or right to left (or top to bottom and back). |
| Text Direction | choice | Up To Down, Down To Up | Up To Down | Left to right or right to left (or top to bottom and back). |
| Use Axis | choice | X, Y, Z, XY, XZ, YZ, XYZ | XY | The axes the effect uses. |
| Lock Axis | on/off |  | on | Use the same value on every axis. |
| Range | number | 0 … 1e06 | 10 | How far the characters can move on every axis (Lock Axis on). |
| Randomness | number | 0 … 999.9 | 2 | How much the values vary. |
| Range X | number | 0 … 1e06 | 10 | How far the characters can move on x (Lock Axis off). |
| Randomness X | number | 0 … 999.9 | 2 | How much the values vary on X. |
| Range Y | number | 0 … 1e06 | 10 | How far the characters can move on y (Lock Axis off). |
| Randomness Y | number | 0 … 999.9 | 2 | How much the values vary on Y. |
| Range Z | number | 0 … 1e06 | 0 | How far the characters can move on z (Lock Axis off). |
| Randomness Z | number | 0 … 999.9 | 2 | How much the values vary on Z. |

#### TFX Jitter Scale {#plugin-tfxjitterscale}

Class `TFxJitterScale` · category TextFx · Legacy and Modern.

Text effect: random scale per character.

*In OBC:* Approximation: OBC's own random generator.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Progress % | number | 0 … 10000000 | 0 | How far the effect has run (animate it from 0 to 100). |
| Progress Type | choice | Absolute, Relative | Absolute | Absolute: Progress runs over the effect range; Relative: over the whole text or set of children. |
| Direction | choice | Start, End, Random, Static, Wave, Center, 2 Center | Start | The direction or order in which the effect runs. |
| Interpolate | choice | Linear, Soft | Soft | Linear or soft (eased) transition per element. |
| Effect Range | number | 0 … 10000000 | 1 | How many elements change at the same time. |
| Wave Center Size % | number | 0 … 100 | 25 | The width of the wave centre (Wave direction). |
| Random Seed | integer | 1 … 10000 | 1 | Start value of the random order; another seed gives another order. |
| Ignore Space | on/off |  | on | Spaces do not take part in the effect. |
| Ignore Newline | on/off |  | on | Line breaks do not take part in the effect. |
| Text Order | choice | As Is, Horizontal, Vertical | As Is | The order of the characters: as typed, by horizontal or by vertical position. |
| Text Direction | choice | Left To Right, Right To Left | Left To Right | Left to right or right to left (or top to bottom and back). |
| Text Direction | choice | Up To Down, Down To Up | Up To Down | Left to right or right to left (or top to bottom and back). |
| Anchor Horizontal | choice | Left, Center, Right | Center | The horizontal point each element turns or scales about. |
| Anchor Vertical | choice | Top, Center, Base, Bottom | Base | The vertical point each element turns or scales about. |
| Use Axis | choice | X, Y, Z, XY, XZ, YZ, XYZ | XY | The axes the effect uses. |
| Lock Axis | on/off |  | on | Use the same value on every axis. |
| Min | number | 0 … 1e06 | 0.5 | The smallest scale a character can get on every axis (Lock Axis on). |
| Max | number | 0 … 1e06 | 1.5 | The largest scale a character can get on every axis (Lock Axis on). |
| Randomness | number | 0 … 999.9 | 0.2 | How much the values vary. |
| Min X | number | 0 … 1e06 | 0.5 | The smallest x scale a character can get (Lock Axis off). |
| Max X | number | 0 … 1e06 | 1.5 | The largest x scale a character can get (Lock Axis off). |
| Randomness X | number | 0 … 999.9 | 0.2 | How much the values vary on X. |
| Min Y | number | 0 … 1e06 | 0.5 | The smallest y scale a character can get (Lock Axis off). |
| Max Y | number | 0 … 1e06 | 1.5 | The largest y scale a character can get (Lock Axis off). |
| Randomness Y | number | 0 … 999.9 | 0.2 | How much the values vary on Y. |
| Min Z | number | 0 … 1e06 | 0.5 | The smallest z scale a character can get (Lock Axis off). |
| Max Z | number | 0 … 1e06 | 1.5 | The largest z scale a character can get (Lock Axis off). |
| Randomness Z | number | 0 … 999.9 | 0.1 | How much the values vary on Z. |

#### TFX Rotate {#plugin-tfxrotate}

Class `TFxRotate` · category TextFx · Legacy and Modern.

Text effect: turns the characters one after the other.

*In OBC:* Approximation: the Random and sorted orders are OBC's own.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Progress % | number | 0 … 10000000 | 0 | How far the effect has run (animate it from 0 to 100). |
| Progress Type | choice | Absolute, Relative | Absolute | Absolute: Progress runs over the effect range; Relative: over the whole text or set of children. |
| Direction | choice | Start, End, Random, Static, Wave, Center, 2 Center | Start | The direction or order in which the effect runs. |
| Interpolate | choice | Linear, Soft | Soft | Linear or soft (eased) transition per element. |
| Effect Range | number | 0 … 10000000 | 1 | How many elements change at the same time. |
| Wave Center Size % | number | 0 … 100 | 25 | The width of the wave centre (Wave direction). |
| Random Seed | integer | 1 … 10000 | 1 | Start value of the random order; another seed gives another order. |
| Ignore Space | on/off |  | on | Spaces do not take part in the effect. |
| Ignore Newline | on/off |  | on | Line breaks do not take part in the effect. |
| Text Order | choice | As Is, Horizontal, Vertical | As Is | The order of the characters: as typed, by horizontal or by vertical position. |
| Text Direction | choice | Left To Right, Right To Left | Left To Right | Left to right or right to left (or top to bottom and back). |
| Text Direction | choice | Up To Down, Down To Up | Up To Down | Left to right or right to left (or top to bottom and back). |
| Anchor Horizontal | choice | Left, Center, Right | Center | The horizontal point each element turns or scales about. |
| Anchor Vertical | choice | Top, Center, Base, Bottom | Center | The vertical point each element turns or scales about. |
| Use Axis | choice | X, Y, Z | Y | The axes the effect uses. |
| Begin | number | -1e06 … 1e06 | -90 | The value before the effect. |
| End | number | -1e06 … 1e06 | 0 | The value after the effect. |

#### TFX Scale {#plugin-tfxscale}

Class `TFxScale` · category TextFx · Legacy and Modern.

Text effect: scales the characters one after the other.

*In OBC:* Approximation: the Random and sorted orders are OBC's own.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Progress % | number | 0 … 10000000 | 0 | How far the effect has run (animate it from 0 to 100). |
| Progress Type | choice | Absolute, Relative | Absolute | Absolute: Progress runs over the effect range; Relative: over the whole text or set of children. |
| Direction | choice | Start, End, Random, Static, Wave, Center, 2 Center | Start | The direction or order in which the effect runs. |
| Interpolate | choice | Linear, Soft | Soft | Linear or soft (eased) transition per element. |
| Effect Range | number | 0 … 10000000 | 1 | How many elements change at the same time. |
| Wave Center Size % | number | 0 … 100 | 25 | The width of the wave centre (Wave direction). |
| Random Seed | integer | 1 … 10000 | 1 | Start value of the random order; another seed gives another order. |
| Ignore Space | on/off |  | on | Spaces do not take part in the effect. |
| Ignore Newline | on/off |  | on | Line breaks do not take part in the effect. |
| Text Order | choice | As Is, Horizontal, Vertical | As Is | The order of the characters: as typed, by horizontal or by vertical position. |
| Text Direction | choice | Left To Right, Right To Left | Left To Right | Left to right or right to left (or top to bottom and back). |
| Text Direction | choice | Up To Down, Down To Up | Up To Down | Left to right or right to left (or top to bottom and back). |
| Anchor Horizontal | choice | Left, Center, Right | Center | The horizontal point each element turns or scales about. |
| Anchor Vertical | choice | Top, Center, Base, Bottom | Base | The vertical point each element turns or scales about. |
| Use Axis | choice | X, Y, Z, XY, XZ, YZ, XYZ | Y | The axes the effect uses. |
| Lock Axis | on/off |  | on | Use the same value on every axis. |
| Begin | number | 0 … 1e06 | 0 | The scale before the effect. |
| End | number | 0 … 1e06 | 1 | The scale after the effect. |
| Begin X | number | 0 … 1e06 | 0 | The x scale before the effect. |
| End X | number | 0 … 1e06 | 1 | The x scale after the effect. |
| Begin Y | number | 0 … 1e06 | 0 | The y scale before the effect. |
| End Y | number | 0 … 1e06 | 1 | The y scale after the effect. |
| Begin Z | number | 0 … 1e06 | 0 | The z scale before the effect. |
| End Z | number | 0 … 1e06 | 1 | The z scale after the effect. |

#### TFX Size {#plugin-tfxsize}

Class `TFxSize` · category TextFx · Legacy.

Text effect: changes the size of the characters one after the other.

*In OBC:* Approximation: the Random and sorted orders are OBC's own.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Progress % | number | 0 … 10000000 | 0 | How far the effect has run (animate it from 0 to 100). |
| Progress Type | choice | Absolute, Relative | Absolute | Absolute: Progress runs over the effect range; Relative: over the whole text or set of children. |
| Direction | choice | Start, End, Random, Static, Wave, Center, 2 Center | Start | The direction or order in which the effect runs. |
| Interpolate | choice | Linear, Soft | Soft | Linear or soft (eased) transition per element. |
| Effect Range | number | 0 … 10000000 | 1 | How many elements change at the same time. |
| Wave Center Size % | number | 0 … 100 | 25 | The width of the wave centre (Wave direction). |
| Random Seed | integer | 1 … 10000 | 1 | Start value of the random order; another seed gives another order. |
| Ignore Space | on/off |  | on | Spaces do not take part in the effect. |
| Ignore Newline | on/off |  | on | Line breaks do not take part in the effect. |
| Text Order | choice | As Is, Horizontal, Vertical | As Is | The order of the characters: as typed, by horizontal or by vertical position. |
| Text Direction | choice | Left To Right, Right To Left | Left To Right | Left to right or right to left (or top to bottom and back). |
| Text Direction | choice | Up To Down, Down To Up | Up To Down | Left to right or right to left (or top to bottom and back). |
| Begin | number | 0 … 10.9 | 1 | The value before the effect. |
| End | number | 0 … 10.9 | 1.2 | The value after the effect. |

#### TFX Slide {#plugin-tfxslide}

Class `TFxSlide` · category TextFx · Legacy and Modern.

Text effect: moves the characters one after the other.

*In OBC:* Approximation: the Random and sorted orders are OBC's own.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Progress % | number | 0 … 10000000 | 0 | How far the effect has run (animate it from 0 to 100). |
| Progress Type | choice | Absolute, Relative | Absolute | Absolute: Progress runs over the effect range; Relative: over the whole text or set of children. |
| Direction | choice | Start, End, Random, Static, Wave, Center, 2 Center | Start | The direction or order in which the effect runs. |
| Interpolate | choice | Linear, Soft | Soft | Linear or soft (eased) transition per element. |
| Effect Range | number | 0 … 10000000 | 1 | How many elements change at the same time. |
| Wave Center Size % | number | 0 … 100 | 25 | The width of the wave centre (Wave direction). |
| Random Seed | integer | 1 … 10000 | 1 | Start value of the random order; another seed gives another order. |
| Ignore Space | on/off |  | on | Spaces do not take part in the effect. |
| Ignore Newline | on/off |  | on | Line breaks do not take part in the effect. |
| Text Order | choice | As Is, Horizontal, Vertical | As Is | The order of the characters: as typed, by horizontal or by vertical position. |
| Text Direction | choice | Left To Right, Right To Left | Left To Right | Left to right or right to left (or top to bottom and back). |
| Text Direction | choice | Up To Down, Down To Up | Up To Down | Left to right or right to left (or top to bottom and back). |
| X Distance | number | -1e06 … 1e06 | 100 | How far each character moves on x. |
| Y Distance | number | -1e06 … 1e06 | 100 | How far each character moves on y. |
| Z Distance | number | -1e06 … 1e06 | 0 | How far each character moves on z. |
| Show Direction | on/off |  | off | Show the direction of the movement in the Scene Editor. |

#### TFX Vertex Color {#plugin-tfxcolorpervertex}

Class `TFxColorPerVertex` · category TextFx · Legacy.

Text effect: a colour gradient over the text.

*In OBC:* Approximation: the gradient is coloured per character.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Progress % | number | 0 … 10000000 | 0 | How far the effect has run (animate it from 0 to 100). |
| Progress Type | choice | Absolute, Relative | Absolute | Absolute: Progress runs over the effect range; Relative: over the whole text or set of children. |
| Direction | choice | Start, End, Random, Static, Wave, Center, 2 Center | Start | The direction or order in which the effect runs. |
| Interpolate | choice | Linear, Soft | Soft | Linear or soft (eased) transition per element. |
| Effect Range | number | 0 … 10000000 | 1 | How many elements change at the same time. |
| Wave Center Size % | number | 0 … 100 | 25 | The width of the wave centre (Wave direction). |
| Random Seed | integer | 1 … 10000 | 1 | Start value of the random order; another seed gives another order. |
| Ignore Space | on/off |  | on | Spaces do not take part in the effect. |
| Ignore Newline | on/off |  | on | Line breaks do not take part in the effect. |
| Text Order | choice | As Is, Horizontal, Vertical | As Is | The order of the characters: as typed, by horizontal or by vertical position. |
| Text Direction | choice | Left To Right, Right To Left | Left To Right | Left to right or right to left (or top to bottom and back). |
| Text Direction | choice | Up To Down, Down To Up | Up To Down | Left to right or right to left (or top to bottom and back). |
| Color Bbox | choice | Global, Local | Global | What the gradient spans. Global: the whole text; Local: each character on its own. |
| Color Direction | choice | TopL To BottomL, TopR To BottomR, TopL To TopR, BottomL to BottomR, TopL to BottomR, TopR to bottomL, 4 Corners | TopL To BottomL | Between which corner colours the gradient runs, for example from the top left to the bottom left; 4 Corners blends all four. |
| Color Level | number | 0.1 … 1.9 | 1 | Pushes the middle of the gradient towards one end (1: even). |
| Top Left | color |  | #FFFFFF | The colour at the top left corner. |
| Bottom Left | color |  | #FFFFFF | The colour at the bottom left corner. |
| Top Right | color |  | #FFFFFF | The colour at the top right corner. |
| Bottom Right | color |  | #FFFFFF | The colour at the bottom right corner. |
| Color use Alpha | on/off |  | off | Use the alpha of the corner colours too; off keeps the characters opaque. |

#### TFX Vertex Explode {#plugin-tfxvertexexplode}

Class `TFxVertexExplode` · category TextFx · Legacy.

Text effect: the characters break apart.

*In OBC:* Approximation: whole characters move, not pieces of them.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Progress % | number | 0 … 10000000 | 0 | How far the effect has run (animate it from 0 to 100). |
| Progress Type | choice | Absolute, Relative | Absolute | Absolute: Progress runs over the effect range; Relative: over the whole text or set of children. |
| Direction | choice | Start, End, Random, Static, Wave, Center, 2 Center | Start | The direction or order in which the effect runs. |
| Interpolate | choice | Linear, Soft | Soft | Linear or soft (eased) transition per element. |
| Effect Range | number | 0 … 10000000 | 1 | How many elements change at the same time. |
| Wave Center Size % | number | 0 … 100 | 25 | The width of the wave centre (Wave direction). |
| Random Seed | integer | 1 … 10000 | 1 | Start value of the random order; another seed gives another order. |
| Ignore Space | on/off |  | on | Spaces do not take part in the effect. |
| Ignore Newline | on/off |  | on | Line breaks do not take part in the effect. |
| Text Order | choice | As Is, Horizontal, Vertical | As Is | The order of the characters: as typed, by horizontal or by vertical position. |
| Text Direction | choice | Left To Right, Right To Left | Left To Right | Left to right or right to left (or top to bottom and back). |
| Text Direction | choice | Up To Down, Down To Up | Up To Down | Left to right or right to left (or top to bottom and back). |
| X Level | integer | 1 … 10 | 2 | Kept for scene compatibility; has no effect. |
| Y Level | integer | 1 … 10 | 2 | Kept for scene compatibility; has no effect. |
| Explode Angle | number | 0 … 360 | 90 | The direction the characters fly in, in degrees. |
| Explode spread | number | 0 … 360 | 90 | How far the directions of the characters scatter around Explode Angle, in degrees. |
| Explode Distance | number | -999999 … 999999 | 300 | How far the characters fly by the end of the effect. |
| Explode Deapth | number | -999999 … 999999 | 0 | How far the characters move in depth (z) by the end of the effect. |
| Speed Factor | number | 0.95 … 1.05 | 1 | Makes each next character fly a little further (above 1) or less far (below 1) than the one before. |
| Use Rotation | on/off |  | off | Turn the elements as they move. |
| Rotation | number | 0 … 360 | 0 | A rotation, in degrees. |

#### TFX Write {#plugin-tfxwrite}

Class `TFxWrite` · category TextFx · Legacy and Modern.

Text effect: types the text in, character by character, optionally with random symbols first.

*In OBC:* Approximation: the random symbols are OBC's own.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Progress % | number | 0 … 10000000 | 0 | How far the effect has run (animate it from 0 to 100). |
| Progress Type | choice | Absolute, Relative | Absolute | Absolute: Progress runs over the effect range; Relative: over the whole text or set of children. |
| Direction | choice | Start, End, Random, Static, Wave, Center, 2 Center | Start | The direction or order in which the effect runs. |
| Interpolate | choice | Linear, Soft | Soft | Linear or soft (eased) transition per element. |
| Effect Range | number | 0 … 10000000 | 1 | How many elements change at the same time. |
| Wave Center Size % | number | 0 … 100 | 25 | The width of the wave centre (Wave direction). |
| Random Seed | integer | 1 … 10000 | 1 | Start value of the random order; another seed gives another order. |
| Ignore Space | on/off |  | on | Spaces do not take part in the effect. |
| Ignore Newline | on/off |  | on | Line breaks do not take part in the effect. |
| Text Order | choice | As Is, Horizontal, Vertical | As Is | The order of the characters: as typed, by horizontal or by vertical position. |
| Text Direction | choice | Left To Right, Right To Left | Left To Right | Left to right or right to left (or top to bottom and back). |
| Text Direction | choice | Up To Down, Down To Up | Up To Down | Left to right or right to left (or top to bottom and back). |
| (text box) | text (several lines) |  |  | The text that is typed in. |
| Fill with Space | on/off |  | off | Show spaces in place of the characters that are not written yet, so the text keeps its length. |
| Effect | choice | Pop, Count, Random, Cursor | Pop | What appears at the character being written. Pop: nothing; Count: symbols counting up to the character; Random: random symbols of Selection; Cursor: the Cursor text. |
| Effect Speed % | number | 0 … 100 | 90 | Kept for scene compatibility; has no effect. |
| Selection | choice | 0-9, a-z, A-Z, a-z A-Z, 0-9 a-z A-Z | 0-9 | Which values the settings below apply to. |
| Cursor | text |  |  | The text shown at the character being written (Effect Cursor). |

#### TFX++ {#plugin-tfxplusplus}

Class `TFXPlusPlus` · category TextFx · Legacy and Modern.

Text effect: moves, scales and turns the characters along curves as Progress runs.

*In OBC:* Approximation: the curves are close to the original's, not identical.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Progress % | number | 0 … 10000000 | 0 | How far the effect has run (animate it from 0 to 100). |
| Progress Type | choice | Absolute, Relative | Absolute | Absolute: Progress runs over the effect range; Relative: over the whole text or set of children. |
| Direction | choice | Start, End, Random, Static, Wave, Center, 2 Center | Start | The direction or order in which the effect runs. |
| Interpolate | choice | Linear, Soft | Soft | Linear or soft (eased) transition per element. |
| Effect Range | number | 0 … 10000000 | 1 | How many elements change at the same time. |
| Wave Center Size % | number | 0 … 100 | 25 | The width of the wave centre (Wave direction). |
| Random Seed | integer | 1 … 10000 | 1 | Start value of the random order; another seed gives another order. |
| Ignore Space | on/off |  | on | Spaces do not take part in the effect. |
| Ignore Newline | on/off |  | on | Line breaks do not take part in the effect. |
| Text Order | choice | As Is, Horizontal, Vertical | As Is | The order of the characters: as typed, by horizontal or by vertical position. |
| Text Direction | choice | Left To Right, Right To Left | Left To Right | Left to right or right to left (or top to bottom and back). |
| Text Direction | choice | Up To Down, Down To Up | Up To Down | Left to right or right to left (or top to bottom and back). |
| Path Position | number | -1e06 … 1e06 | 0 | Where on the path, in percent. |
| Scheme Type | choice | In -\> In, In -\> Out, Out -\> In, Out -\> Out | In -\> Out | Kept for scene compatibility; has no effect. |
| Position Wrap | choice | Interpolate, Clamp, Repeat, TextFx | Clamp | Beyond the ends: interpolate, stop at the end or repeat. |
| Scale x curve | text |  | "0.0 0.5 1.0 0.5" | The curve of the x scale over the effect. |
| Scale y curve | text |  | "0.0 0.5 1.0 0.5" | The curve of the y scale over the effect. |
| Scale Z curve | text |  | "0.0 0.5 1.0 0.5" | The curve of the Z scale over the effect. |
| Scale x curve | text |  | "0.0 0.5 1.0 0.5" | The curve of the x scale over the effect. |
| Scale y curve | text |  | "0.0 0.5 1.0 0.5" | The curve of the y scale over the effect. |
| Scale Z curve | text |  | "0.0 0.5 1.0 0.5" | The curve of the Z scale over the effect. |
| Alpha curve | text |  | "0.0 1.0 1.0 1.0" | The curve of the alpha over the effect, as pairs of position (0 to 1) and alpha (0 to 1). |
| Rotate X | number | -360 … 360 | 0 | Kept for scene compatibility; has no effect. |
| Rotate Y | number | -360 … 360 | 0 | Kept for scene compatibility; has no effect. |
| Rotate Z | number | -360 … 360 | 0 | Kept for scene compatibility; has no effect. |
| Position Offset | number | -1e06 … 1e06 | 0 | Kept for scene compatibility; has no effect. |
| Auto Align | integer | 0 … 2 | 0 | Kept for scene compatibility; has no effect. |
| Max X Scale | number | 1 … 1000 | 2 | The x scale a character gets where the x scale curve is 1 (at 0.5 it keeps its size). |
| Max Y Scale | number | 1 … 1000 | 2 | The y scale a character gets where the y scale curve is 1 (at 0.5 it keeps its size). |
| Max Z Scale | number | 1 … 1000 | 2 | The z scale a character gets where the z scale curve is 1 (at 0.5 it keeps its size). |
| Max X Rotation | number | 0 … 3600 | 90 | The rotation about x, in degrees, a character gets where its curve is 1 (0.5: no turn, 0: the opposite turn). |
| Max Y Rotation | number | 0 … 3600 | 90 | The rotation about y, in degrees, a character gets where its curve is 1 (0.5: no turn, 0: the opposite turn). |
| Max Z Rotation | number | 0 … 3600 | 90 | The rotation about z, in degrees, a character gets where its curve is 1 (0.5: no turn, 0: the opposite turn). |
| Color | text |  | "0.0 1.0 1.0 1.0 1.0 1.0 1.0 1.0" | The colour. |
| EnablePosition | choice | Off, Spline, Global | Spline | Kept for scene compatibility; has no effect. |
| EnableScale | choice | Off, Spline, Global | Spline | Off: the characters keep their size; Spline and Global: they are scaled by the scale curves. |
| EnableRotation | choice | Off, Spline, Global | Spline | Off: the characters keep their rotation; Spline and Global: they are turned by the rotation curves. |
| EnableColor | choice | Off, Spline, Global | Spline | Kept for scene compatibility; has no effect. |
| EnableAlpha | choice | Off, Spline, Global | Spline | Off: the characters stay opaque; Spline and Global: they take the alpha curve. |
| Return Value | text |  |  | Kept for scene compatibility; has no effect. |
| scale\_x\_spline | button |  |  | Kept for scene compatibility; has no effect. |
| scale\_y\_spline | button |  |  | Kept for scene compatibility; has no effect. |
| scale\_z\_spline | button |  |  | Kept for scene compatibility; has no effect. |
| rotation\_x\_spline | button |  |  | Kept for scene compatibility; has no effect. |
| rotation\_y\_spline | button |  |  | Kept for scene compatibility; has no effect. |
| rotation\_z\_spline | button |  |  | Kept for scene compatibility; has no effect. |
| alpha\_spline | button |  |  | Kept for scene compatibility; has no effect. |
| reset\_rotation\_x | button |  |  | Kept for scene compatibility; has no effect. |
| reset\_rotation\_x | button |  |  | Kept for scene compatibility; has no effect. |
| reset\_rotation\_x | button |  |  | Kept for scene compatibility; has no effect. |
| reset\_scale\_x | button |  |  | Kept for scene compatibility; has no effect. |
| reset\_scale\_x | button |  |  | Kept for scene compatibility; has no effect. |
| reset\_scale\_x | button |  |  | Kept for scene compatibility; has no effect. |
| reset\_alpha | button |  |  | Kept for scene compatibility; has no effect. |

### Texture {#plugins-container-texture}

#### Browser {#plugin-browser}

Class `Browser` · category Texture · Legacy and Modern.

Shows a web page as the container's texture.

*In OBC:* Stored only: OBC has no web engine; no page is loaded.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| URL | text |  |  | The address of the web page to show. |
| Texture Width | integer | 256 … 8192 | 1024 | The width of the page texture, in pixels. |
| Texture Height | integer | 256 … 8192 | 1024 | The height of the page texture, in pixels. |
| Allow Popups | on/off |  | off | Let the page open pop-up windows. |
| Disable Javascript | on/off |  | off | Turn off scripts on the page. |
| Generate Mipmaps | on/off |  | on | Build mipmaps for the page texture, for smoother results when it is shown small. |
| Alpha | on/off |  | off | The transparency (100: opaque). |
| Snapshot Filename | text |  | "vizgh:///Browser/snap.png" | Where the snapshot of the page is saved. |
| Snapshot | button |  |  | Saves a picture of the page to the Snapshot Filename. |
| Navigate Back | button |  |  | Goes back to the previous page. |
| Navigate Forward | button |  |  | Goes forward to the next page. |
| Reload Page | button |  |  | Loads the page again. |
| Zoom In | button |  |  | Zooms into the page. |
| Zoom Out | button |  |  | Zooms out of the page. |
| Zoom Reset | button |  |  | Sets the page zoom back to normal. |
| Zoom | number | -100 … 100 | 0 | The zoom level of the page. |
| ScrollBy X | integer | -1000000 … 100000 | 0 | How far ScrollBy scrolls the page sideways, in pixels. |
| ScrollBy Y | integer | -1000000 … 100000 | 0 | How far ScrollBy scrolls the page up or down, in pixels. |
| ScrollBy | button |  |  | Scrolls the page by ScrollBy X and ScrollBy Y. |
| (text box) | text (several lines) |  | "document.write("\<p\>" + Date() + "\</p\>");" | The script that Execute runs in the page. |
| Execute | button |  |  | Runs the plugin's action now. |
| (text box) | text (several lines) |  | "VizCallback" | The name of the script function the page calls to send values back to the scene. |
| Disable Native Mouse Events | on/off |  | off | Ignore mouse input on the output window; only the buttons below act on the page. |
| Disable Touch Events | on/off |  | off | Ignore touch input. |
| Mouse Position X | number | 0 … 1 | 0.5 | The horizontal position of the mouse actions below, from 0 (left) to 1 (right). |
| Mouse Position Y | number | 0 … 1 | 0.5 | The vertical position of the mouse actions below, from 0 (top) to 1 (bottom). |
| Left Click | button |  |  | Clicks the left button at the mouse position. |
| Left Mouse Down | button |  |  | Presses the left button at the mouse position. |
| Left Mouse Release | button |  |  | Releases the left button at the mouse position. |
| Right Mouse Down | button |  |  | Presses the right button at the mouse position. |
| Right Mouse Release | button |  |  | Releases the right button at the mouse position. |
| Mouse Move | button |  |  | Moves the mouse to the mouse position. |
| Wheel Up | button |  |  | Scrolls the mouse wheel up. |
| Wheel Down | button |  |  | Scrolls the mouse wheel down. |
| Wheel Left | button |  |  | Scrolls the mouse wheel to the left. |
| Wheel Right | button |  |  | Scrolls the mouse wheel to the right. |
| Proxy User | text |  |  | The user name for the proxy server. |
| Proxy Password | text |  |  | The password for the proxy server. |
| Read Events From Shared Memory | on/off |  | off | Take input events for the page from shared memory. |
| Input Events Shared Memory Variable | text |  | "WB\_EVENTS" | The shared memory key the input events are read from. |
| Enable Multitouch Events | on/off |  | off | Pass several touch points to the page at once. |

#### Image Clip {#plugin-imageclip}

Class `imageClip` · category Texture · Legacy.

Plays an image sequence as the container's texture.

*In OBC:* Stored only: OBC has no image-sequence loader; nothing is loaded or played.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Image | file |  |  | The image. |
| Play Mode | choice | Once, Loop, Swing, Animation, Anim-Dissolve | Animation | How the sequence plays. Once: to the end and stops; Loop: over and over; Swing: forwards and backwards; Animation: the image follows Animation Position; Anim-Dissolve: the same, dissolving between images. |
| Animation Position | integer | 0 … 10000 | 0 | The image shown in the Animation play modes, as an image number. |
| Position | number | 0 … 10000 | 0 | The position in the sequence, as a number that can be animated. |
| Reverse | on/off |  | off | Run backwards. |
| Play speed | number | 1 … 10000 | 100 | The play speed, in percent of normal. |
| Time Mode | on/off |  | off | Pick the image by date and time, between Start Time and End Time, instead of by frame. |
|   ↳ Start Time yyyy\_mm\_dd\_hh:mm | text |  |  | The date and time of the first image (Time Mode). |
|   ↳ End Time yyyy\_mm\_dd\_hh:mm | text |  |  | The date and time of the last image (Time Mode). |
|   ↳ Change Timing | choice | On Median, On Time | On Median | When the next image appears in Time Mode. On Median: halfway between two image times; On Time: at the image's own time. |
| Stand Alone Image | on/off |  | on | Treat the file as one image, not as part of a sequence. |
| First Image | integer | 0 … 10000 | 0 | The number of the first image loaded. |
| Nof Images | integer | 0 … 10000 | 0 | How many images are loaded (0: all). |
| Geo Ref | on/off |  | off | Place the images by their geographic reference. |
|   ↳ Remote Geo Ref Image | image |  |  | The image that gives the geographic reference. |
| Crop | on/off |  | off | Cut the images down to Left, Right, Bottom and Top. |
| Left (%) | number | 0 … 100 | 0 | The left edge of the part kept, in percent of the image width. |
| Right(%) | number | 0 … 100 | 100 | The right edge of the part kept, in percent of the image width. |
| Bottom (%) | number | 0 … 100 | 0 | The bottom edge of the part kept, in percent of the image height. |
| Top (%) | number | 0 … 100 | 100 | The top edge of the part kept, in percent of the image height. |
| Scale By | on/off |  | off | Scale the images by Scale (%) when they are loaded. |
| Scale (%) | number | 1 … 1000 | 100 | How much the images are scaled when loaded, in percent. |
| Keep Under | choice | No, 64, 128, 256, 512, 1024 | No | Scale the images down so they are no larger than this many pixels (No: keep their size). |
| Base Path | text |  |  | The folder the image sequence is loaded from. |
| Format | choice | Image, Alpha, luminance, l-Alpha, Rgb, Rgba, Key On Black | Image | How the value is read (one number, a vector, …). |
| Weather | on/off |  | off | Take the images from an external weather source. |
| Blend Images | on/off |  | off | Dissolve from one image to the next. |
| Dissolve Speed | choice | Slow, Fast, Faster, Fastest | Slow | How fast one image dissolves into the next. |
| Control Texture Map | on/off |  | off | Let the plugin set the texture mapping of the container. |
| Memory Type | choice | Continuous, Array, Thread | Thread | How the images are held in memory. Continuous: one block; Array: one piece per image; Thread: loaded by a background thread. |
| Thread Frames | integer | 0 … 10 | 1 | How many images the background thread loads ahead (Memory Type Thread). |
| Debug | on/off |  | off | Write messages about the loading to the log. |
| VLN Command | text |  |  | A command sent to the external image source. |
| Mapping | choice | Vertex, Linear, Reflect | Vertex | How the texture is put on the geometry. Vertex: by the geometry's own texture coordinates; Linear: projected flat; Reflect: as a reflection. |
| Play | button |  |  | Starts playing. |
| Stop | button |  |  | Stops. |
| Reinitialize | button |  |  | Loads again. |

#### ImageProp {#plugin-imageproportions}

Class `ImageProportions` · category Texture · Legacy.

Maps the texture so that the image keeps its proportions on the geometry.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Border Color | color |  | #404040, alpha 0 | The colour around the image where it does not cover the geometry (Show Entire Image). |
| Show Entire Image | number (slider) | 0 … 100 | 0 | Fit the whole image (with borders) instead of filling. |
| Allow Stretch | number (slider) | 0 … 20 | 0 | How much the image may be stretched out of its proportions, in percent, so that less of it is cut off. |
| Auto convert to RGBA | on/off |  | off | Kept for scene compatibility; has no effect. |
| Refresh | button |  |  | Reads the inputs again. |

#### Light Blur {#plugin-lightblur}

Class `LightBlur` · category Texture · Legacy and Modern.

Makes a soft light-spot texture for the container.

*In OBC:* Approximation: the texture is not generated.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Width | choice | 2, 4, 8, 16, 32, 64, 128, 256, 512, 1024, 2048 | 64 | The width. |
| Height | choice | 2, 4, 8, 16, 32, 64, 128, 256, 512, 1024, 2048 | 64 | The height. |
| Format | choice | Rgb, RgbA, Alpha, Luminance, Luminance Alpha | Rgb | How the value is read (one number, a vector, …). |
| Save | button |  |  | Kept for scene compatibility; has no effect. |
| X (%) | number | 1 … 100 | 50 | The horizontal position of the light spot on the texture, in percent. |
| Y (%) | number | 1 … 100 | 50 | The vertical position of the light spot on the texture, in percent (from the bottom). |
| Spread (%) | number | 1 … 100 | 10 | How far the light spreads, in percent (100: the whole texture in the Start colour). |
| Start | color |  | #FFFFFF | The colour at the centre of the light spot. |
| End | color |  | #000000, alpha 0 | The value after the effect. |

#### MoViz {#plugin-moviz}

Class `MoViz` · category Texture · Legacy.

Plays a video clip as the container's texture.

*In OBC:* Stored only: OBC has no clip player for it; nothing is played.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Clip URI | file |  |  | The video clip to play. |
| Clip URI Right Eye | file |  |  | The clip for the right eye, for stereo playback. |
| Autoplay | on/off |  | off | Start playing as soon as the clip is loaded. |
| Loop Clip | on/off |  | off | Play the clip again from the start when it ends. |
| Sync to Video Counter | on/off |  | off | Time the playback by the output's video frame counter. |
| Clip Duration (ms) | integer | 0 … 134217727 | 0 | The length of the clip, in milliseconds. |
| Clip Position (ms) | integer | 0 … 134217727 | 0 | The current position in the clip, in milliseconds. |
| Clip Position IN (ms) | integer | 0 … 134217727 | 0 | Where playback starts in the clip, in milliseconds. |
| Clip Position OUT(ms) | integer | 0 … 134217727 | 0 | Where playback ends in the clip, in milliseconds. |
| Video Device Format | choice | None, RGB24, ARGB32 | RGB24 | The pixel format of the clip's video: None, RGB24 (no alpha) or ARGB32 (with alpha). |
| Force Opaque | on/off |  | off | Ignore the clip's alpha and show it fully opaque. |
| Auto Scale Texture | on/off |  | on | Scale the texture so that the clip fills the geometry. |
| Border Crop Width | integer | 0 … 134217727 | 0 | How many pixels are cut off at the left and right edges of the clip. |
| Border Crop Height | integer | 0 … 134217727 | 0 | How many pixels are cut off at the top and bottom edges of the clip. |
| Audio Device/Format | choice | None, Default Device | None | Where the clip's sound goes: None, or the default audio device. |
| Status Loaded | on/off |  | off | Shows whether a clip is loaded. |
| Status EOF | on/off |  | off | Shows whether playback has reached the end of the clip. |
| Status Clip Width | integer | 0 … 524287 | 0 | Shows the width of the loaded clip, in pixels. |
| Status Clip Height | integer | 0 … 524287 | 0 | Shows the height of the loaded clip, in pixels. |
| Status Flip X | on/off |  | off | Shows whether the clip is mirrored horizontally. |
| Status Flip Y | on/off |  | off | Shows whether the clip is upside down. |
| Status Video | on/off |  | off | Shows whether the clip has video. |
| Status Audio | on/off |  | off | Shows whether the clip has sound. |
| Seek Timeout | integer | 100 … 10000 | 1000 | How long a jump to another position may take before it is given up, in milliseconds. |
| Eject | button |  |  | Unloads the clip. |
| Load | button |  |  | Loads the clip. |
| Rewind | button |  |  | Goes back to the start of the clip. |
| Stop | button |  |  | Stops. |
| Play | button |  |  | Starts playing. |
| Pause | button |  |  | Pauses playback. |
| PlayFromStart | button |  |  | Plays the clip from the start. |
| Clear | button |  |  | Clears it. |

#### Noise {#plugin-noise}

Class `Noise` · category Texture · Legacy and Modern.

Makes a noise texture for the container.

*In OBC:* Approximation: the noise pattern is OBC's own; the texture is not saved with the scene.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Width | choice | 2, 4, 8, 16, 32, 64, 128, 256, 512, 1024, 2048 | 64 | The width. |
| Height | choice | 2, 4, 8, 16, 32, 64, 128, 256, 512, 1024, 2048 | 64 | The height. |
| Format | choice | Rgb, RgbA, Alpha, Luminance, Luminance Alpha | Rgb | How the value is read (one number, a vector, …). |
| Save | button |  |  | Kept for scene compatibility; has no effect. |
| Factor X | number | 0 … 1000 | 100 | Stretches the pattern across, in percent (higher: finer). |
| Factor Y | number | 0 … 1000 | 100 | Stretches the pattern down, in percent (higher: finer). |
| Turbulence 1 | number | 0.001 … 100 | 1 | The contrast of the pattern. |
| Turbulence 2 | number | 0.001 … 100 | 1 | How much finer each layer of detail is than the one before. |
| Turbulence 3 | integer | 1 … 50 | 10 | How many layers of detail the pattern has. |
| Frequency | integer | 1 … 20 | 1 | The base size of the pattern; higher values give more, smaller blots. |
| Exponent | number | 0.01 … 100 | 5 | Shifts the balance of the two colours: above 5 more of the Fg colour, below 5 more of the Bg colour. |
| Fg | color |  | #FFFFFF | The colour of the bright parts of the pattern. |
| Bg | color |  | #000000, alpha 0 | The colour of the dark parts of the pattern. |
| Wave | button |  |  | Sets the parameters for a wave pattern. |
| Clouds | button |  |  | Sets the parameters for a cloud pattern. |
| Marbel | button |  |  | Sets the parameters for a marble pattern. |
| Noise | button |  |  | Sets the parameters for a fine noise pattern. |
| Randomize | button |  |  | Makes a new random pattern with the same settings. |

#### Softclip {#plugin-softclip}

Class `SoftClip` · category Texture · Legacy.

Plays a video clip as the container's texture.

*In OBC:* Stored only: the clip is not played; the stored texture is drawn.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Clip file | text |  |  | The video clip to play. |
| Clip length (frames) | text |  | "0" | The length of the clip, in frames. |
| Live Play | on/off |  | on | Play the clip on its own; off, the clip shows the frame set by Frame number. |
| Play mode | choice | Synchronized, Frames per second | Frames per second | Synchronized: one clip frame per output frame; Frames per second: at the rate set below. |
| Frame number | integer | 0 … 65536 | 0 | The frame of the clip that is shown when Live Play is off. |
| Frame per second | integer | 1 … 256 | 25 | The playback rate, in frames per second (Play mode Frames per second). |
| Loop video | on/off |  | on | Play the clip again from the start when it ends. |
| Preload frame count | integer | 1 … 16 | 5 | How many frames are read ahead of playback. |
| Frame skipping | on/off |  | on | Skip frames when playback falls behind, to keep in time. |
| Force Opaque (fill alpha channel) | on/off |  | off | Ignore the clip's alpha and show it fully opaque. |
| Preferred CPU (-1 = Any) | integer | -1 … 39 | -1 | The processor core that reads the clip (-1: any). |
| Priority | choice | High, Low, Lowest | High | How much processing time reading the clip gets: High, Low or Lowest. |
| Clear before playback | on/off |  | off | Clear the texture before playback starts or jumps. |
| Auto scale texture | on/off |  | off | Scale the texture so that the clip fills the geometry. |
| Border crop | integer | 0 … 256 | 0 | How many pixels are cut off at the edges of the clip. |

#### TexComp {#plugin-texcomponent}

Class `TexComponent` · category Texture · Legacy.

Filters the colour and alpha components of a Legacy texture.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Use Component | choice | Alpha, Color, Alpha+Color | Alpha+Color | Which part of the texture is used. Alpha: only its alpha, with Constant Color as a grey colour; Color: only its colour, with Constant Alpha; Alpha+Color: the texture unchanged. |
| Constant Color | number | 0 … 1 | 1 | The grey level used as the colour when Use Component is Alpha. |
| Constant Alpha | number | 0 … 1 | 1 | The alpha used when Use Component is Color. |
| Force Combine Extension | on/off |  | off | Kept for scene compatibility; has no effect. |

### Ticker {#plugins-container-ticker}

#### Scroller Action {#plugin-scrolleraction}

Class `ScrollerAction` · category Ticker · Legacy and Modern.

Director actions of a Scroller element when it enters the area or after a delay.

*In OBC:* Stored only: the actions are not run.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Delay (frames) | integer | 0 … 100000 | 0 | How many frames after the first action the second action runs. |
| On Inside: action | choice | NONE, ANIMATE | NONE | What happens when the element comes fully into the scroll area. NONE: nothing; ANIMATE: a director plays. |
| On Inside: director | text |  | "scroller" | The director played when the element comes into the scroll area. |
| On Inside: from tag | text |  | "play" | The stop point the director plays from (On Inside). |
| On Inside: to tag | text |  | "stop" | The stop point the director plays to (On Inside). |
| After Delay: action | choice | NONE, ANIMATE | NONE | What happens Delay frames later. NONE: nothing; ANIMATE: a director plays. |
| After Delay: director | text |  | "scroller" | The director played after the delay. |
| After Delay: from tag | text |  | "stop" | The stop point the director plays from (After Delay). |
| After Delay: to tag | text |  | "play" | The stop point the director plays to (After Delay). |

### Time {#plugins-container-time}

#### 24 H.M.S. {#plugin-clockrotation}

Class `ClockRotation` · category Time · Legacy and Modern.

Turns its container by the time: seconds, minutes or hours on one axis.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Clock unit | choice | Seconds, Minutes, Hours | Seconds | Which hand of the clock the container is: Seconds, Minutes or Hours of the local time. |
| Rotation axis | choice | X, Y, Z | Z | The axis the container turns about. |
| Motion type | choice | Digital, Chrono | Digital | How the seconds hand moves. Digital: it jumps once a second; Chrono: it sweeps smoothly. |
| Reverse | on/off |  | off | Run backwards. |

#### Analog {#plugin-analogwatch}

Class `AnalogWatch` · category Time · Legacy and Modern.

Turns its container like a hand of a clock (hours, minutes or seconds) following the local time.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Mode | choice | Hour24, Hour12, Minute, Second, Off | Off | How the shape is drawn. |
| Smooth | on/off |  | off | Turn continuously instead of in steps. |
| Offset (degree) | number | -360 … 360 | 0 | An extra rotation. |

### Tools {#plugins-container-tools}

#### Advanced Counter {#plugin-advanced-counter}

Class `Advanced_Counter` · category Tools · Legacy and Modern.

Shows a number as the text of its container, formatted with a mask (decimals, leading blanks, sign, separators). Animate the value to count up or down.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Use Integers | on/off |  | off | Count in whole numbers (Value (Int.)) instead of decimals (Value (Dec.)). |
| Value (Dec.) | number |  | 0 | The number, with decimals. |
| Value (Int.) | integer |  | 0 | The number, whole. |
| Leading blanks | choice | Cut, Blank, \*, \#, ., Zeros | Cut | Fill the number with spaces to the width of the mask. |
| Force prefix | on/off |  | off | Always show the sign. |
| Delete unneccessary commas | on/off |  | on | Leave out trailing zeros and the separator they leave. |
| Decimal separator | choice | Point, Comma | Point | The character between the whole and the decimal part. |
| Format mask | text |  | "\#\#\#\#\#\#\#\#\#\#\#.\#\#\#" | The number format, e.g. 0000.00. |
| Initialize | button |  |  | Reads the current state again and recomputes. |

#### Align Character {#plugin-aligntextbycharacter}

Class `AlignTextByCharacter` · category Tools · Modern.

Lines up the lines of a Modern text on a character (for example the decimal point).

*In OBC:* Modern text only.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Token | text |  | ":" | The character the lines are aligned on. |

#### Auto Follow {#plugin-autofollow}

Class `Autofollow` · category Tools · Legacy and Modern.

Places its container next to a reference container (the previous one by default), at a distance, in a direction: lists of items that follow each other when their size changes.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| X previous center | choice | LEFT, CENTER, RIGHT | LEFT | The point of the reference container followed on x. |
| Y previous center | choice | BOTTOM, CENTER, TOP | CENTER | The point of the reference container followed on y. |
| Z previous center | choice | BACK, CENTER, FRONT | CENTER | The point of the reference container followed on z. |
| Default distance (Min. rel.) | number | -100000 … 100000 | 0 | The gap between the two. |
| Progress (%) | number | 0 … 100 | 0 | How far the container has moved to its place; animate it. |
| Maximum distance (abs.) | number | -100000 … 100000 | 0 | The largest gap allowed (0: no limit). |
| Reference container | choice | PREV, FIRST, OTHER | PREV | The container to follow: the previous one in the tree, the first one, or Other container. |
| Other container | container |  |  | The container to follow (with Reference container Other). |
| Direction | choice | X, Y, Z, XY, XZ, YZ | X | The axis along which the container follows. |
| Follow negative | on/off |  | off | Follow in the negative direction. |
| Ignore hidden containers | on/off |  | off | Skip hidden references. |
| Ignore default distance on hide | on/off |  | off | No gap when the reference is hidden. |
| X local center | choice | LEFT, CENTER, RIGHT | LEFT | The point of this container that is placed, on x. |
| Y local center | choice | BOTTOM, CENTER, TOP | CENTER | The point of this container that is placed, on y. |
| Z local center | choice | BACK, CENTER, FRONT | CENTER | The point of this container that is placed, on z. |

#### Auto Rotate {#plugin-autorotate}

Class `AutoRotate` · category Tools · Legacy and Modern.

Turns its container continuously around an axis, with ease in and out, or back and forth (ping-pong).

*In OBC:* Approximation: modelled from the plugin's documentation.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Axis | choice | X, Y, Z | X | The axis of the rotation. |
| Direction | choice | Right, Left | Right | The direction or order in which the effect runs. |
| Velocity | number | 0 … 100 | 0 | The speed, in degrees per frame. |
| Ease In (frames) | integer | 0 … 10000 | 0 | How long the start takes. |
| Ease Out (frames) | integer | 0 … 10000 | 0 | How long the stop takes. |
| Starting Angle | number | 0 … 360 | 0 | The angle at the start. |
| Ping Pong Mode | choice | Off, On | Off | Turn back and forth between two angles. |
| Ping Pong Angle 1 | number | 0 … 360 | 0 | The first angle. |
| Ping Pong Angle 2 | number | 0 … 360 | 0 | The second angle. |
| Ease in | button |  |  | Starts the rotation. |
| Ease out | button |  |  | Stops the rotation. |
| Continue | button |  |  | Continues after Halt. |
| Halt | button |  |  | Stops at once. |

#### Bounding Action {#plugin-boundingactions}

Class `BoundingActions` · category Tools · Legacy and Modern.

Runs commands with the size of its container's bounding box, scaled and offset (for example to size a background).

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| (text box) | text (several lines) |  |  | The commands run when the box changes, one per line or separated by semicolons; %dx, %dy and %dz are replaced by the scaled width, height and depth, %xbool, %ybool and %zbool by 1 when that size is above zero. |
| Scale X | number | -9999 … 9999 | 1 | Multiplies the width. |
| Scale Y | number | -9999 … 9999 | 1 | Multiplies the height. |
| Scale Z | number | -9999 … 9999 | 1 | Multiplies the depth. |
| Offset X | number | -9999 … 9999 | 0 | Added to the width. |
| Offset Y | number | -9999 … 9999 | 0 | Added to the height. |
| Offset Z | number | -9999 … 9999 | 0 | Added to the depth. |

#### Cloner {#plugin-cloner}

Class `Cloner` · category Tools · Legacy and Modern.

Draws copies of the first child in a grid, on an ellipse or on a sphere.

*In OBC:* Approximation: some layouts on the XZ and YZ planes; the Bounding Box step mode works as Step.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Clones Count | integer | 1 … 3000 | 100 | The number of copies. |
| Clones Rows | integer | 1 … 3000 | 1 | The number of rows of copies (Matrix), of rings (Ellipse) or of pitch steps (Sphere). |
| Clones Cols | integer | 1 … 3000 | 1 | The number of copies in a row (Matrix), around a ring (Ellipse) or of azimuth steps (Sphere). |
| Shape | choice | MATRIX, ELIPSE, SPHERE | MATRIX | The shape the elements are placed on. |
| Plane | choice | XY, XZ, YZ | XY | The plane the copies are laid out in. |
| Delta X | number | -10000000 … 10000000 | 0 | The step between two columns (Matrix); on an ellipse, how much R1 grows per row. |
| Delta Y | number | -10000000 … 10000000 | 0 | The step between two rows (Matrix); on an ellipse, how much R2 grows per row. |
| Delta Z | number | -10000000 … 10000000 | 0 | The depth step between two columns (Matrix). |
| Delta represents | choice | Step, Bounding Box | Step | Step: the deltas are the distance between two copies; Bounding Box is laid out as Step in OBC. |
| R1 | number | 0 … 100000000 | 0 | The first radius of the ellipse. |
| R2 | number | 0 … 100000000 | 0 | The second radius of the ellipse. |
| Min Angle | number | 0 … 360 | 0 | The angle of the first copy on the ellipse, in degrees. |
| Max Angle | number | 0 … 360 | 0 | The angle of the last copy on the ellipse, in degrees. |
| Offset Angle | number | 0 … 360 | 0 | An extra turn of every copy on the ellipse, in degrees. |
| Radius | number | 0 … 100000000 | 100 | The radius. |
| Min Azimuth | number | 0 … 360 | 0 | The azimuth of the first column on the sphere, in degrees. |
| Max Azimuth | number | 0 … 360 | 360 | The azimuth of the last column on the sphere, in degrees. |
| Min Pitch | number | -90 … 90 | -90 | The pitch of the first row on the sphere, in degrees. |
| Max Pitch | number | -90 … 90 | 90 | The pitch of the last row on the sphere, in degrees. |
| Rename SubTrees | on/off |  | off | Rename the containers inside each copy too, not only the copy itself. |
| Remove Excess Containers | on/off |  | off | Delete the copies beyond Clones Count instead of hiding them. |
| Remove All | button |  |  | Deletes every copy, keeping only the first child. |
| Remove Only Excess | button |  |  | Deletes the hidden copies beyond Clones Count. |

#### Colorize {#plugin-colorize}

Class `Colorize` · category Tools · Legacy and Modern.

Colours groups of the children with up to ten colours.

*In OBC:* Approximation: OBC cannot write the children's materials.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Colorize | integer | 0 … 5000 | 0 | How many children show their B colour instead of their A colour; animate it to colour the children one after another. |
| Animation Start | choice | Left, Right, Center, Left+Right | Left | Which children change first. Left: from the first child; Right: from the last; Center: from the middle out; Left+Right: from both ends. |
| Default Color | color |  | #FFFFFF | The B colour of the children beyond the B groups. |
| Num Color1 A … Num Color10 A | integer | 0 … 1000 | 0 | One for each of 10 entries. |
| Color1 A … Color10 A | color |  | #FF0000, alpha 0.941 | One for each of 10 entries. |
| Num Color1 B … Num Color10 B | integer | 0 … 1000 | 0 | One for each of 10 entries. |
| Color1 B … Color10 B | color |  | #FF0000, alpha 0.941 | One for each of 10 entries. |
| Rebuild | button |  |  | Kept for scene compatibility; has no effect. |

#### Counter {#plugin-counter}

Class `Counter` · category Tools · Legacy and Modern.

Shows its number as the container's text.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Number | integer |  | 0 | The number. |
| Initialize | button |  |  | Takes the current number as the start. |

#### Hide-On-Empty {#plugin-hideonempty}

Class `HideOnEmpty` · category Tools · Legacy and Modern.

Hides its container when a text (its own or another container's) is empty or zero; for backgrounds of texts that may be empty.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Text container | choice | Self, First child, Other | First child | The container whose text is checked: this one, its first child or Other text container. |
| Other text container | container |  |  | The container whose text is checked (with Text container Other). |
| Treat as numerical | on/off |  | on | Hide on zero too. |
| Invert visibility | on/off |  | off | Show when empty, hide otherwise. |
| Update geometry | button |  |  | Checks the text now. |

#### Imagelink {#plugin-imagelink}

Class `ImageLink` · category Tools · Legacy and Modern.

Gives up to ten other containers the same texture image as this one.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Container  1 … Container  9 | container |  |  | One for each of 9 entries. |
| Container 10 | container |  |  | The tenth container that gets the same image. |
| Initialize | button |  |  | Reads the current state again and recomputes. |
| Do it now | button |  |  | Copies the image now. |

#### Jack {#plugin-jack}

Class `JacK` · category Tools · Legacy and Modern.

Shows the time or the date as the container's text, in many formats; the text is drawn live, not stored with the scene.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Mode | choice | Time, Date | Time | Time, date, or both. |
| Hour format | choice | off, on, lead zero | lead zero | Hours: off, on or with a leading zero. |
| Min format | choice | off, on, lead zero | lead zero | Minutes: off, on or with a leading zero. |
| Sec format | choice | off, on, lead zero | off | Seconds: off, on or with a leading zero. |
| Year format | choice | off, 2 digit, 4 digit | 2 digit | Year: off, two or four digits. |
| Month format | choice | off, on, lead zero | on | Month: off, on or with a leading zero. |
| Day format | choice | off, on, lead zero | on | Day: off, on or with a leading zero. |
| Hour/Min separator | choice | off, blank, :, ., /, - | : | The character between hours and minutes. |
| Blink mode | on/off |  | on | Blink the separators every second. |
| Min/Sec separator | choice | off, blank, :, ., /, - | off | The character between minutes and seconds. |
| am/pm or 24 hours | choice | am/pm, 24 | 24 | 12-hour clock with am/pm, or 24 hours. |
| Time/meridian separator | choice | off, blank, :, ., /, - | off | The character before am/pm. |
| am/pm format | choice | am/pm, AM/PM | am/pm | Small or capital am/pm. |
| First separator | choice | off, blank, :, ., /, - | . | The first separator of the date. |
| Second separator | choice | off, blank, :, ., /, - | . | The second separator of the date. |
| Order | choice | Y-M-D, Y-D-M, M-D-Y, D-M-Y | D-M-Y | The order of year, month and day. |
| Hour correction | integer | -23 … 23 | 0 | Hours added to the clock. |
| Min correction | integer | -59 … 59 | 0 | Minutes added to the clock. |
| Sec correction | integer | -59 … 59 | 0 | Seconds added to the clock. |
| Year correction | integer | -1000 … 1000 | 0 | Years added to the date. |
| Month correction | integer | -11 … 11 | 0 | Months added to the date. |
| Day correction | integer | -365 … 365 | 0 | Days added to the date. |
| Roman numbers | on/off |  | off | Write the numbers in Roman numerals. |

#### LOD {#plugin-lod}

Class `LOD` · category Tools · Legacy and Modern.

Level of detail: shows one of the children by the distance to the camera.

*In OBC:* Approximation: the camera distance is not read.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Lock | on/off |  | off | Always show the child chosen by Lock On Index, whatever the distance to the camera. |
| Lock On Index | integer | -1 … 100 | -1 | The child shown when Lock is on, counted from 0 (-1: none). |
| Center | choice | Automatic, Manual | Automatic | Where the shape's origin is. |
| Center X | number | -9999999 … 9999999 | 0 | The centre, X. |
| Center Y | number | -9999999 … 9999999 | 0 | The centre, Y. |
| Center Z | number | -9999999 … 9999999 | 0 | The centre, Z. |
| Range Scale | number | 0 … 100 | 1 | Multiplies the distance to the camera before it is compared with the ranges; above 1 the simpler levels come sooner. |
| Range 0 … Range 100 | number | 0 … 1000000 | 0 | The distance up to which the first child is shown; and so on. |
| Initialize | button |  |  | Reads the current state again and recomputes. |

#### Magnify {#plugin-magnify}

Class `Magnify` · category Tools · Legacy.

Draws the texture magnified around its centre.

*In OBC:* Approximation: the effects and the alpha are not drawn.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Scale | number | 0.1 … 100 | 1 | A scale factor. |
| Effect Type | choice | No Effect, Blur, Pixel | No Effect | Kept for scene compatibility; has no effect. |
| Effect Value | number | 0 … 100 | 0 | Kept for scene compatibility; has no effect. |
| Alpha | number | 0 … 100 | 100 | The transparency (100: opaque). |
| Rebuild | button |  |  | Kept for scene compatibility; has no effect. |

#### Match It {#plugin-match-it}

Class `Match_It` · category Tools · Legacy and Modern.

Places its container in front of the camera at a distance.

*In OBC:* Approximation: the camera is not read.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Initialize | button |  |  | Reads the current state again and recomputes. |
| CamDistance in Z | number | 0 … 50000 | 500 | How far in front of the camera the container is placed (after Initialize). |

#### MaxSize {#plugin-maxsize}

Class `Maxsize` · category Tools · Legacy and Modern.

Scales its container down so that it is never wider or higher than a maximum: texts that must fit a box.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Default x-scale | number | 0 … 100 | 1 | The x scaling when the container is not too big. |
| Default y-scale | number | 0 … 100 | 1 | The y scaling when the container is not too big. |
| Max size | choice | x, y | x | Limit the width (x) or the height (y). |
| Max width | number | 0 … 100000 | 1000 | The widest the container may be. |
| Scale y | on/off |  | off | Scale the height with the width (keep the proportions). |
| Max height | number | 0 … 100000 | 1000 | The highest the container may be. |
| Scale x | on/off |  | off | Scale the width with the height. |
| Initialize text scale | button |  |  | Takes the current scaling as the default. |

#### MaxSizeLines {#plugin-maxsizelines}

Class `MaxSizeLines` · category Tools · Legacy and Modern.

Scales every line of a text so that none is wider than a maximum.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Default x-scale | number | 0 … 100 | 1 | The x scaling when a line is not too wide. |
| Default y-scale | number | 0 … 100 | 1 | The y scaling when a line is not too wide. |
| Max width | number | 0 … 100000 | 1000 | The widest a line may be. |
| Scale y | on/off |  | on | Scale the height with the width. |
| Initialize | button |  |  | Reads the current state again and recomputes. |

#### Object Zoom {#plugin-object-zoom}

Class `Object_Zoom` · category Tools · Legacy and Modern.

Zooms a container towards the camera.

*In OBC:* Approximation: the camera is not read.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Counter | number | 0 … 1000 | 0 | How far the zoom has run, from 0 (the container at its place) to 1000 (in front of the camera); animate it. |
| Dest. Object | text |  | "ZOOM" | The name of the container that is zoomed. |
| Dest. Dist. | number | 0 … 10000000000 | 100 | How far in front of the camera the container ends up. |
| Dest. Size % | number | 0 … 10000000000 | 100 | The size of the container at the end of the zoom, in percent (100: unchanged). |
| Path HOffset | number | -10000000000 … 10000000000 | 0 | Moves the path of the zoom sideways, as seen from the camera. |
| Path VOffset | number | -10000000000 … 10000000000 | 0 | Moves the path of the zoom up or down, as seen from the camera. |
| Use Camera Space | on/off |  | off | Keep the path offsets up to the end of the zoom; off, they fade out as the container arrives. |
| Initialize | button |  |  | Reads the current state again and recomputes. |

#### Omo {#plugin-omo}

Class `Omo` · category Tools · Legacy and Modern.

Shows one of the children and hides the others (one of many).

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Visible Container | integer | 0 … 99999 | 0 | The number of the child shown (1: the first; 0: none). |
| Keep Visible | on/off |  | off | Keep the children before it visible too. |
| Initialize | button |  |  | Reads the current state again and recomputes. |

#### Parlament {#plugin-parlament}

Class `Parlament` · category Tools · Legacy and Modern.

Places the children as seats on concentric arcs (a parliament chart).

*In OBC:* Approximation: the seats are not created; existing children are laid out.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Number Of Elements | integer | 1 … 1000 | 40 | How many seats there are. |
| Number Of Rows | integer | 1 … 50 | 3 | How many rows (arcs) the seats are spread over. |
| Rebuild Geometry | button |  |  | Lays the children out as seats with the current settings. |
| Inner Radius | number | 0 … 10000 | 70 | The radius of the innermost row. |
| Outer Radius | number | 0 … 10000 | 200 | The radius the rows reach towards the outside. |
| Start Angle | number | -180 … 180 | -90 | Where the arcs begin, in degrees (0 is straight up, -90 to the left). |
| End Angle | number | -180 … 180 | 90 | Where the arcs end, in degrees (0 is straight up, 90 to the right). |
| X Scale | number | 0.01 … 10 | 1 | Kept for scene compatibility; has no effect. |
| Y Scale | number | 0.01 … 10 | 1 | Kept for scene compatibility; has no effect. |
| Z Scale | number | 0.01 … 10 | 1 | Kept for scene compatibility; has no effect. |
| Lock | on/off |  | on | Kept for scene compatibility; has no effect. |

#### Pathfinder {#plugin-pathfinder}

Class `PathFinder` · category Tools · Legacy and Modern.

Makes a position animation of its container along a shape (a circle, a wave, a spring, …).

*In OBC:* Approximation: the animation is not written to the stage.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Shape Type | choice | Circle, Wave, Spring, Line | Wave | The shape of the path: a Circle, a Wave, a Spring (a helix) or a straight Line. |
| KeyFrame Smooth Level | choice | Linear, 1, 2, 3, 4, 5, 6 | 3 | How the path runs between its points. Linear: straight lines; 1 to 6: a smooth curve. |
| Direction | choice | Clock, Counter Clock | Clock | The direction or order in which the effect runs. |
| Axis | choice | X, Y, Z | X | The axis the line runs along. |
| Length | number | 0 … 9999999 | 500 | The length. |
| Resolution | integer | 2 … 100 | 4 | How many points the line is made of. |
| Axis | choice | XY, XZ | XY | The plane of the circle. |
| Radius | number | 0 … 9999999 | 150 | The radius. |
| Resolution | integer | 4 … 100 | 4 | How many points the circle is made of. |
| Start Point | number | -100000000 … 9999999 | 0 | Where on the circle the path starts, in percent of a full turn. |
| Axis | choice | XY, YZ | XY | The plane of the wave. |
| Wave Length | number | 0 … 9999999 | 200 | The length of half a wave. |
| Wave Amplitude | number | 0 … 9999999 | 80 | The height of the wave. |
| Resolution | integer | 3 … 100 | 4 | How many points each half wave is made of. |
| Count | integer | 1 … 100 | 2 | How many half waves the path has. |
| Start Point | number | -100000000 … 9999999 | 0 | Shifts the wave along its length, in percent of half a wave. |
| Axis | choice | XY, XZ | XY | The plane the spring turns in; it climbs along the remaining axis. |
| Spring Type | choice | Slalom, Steps | Slalom | Slalom: the spring climbs evenly as it turns; Steps: it climbs once per turn. |
| Radius | number | 0 … 9999999 | 200 | The radius. |
| Radius Change % | number | -9999999 … 9999999 | 0 | How much the radius grows (or shrinks, when negative) from the first turn to the last, in percent. |
| Distance | number | -9999999 … 9999999 | 50 | The distance the spring climbs per turn. |
| Resolution | integer | 3 … 100 | 4 | How many points each turn of the spring is made of. |
| Count | integer | 1 … 100 | 2 | How many turns the spring has. |

#### Rotation Order {#plugin-rotationsorder}

Class `RotationsOrder` · category Tools · Legacy and Modern.

Sets the order in which the container's rotations are applied.

*In OBC:* Approximation: the order is not written.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| rotation Order | choice | XYZ, ZYX, ZXY, YXZ | XYZ | The order in which the container's rotations about x, y and z are applied. |

#### Slideshow {#plugin-slideshow}

Class `SlideShow` · category Tools · Legacy and Modern.

Blends the children in turn, one after the other.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Blend Value | number | 0 … 1000000 | 0 | How far the slideshow is; animate it. |
| Use Offset | on/off |  | off | Move every child by the offsets below times its number, so that the slides are spread out. |
| X Offset | number | -10000 … 10000 | 0 | The sideways distance between two slides (Use Offset). |
| Y Offset | number | -10000 … 10000 | 0 | The vertical distance between two slides (Use Offset). |
| Z Offset | number | -10000 … 10000 | 0 | An offset in depth. |
| Fade Out | choice | Off, On, Last | On | How a slide goes when the next one comes. Off: it stays; On: it fades out; Last: only the last slide fades out. |
| Start with | choice | Nothing visible, First visible | Nothing visible | Nothing visible: the show starts empty and the first slide fades in; First visible: the first slide shows from the start. |
| Initialize | button |  |  | Reads the current state again and recomputes. |

#### System Time {#plugin-system-time}

Class `System_time` · category Tools · Legacy and Modern.

Shows the wall clock as the container's text, formatted.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| format (aAbBcdDHIijlmMpSUwWxXyYzZ/:,. ) | text |  | "H:M:S" | The format, with letters for the parts of the date and time (H hours, M minutes, S seconds, d day, m month, Y year, …). |
| Language | choice | Default, English, German, Norwegian | Default | The language of the day and month names. |
| Seconds offset from system clock | integer | -3600 … 3600 | 0 | Seconds added to the clock. |
| Hours offset from system clock | integer | -24 … 24 | 0 | Hours added to the clock. |
| System Time Zone | text |  |  | The time zone (empty: the computer's). |
| Show Time Zone | text |  |  | The time zone text shown. |
| Lower Case Text | on/off |  | off | Write the names in small letters. |

#### Temo {#plugin-temo}

Class `Temo` · category Tools · Legacy and Modern.

Shows one tile of a tiled texture (for example one frame of a sheet of images).

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Number of tiles horizontal | integer | 1 … 100 | 1 | The columns of the sheet. |
| Number of tiles vertical | integer | 1 … 100 | 1 | The rows of the sheet. |
| Show Tile Number | integer | 1 … 2048 | 1 | The tile shown. |

#### Text Auto Scale {#plugin-textautoscale}

Class `TextAutoScale` · category Tools · Legacy and Modern.

Scales a text so that it fits its text box.

*In OBC:* Approximation: the fit is close to the original's, not identical.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Enabled | on/off |  | on | Scale the text down to fit its text box; off sets its x and y scale to 1. |
| Default x-scale | number | 0 … 100 | 1 | The x scale of the text when it fits its text box; it is scaled down from here when it does not. |
| Default y-scale | number | 0 … 100 | 1 | The y scale of the text when it fits its text box; it is scaled down from here when it does not. |

#### Text BG {#plugin-textbg}

Class `TextBG` · category Tools · Legacy and Modern.

Sizes its container (a background) to a text, with margins: boxes that grow with their text. Each margin counts twice. The background's own scaling and centre are taken into account as in the original: the drawn box is the text's box plus the margins, and a background with both its own scaling and its own centre sits slightly off the text's centre, exactly as the original draws it. A Noggi background aligned left, right, top or bottom is fitted by the box it draws. A text with a drop shadow counts with its shadow.

Scenes last saved by Viz 3.x keep background sizes fitted to that version's text box. OBC refits them when it loads such a scene, as Viz 5 does when it draws one, unless the text's font is missing.

The page shows only the fields that apply: one set of margins (whole numbers, or decimals with High Precision), only the margins of the axes Direction sizes, Other container only for Other, Always Keep Margins only without Hide On Empty, and the substring fields only for a text.

*In OBC:* Approximation: the substring option is ignored.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Size Parameter | choice | W/H, SCALE | W/H | W/H sizes the background's geometry; SCALE sets its scaling instead. |
| Text Container | choice | PREV, PARENT, NEXT, OTHER | PREV | The container with the text: the previous one, the parent, the next one or Other container. |
| Other container | container |  |  | The container with the text (with Text Container Other). |
| Direction | choice | X, Y, XY | XY | The axes that follow the text: X (width), Y (height) or both. |
| Hide On Empty | on/off |  | on | Hide the background when the text is empty. |
|   ↳ Always Keep Margins | on/off |  | on | Keep the margins when the text is empty. |
| High Precision | on/off |  | off | Use the decimal margins instead of the whole-number ones. |
| Right Margin | integer | -1000 … 1000 | 10 | The space right of the text. |
| Left Margin | integer | -1000 … 1000 | 10 | The space left of the text. |
| Bottom Margin | integer | -1000 … 1000 | 10 | The space below the text. |
| Top Margin | integer | -1000 … 1000 | 10 | The space above the text. |
| Right Margin | number | -1000 … 1000 | 10 | The space right of the text. |
| Left Margin | number | -1000 … 1000 | 10 | The space left of the text. |
| Bottom Margin | number | -1000 … 1000 | 10 | The space below the text. |
| Top Margin | number | -1000 … 1000 | 10 | The space above the text. |
| Lock Margins | on/off |  | on | Changing the left or right margin sets the other one too, and likewise top and bottom. |
| Enable Substring | on/off |  | off | Size to a part of the text only. |
|   ↳ First Character | integer | 0 … 9999 | 0 | The first character of the part. |
|   ↳ Last  Character | integer | 0 … 9999 | 9999 | The last character of the part. |

#### Text Param {#plugin-textparam}

Class `TextParam` · category Tools · Legacy and Modern.

Tracking, leading, word spacing and shadows of a Legacy text.

*In OBC:* Approximation: the soft and drop shadows are stored, not drawn.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Use Kerning | on/off |  | off | Apply Tracking, Leading and Word Spacing to the text; off leaves the text's own values as they are. |
| Tracking | number | -1000 … 1000 | 0 | The space between the characters. |
| Leading | number | -1000 … 1000 | 0 | Extra space between the lines of the text. |
| Word Spacing | number | -1000 … 1000 | 0 | Extra space between the words of the text. |
| Use Soft Shadow | choice | Off, 1, 2, 3, 4 | Off | How soft the shadow of the text is (Off: no soft shadow); stored, not drawn. |
| Use Drop Shadow | on/off |  | off | Give every character a drop shadow (stored, not drawn). |
| Direction | number | 0 … 360 | 0 | The direction or order in which the effect runs. |
| Distance | number | 0 … 100 | 0 | How far the drop shadow is from the characters. |
| Z Offset | number | -50 … 50 | -0.5 | An offset in depth. |
| Color | color |  | #FFFFFF | The colour. |

#### Textlink {#plugin-textlink}

Class `TextLink` · category Tools · Legacy and Modern.

Copies its text into up to ten linked containers.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Container  1 … Container  9 | container |  |  | One for each of 9 entries. |
| Container 10 | container |  |  | The tenth container that gets the text. |
| Initialize | button |  |  | Reads the current state again and recomputes. |
| Do it now | button |  |  | Copies the text into the linked containers once. |

#### TextureFit {#plugin-texturefit}

Class `TextureFit` · category Tools · Legacy and Modern.

Fits the texture to a reference size.

*In OBC:* Stored only: nothing is fitted (Auto only takes over the texture size).

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Texture Size Mode | choice (list) | auto, manual | auto | Auto: the reference size is taken from the texture image; Manual: Texture Width and Texture Height are typed in. |
| Texture Width | integer |  | 1920 | The reference width of the texture, in pixels. |
| Texture Height | integer |  | 1080 | The reference height of the texture, in pixels. |
| Mapping Method | choice (list) | Contains, Cover, Region of Interest | Contains | How the texture fits its cell. Contains: the whole texture is shown inside the cell; Cover: the texture fills the cell and is cut off; Region of Interest: the part set by X min to Y max fills the cell. |
| X min | number | 0 … 1 | 0 | The left edge of the region shown, as a part of the texture width (Region of Interest). |
| X max | number | 0 … 1 | 1 | The right edge of the region shown, as a part of the texture width (Region of Interest). |
| Y min | number | 0 … 1 | 0 | The bottom edge of the region shown, as a part of the texture height (Region of Interest). |
| Y max | number | 0 … 1 | 1 | The top edge of the region shown, as a part of the texture height (Region of Interest). |
| Scale U | number | -1000 … 1000 | 1 | Scales the texture across, on top of the fit. |
| Scale V | number | -1000 … 1000 | 1 | Scales the texture up and down, on top of the fit. |
| Offset U | number | -1 … 1 | 0 | Moves the texture across, on top of the fit. |
| Offset V | number | -1 … 1 | 0 | Moves the texture up and down, on top of the fit. |
| Scale Pivot U | number | -1 … 1 | 0 | The point across that Scale U scales around. |
| Scale Pivot V | number | -1 … 1 | 0 | The point up and down that Scale V scales around. |

#### TransitionLayer {#plugin-transitionlayers}

Class `TransitionLayers` · category Tools · Legacy and Modern.

The two layer containers of a transition.

*In OBC:* Stored only.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Layer1 Container | container |  |  | The first layer container of the transition. |
| Layer2 Container | container |  |  | The second layer container of the transition. |

### Transformation {#plugins-container-transformation}

#### Justifier {#plugin-justifier}

Class `Justifier` · category Transformation · Legacy and Modern.

Aligns its container to anchors of another container's bounding box (left, centre, right, …) on each axis.

*In OBC:* Approximation: on a rotated container without "Use rotated edges".

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Align on X | choice | Off, Left, Right, Center, Adv | Off | How to align on x: left, right, centre or advanced (anchor and shift). |
| Align on Y | choice | Off, Top, Bottom, Center, Adv | Off | How to align on y. |
| Align on Z | choice | Off, Front, Back, Center, Adv | Off | How to align on z. |
| X Anchor | number | -1000000 … 1000000 | 0 | The anchor on the x axis. |
| X Shift (%) | number | -100 … 100 | 0 | An extra shift, in percent of the size. |
| Y Anchor | number | -1000000 … 1000000 | 0 | The anchor on the y axis. |
| Y Shift (%) | number | -100 … 100 | 0 | An extra shift on y, in percent of the size. |
| Z Anchor | number | -1000000 … 1000000 | 0 | The anchor on the z axis. |
| Z Shift (%) | number | -100 … 100 | 0 | An extra shift on z, in percent of the size. |
| Use rotated edges | on/off |  | off | Use the edges of the rotated container. |

#### Vertex Bone {#plugin-vertexbone}

Class `VertexBone` · category Transformation · Legacy and Modern.

A bone of a skinned mesh (with Vertex Skin).

No parameters.

#### Vertex Skin {#plugin-vertexskin}

Class `VertexSkin` · category Transformation · Legacy and Modern.

Deforms a mesh by the bones below it.

*In OBC:* Approximation: the bones and weights are not shown, and nothing is tracked from shared memory.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Root | container |  |  | The top container of the bones that deform the mesh. |
| Show bones | on/off |  | off | Kept for scene compatibility; has no effect. |
| Show the weight of a bone | on/off |  | off | Kept for scene compatibility; has no effect. |
| Ignore transformation on mesh container | on/off |  | on | Let the bones alone place the mesh, ignoring the transformation of the mesh's own container; off keeps that transformation. |
| Shared Mem. Tracking | on/off |  | off | Kept for scene compatibility; has no effect. |
|   ↳ Shared Mem. Key | text |  |  | Kept for scene compatibility; has no effect. |
|   ↳ Bone Key Prefix | text |  |  | Kept for scene compatibility; has no effect. |
|   ↳ Position Root Bone only | on/off |  | off | Kept for scene compatibility; has no effect. |
| (text box) | text (several lines) |  |  | Kept for scene compatibility; has no effect. |

### VisualDataTools {#plugins-container-visualdatatools}

#### Area Stack {#plugin-areastackmgr}

Class `AreaStackMgr` · category VisualDataTools · Legacy and Modern.

Stacks the Area Chart geometries of its children on top of each other and shares their scaling.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Initialize stacked chart | button |  |  | Reads the charts below again and stacks them. |
| Stack Gap | number | 0 … 100000 | 0 | The space between the stacked charts. |
| DataX Fit | on/off |  | off | Fit the X values into the chart (instead of Scale and Offset). |
|   ↳ DataX Scale | number | -100000 … 100000 | 1 | Multiplies the X values. |
|   ↳ DataX Offset | number | -100000 … 100000 | 0 | Added to the X values. |
|   ↳ DataX Auto Scale | on/off |  | off | Scale the X values automatically to their range. |
|   ↳ DataX Fit Size | choice | Total, Current | Total | Fit the X values to the total size or to the current, animated size; the same when the data does not animate. |
|   ↳ DataX Detect Limits | on/off |  | off | Take the limits of the X values from the data. |
|   ↳ DataX Threshold | number | 0 … 100000 | 0 | The X value the chart starts from (the zero line). |
|   ↳ DataX Start | number | -100000 … 100000 | 0 | The first X value of the range shown. |
|   ↳ DataX Stop | number | -100000 … 100000 | 100 | The last X value of the range shown. |
| DataY Fit | on/off |  | off | Fit the Y values into the chart (instead of Scale and Offset). |
|   ↳ DataY Scale | number | 0 … 100000 | 1 | Multiplies the Y values. |
|   ↳ DataY Offset | number | 0 … 100000 | 0 | Added to the Y values. |
|   ↳ DataY AutoScale | on/off |  | off | Scale the Y values automatically to their range. |
|   ↳ DataY Stop | number | 0 … 100000 | 100 | The last Y value of the range shown. |
| Value Animation | choice | Disable, Timer, Director | Disable | Animate the values to their new size. |
|   ↳ Animation Mode | choice | Concurrent, Left to Right, Right to Left | Concurrent | How the chart animates to new data. |
|   ↳ Balance Speed | on/off |  | on | Animate all values in the same time instead of at the same speed. |
|   ↳ Duration\[sec.\] | number | 0.1 … 60 | 1.5 | How long the animation of a data change takes, in seconds. |
| Data Nodes Animation | choice | Disable, Timer | Disable | Animate the data points one after the other. |
|   ↳ Duration\[sec.\] | number | 0.1 … 60 | 1.5 | How long the animation of a data change takes, in seconds. |
| Horizontal Alignment | choice | Left, Center, Right | Left | Where the shape is put horizontally relative to the container's origin. |
| Type | choice | Linear, Spline, Staircase, Constrained Spline | Linear | The shape of the top edge of every stacked chart. Linear: straight lines between the values; Spline and Constrained Spline: a smooth curve; Staircase: a flat step per value. |
| Width Mode | choice | Total, Gap/Stair | Total | Total: Width is the width of the whole chart; Gap/Stair: Width is the distance between two values. Set on every stacked chart. |
| Width | number | 0 … 100000 | 50 | The width. |
| Chart Depth | number | 0 … 100000 | 0 | The depth of the chart. |
|   ↳ Tesselation Width | integer | 0 … 500 | 30 | How many pieces the smooth curve of every stacked chart is made of (Spline types). |
| Selection | choice | Relative, Absolute, ID | Relative | Which values the settings below apply to. |
| Start\[%, abs, \#\] | number | 0 … 100000 | 0 | Where the drawn part of every stacked chart begins, in percent, x units or value number, as set by Selection. |
| Stop\[%, abs, \#\] | number | 0 … 100000 | 100 | Where the drawn part of every stacked chart ends, in percent, x units or value number, as set by Selection. |
| Reposition Start | on/off |  | off | Where a new animation starts from. |

#### Bar Stack {#plugin-barstackmgr}

Class `BarStackMgr` · category VisualDataTools · Legacy and Modern.

Stacks the Bar Chart geometries of its children on top of each other and shares their scaling.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Initialize stacked chart | button |  |  | Reads the charts below again and stacks them. |
| Stack Gap | number | 0 … 100000 | 0 | The space between the stacked charts. |
| DataX Fit | on/off |  | off | Fit the X values into the chart (instead of Scale and Offset). |
|   ↳ DataX Scale | number | -100000 … 100000 | 1 | Multiplies the X values. |
|   ↳ DataX Offset | number | -100000 … 100000 | 0 | Added to the X values. |
|   ↳ DataX Auto Scale | on/off |  | off | Scale the X values automatically to their range. |
|   ↳ DataX Fit Size | choice | Total, Current | Total | Fit the X values to the total size or to the current, animated size; the same when the data does not animate. |
|   ↳ DataX Detect Limits | on/off |  | off | Take the limits of the X values from the data. |
|   ↳ DataX Threshold | number | 0 … 100000 | 0 | The X value the chart starts from (the zero line). |
|   ↳ DataX Start | number | -100000 … 100000 | 0 | The first X value of the range shown. |
|   ↳ DataX Stop | number | -100000 … 100000 | 100 | The last X value of the range shown. |
| DataY Fit | on/off |  | off | Fit the Y values into the chart (instead of Scale and Offset). |
|   ↳ DataY Scale | number | 0 … 100000 | 1 | Multiplies the Y values. |
|   ↳ DataY Offset | number | 0 … 100000 | 0 | Added to the Y values. |
|   ↳ DataY AutoScale | on/off |  | off | Scale the Y values automatically to their range. |
|   ↳ DataY Stop | number | 0 … 100000 | 100 | The last Y value of the range shown. |
| Value Animation | choice | Disable, Timer, Director | Disable | Animate the values to their new size. |
|   ↳ Animation Mode | choice | Concurrent, Left to Right, Right to Left | Concurrent | How the chart animates to new data. |
|   ↳ Balance Speed | on/off |  | on | Animate all values in the same time instead of at the same speed. |
|   ↳ Duration\[sec.\] | number | 0.1 … 60 | 1.5 | How long the animation of a data change takes, in seconds. |
| Data Nodes Animation | choice | Disable, Timer | Disable | Animate the data points one after the other. |
|   ↳ Duration\[sec.\] | number | 0.1 … 60 | 1.5 | How long the animation of a data change takes, in seconds. |
| Horizontal Alignment | choice | Left, Center, Right | Left | Where the shape is put horizontally relative to the container's origin. |
| Corners | integer | 1 … 1000 | 2 | Number of corners (segments) of the curved edges. |
| Chart Width | choice | Single Bar, Total | Single Bar | The width of the chart. |
| Bar Width | number | 0 … 100000 | 50 | The width of one bar (Chart Width Single Bar) or of all the bars together (Total), set on every stacked chart. |
|   ↳ Max. Width | number | 0 … 100000 | 100000 | The largest width a bar may get, however few values there are; set on every stacked chart. |
| Depth | choice | Equals Width, Custom | Equals Width | The depth. |
|   ↳ Bar Depth | number | 0 … 100000 | 50 | Kept for scene compatibility; has no effect. |
| Bar Gap Ratio\[%\] | number | 0 … 10000 | 50 | The gap between two bars, in percent of the bar width; set on every stacked chart. |
| DrawZero | on/off |  | off | Kept for scene compatibility; has no effect. |
| Tesselation Length | integer | 0 … 100 | 0 | Kept for scene compatibility; has no effect. |
| ProgressMode | choice | Bars, Chart X, Chart Y | Bars | How Start and Stop reveal the stacked charts. Bars: the bars grow one after another; Chart X: the chart is uncovered from left to right; Chart Y: all bars grow together. |
| Relative Length | on/off |  | off | Lengths in percent of the chart instead of absolute. |
| Start\[%\] | number | 0 … 100000 | 0 | Where the revealed part of every stacked chart begins, in percent. |
| Stop\[%\] | number | 0 … 100000 | 100 | Where the revealed part of every stacked chart ends, in percent (at most 100). |
| Reposition Start | on/off |  | off | Where a new animation starts from. |

#### Data Fit {#plugin-datafit}

Class `DataFit` · category VisualDataTools · Legacy and Modern.

Maps lists of numbers in shared memory to other keys, scaled and offset.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Shared Mem. | choice | Scene, Global, Distributed, Inactive | Inactive | Which shared memory the data is read from (Scene, Global or Distributed); Inactive: the Data field. |
| Transfer Mode | choice | String, Array | String | How the values come in shared memory: as one delimited string or as an array. |
| Data Delim. Src. | text |  | "," | The character between the values of the source keys. |
| Data Delim. Dest. | text |  | "," | The character put between the values written to the destination keys. |
| Key Data Src.1 | text |  | "DataSrc1" | The shared-memory key the numbers of slot 1 are read from. |
| Key Data Dest.1 | text |  | "DataDest1" | The shared-memory key the mapped numbers of slot 1 are written to. |
| Scale | number | -1000 … 1000 | 1 | A scale factor. |
| Offset | number | -100000 … 100000 | 0 | An offset. |
| Autoscale | on/off |  | off | Stretch the numbers of slot 1 so that the smallest becomes Start and the largest Stop (Scale and Offset are then not used). |
|   ↳ Start | number | -100000 … 100000 | 0 | The value the smallest number of slot 1 becomes (with Autoscale). |
|   ↳ Stop | number | -100000 … 100000 | 100 | Stops. |
| Key Data Src.2 | text |  |  | The shared-memory key the numbers of slot 2 are read from. |
| Key Data Dest.2 | text |  |  | The shared-memory key the mapped numbers of slot 2 are written to. |
| Scale | number | -1000 … 1000 | 1 | A scale factor. |
| Offset | number | -100000 … 100000 | 0 | An offset. |
| Autoscale | on/off |  | off | Stretch the numbers of slot 2 so that the smallest becomes Start and the largest Stop (Scale and Offset are then not used). |
|   ↳ Start | number | -100000 … 100000 | 0 | The value the smallest number of slot 2 becomes (with Autoscale). |
|   ↳ Stop | number | -100000 … 100000 | 100 | Stops. |
| Key Data Src.3 | text |  |  | The shared-memory key the numbers of slot 3 are read from. |
| Key Data Dest.3 | text |  |  | The shared-memory key the mapped numbers of slot 3 are written to. |
| Scale | number | -1000 … 1000 | 1 | A scale factor. |
| Offset | number | -100000 … 100000 | 0 | An offset. |
| Autoscale | on/off |  | off | Stretch the numbers of slot 3 so that the smallest becomes Start and the largest Stop (Scale and Offset are then not used). |
|   ↳ Start | number | -100000 … 100000 | 0 | The value the smallest number of slot 3 becomes (with Autoscale). |
|   ↳ Stop | number | -100000 … 100000 | 100 | Stops. |
| Key Data Src.4 | text |  |  | The shared-memory key the numbers of slot 4 are read from. |
| Key Data Dest.4 | text |  |  | The shared-memory key the mapped numbers of slot 4 are written to. |
| Scale | number | -1000 … 1000 | 1 | A scale factor. |
| Offset | number | -100000 … 100000 | 0 | An offset. |
| Autoscale | on/off |  | off | Stretch the numbers of slot 4 so that the smallest becomes Start and the largest Stop (Scale and Offset are then not used). |
|   ↳ Start | number | -100000 … 100000 | 0 | The value the smallest number of slot 4 becomes (with Autoscale). |
|   ↳ Stop | number | -100000 … 100000 | 100 | Stops. |
| Key Data Src.5 | text |  |  | Kept for scene compatibility; has no effect. |
| Key Data Dest.5 | text |  |  | Kept for scene compatibility; has no effect. |
| Scale | number | -1000 … 1000 | 1 | A scale factor. |
| Offset | number | -100000 … 100000 | 0 | An offset. |
| Autoscale | on/off |  | off | Kept for scene compatibility; has no effect. |
|   ↳ Start | number | -100000 … 100000 | 0 | Kept for scene compatibility; has no effect. |
|   ↳ Stop | number | -100000 … 100000 | 100 | Stops. |
| Resend Data | button |  |  | Maps and writes all the slots again now. |

#### Data Import {#plugin-dataimport}

Class `DataImport` · category VisualDataTools · Legacy and Modern.

Imports values from a spreadsheet or database file into shared memory.

*In OBC:* Stored only: the files are not read.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| File | file |  |  | The spreadsheet or database file to read. |
| Table / Sheet | text |  |  | The name of the sheet or table to read. |
| Column(,Col...) | text |  |  | The names of the columns to read, separated by commas. |
| Area Input | text |  |  | The name of a named area of the spreadsheet, to read only that area. |
| Column Input | text |  |  | The column to read. |
| Row Input | text |  |  | The row to read. |
| Data Delim. | text |  |  | The character between the values of the data. |
| Column Delim. | text |  |  | The text put between the columns of a row. |
| Shared Mem. | choice | Scene, Global, Distributed, Inactive | Inactive | Which shared memory the data is read from (Scene, Global or Distributed); Inactive: the Data field. |
| Key | text |  | "default\_key" | The shared-memory key the result is written to. |
|   ↳ GetIt | button |  |  | Reads the file, writes the result to the key and shows it below. |
| (text box) | text (several lines) |  |  | The text read, for viewing. |

#### Data Label {#plugin-datalabel}

Class `DataLabel` · category VisualDataTools · Legacy and Modern.

Data values as the texts and positions of labels (for charts).

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Shared Mem. | choice | Scene, Global, Distributed, Inactive | Inactive | Which shared memory the data is read from (Scene, Global or Distributed); Inactive: the Data field. |
| Key Data | text |  | "Data" | The shared-memory key of the data. |
| Transfer Mode | choice | String, Array | String | How the values come in shared memory: as one delimited string or as an array. |
| Data | text |  |  | The data values, separated by Data Delim. |
| Data Delim. | text |  | "," | The character between the values of the data. |
| Label Type | choice | Numeric, Alphabetic | Numeric | Numeric: the values are written as numbers with prefix, decimals and unit; Alphabetic: each item is written as it is. |
| Data Fit | on/off |  | off | Fit the values into the chart (instead of Scale and Offset). |
|   ↳ Data Scale | number | -100000 … 100000 | 1 | Multiplies the values. |
|   ↳ Data Offset | number | -100000 … 100000 | 0 | Added to the values. |
|   ↳ Data Auto Scale | on/off |  | off | Scale the values automatically to their range. |
|   ↳ Data Fit Size | choice | Total, Current | Total | Fit the values to the total size or to the current, animated size; the same when the data does not animate. |
|   ↳ Data Detect Limits | on/off |  | off | Take the limits of the values from the data. |
|   ↳ Data Threshold | number | 0 … 100000 | 0 | The value the chart starts from (the zero line). |
|   ↳ Data Start | number | -100000 … 100000 | 0 | The first value of the range shown. |
|   ↳ Data Stop | number | -100000 … 100000 | 100 | The last value of the range shown. |
| Nice Numbers | on/off |  | off | Round each value to a nice number (1, 2 or 5 times a power of ten). |
| Remove Multiples | on/off |  | off | Leave out values that appear more than once (the first is kept). |
| Sort | choice | Off, Ascending, Descending | Off | Off: the values in the order given; Ascending: smallest first; Descending: largest first. |
| Draw Zero | on/off |  | on | Write zero values too; off: a zero value gives an empty label. |
| Decimals | integer | 0 … 100 | 2 | The number of decimals of the labels. |
| Custom Decimal Symbol | on/off |  | off | Use the Decimal Symbol instead of a dot in the labels. |
| Decimal Symbol | text |  | "." | The decimal separator of the data. |
| Prefix | text |  |  | Text put before the value. |
| Suffix | text |  |  | Text put after the value. |
| Horizontal Alignment | choice | Left, Center, Right | Left | Where the shape is put horizontally relative to the container's origin. |
| PosX | choice | Off, Range, Data | Off | How the labels are placed on X. Off: not moved; Range: spread evenly over DistanceX from OffsetX; Data: at OffsetX plus the value. |
|   ↳ OffsetX | number | -100000 … 100000 | 0 | Where the labels start on X. |
|   ↳ DistanceX | number | -100000 … 100000 | 100 | The distance on X from the first to the last label (Range). |
| PosY | choice | Off, Range, Data | Off | How the labels are placed on Y. Off: not moved; Range: spread evenly over DistanceY from OffsetY; Data: at OffsetY plus the value. |
|   ↳ OffsetY | number | -100000 … 100000 | 0 | Where the labels start on Y. |
|   ↳ DistanceY | number | -100000 … 100000 | 100 | The distance on Y from the first to the last label (Range). |
| PosZ | choice | Off, Range, Data | Off | How the labels are placed on Z. Off: not moved; Range: spread evenly over DistanceZ from OffsetZ; Data: at OffsetZ plus the value. |
|   ↳ OffsetZ | number | -100000 … 100000 | 0 | Where the labels start on Z. |
|   ↳ DistanceZ | number | -100000 … 100000 | 100 | The distance on Z from the first to the last label (Range). |
| Copy Container | on/off |  | off | Make the missing labels as copies of the first child when there are more values than children. |
| Use Alpha | on/off |  | off | Set the alpha of the labels to Alpha max. (faded in with Animate Values). |
| Use Scaling | on/off |  | off | Set the scaling of the labels to Scaling max. (grown with Animate Values). |
| Animate Values | on/off |  | off | Count the labels up one after the other as Total Length runs from 0 to 100. |
|   ↳ Relative Length | on/off |  | off | Lengths in percent of the chart instead of absolute. |
|   ↳ Const. Speed | on/off |  | off | Animate at a constant speed. |
|   ↳ Total Length\[%\] | number | 0 … 100000 | 100 | How far the label animation has run, in percent (animate it). |
|   ↳ Alpha max. | number | 0 … 100 | 100 | The alpha of a fully shown label (Use Alpha). |
|   ↳ Scaling max. | number | 0 … 100 | 1 | The scaling of a fully shown label (Use Scaling). |

#### Data Storage {#plugin-datastorage}

Class `DataStorage` · category VisualDataTools · Legacy and Modern.

Writes texts into shared memory under keys.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Shared Mem. | choice | Scene, Global, Distributed, Inactive | Inactive | Which shared memory the data is read from (Scene, Global or Distributed); Inactive: the Data field. |
| Key Data1 … Key Data5 | text |  | "Data1" | The shared-memory key of the data. |
| Data1 … Data5 | text |  |  | The data values, separated by Data Delim. |
| Resend Data | button |  |  | Writes all the keys to shared memory again now. |

#### Line Stack {#plugin-linestackmgr}

Class `LineStackMgr` · category VisualDataTools · Legacy and Modern.

Stacks the Line Chart geometries of its children and shares their scaling.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Initialize stacked chart | button |  |  | Reads the charts below again and stacks them. |
| Stack Gap | number | 0 … 100000 | 0 | The space between the stacked charts. |
| DataX Fit | on/off |  | off | Fit the X values into the chart (instead of Scale and Offset). |
|   ↳ DataX Scale | number | -100000 … 100000 | 1 | Multiplies the X values. |
|   ↳ DataX Offset | number | -100000 … 100000 | 0 | Added to the X values. |
|   ↳ DataX Auto Scale | on/off |  | off | Scale the X values automatically to their range. |
|   ↳ DataX Fit Size | choice | Total, Current | Total | Fit the X values to the total size or to the current, animated size; the same when the data does not animate. |
|   ↳ DataX Detect Limits | on/off |  | off | Take the limits of the X values from the data. |
|   ↳ DataX Threshold | number | 0 … 100000 | 0 | The X value the chart starts from (the zero line). |
|   ↳ DataX Start | number | -100000 … 100000 | 0 | The first X value of the range shown. |
|   ↳ DataX Stop | number | -100000 … 100000 | 100 | The last X value of the range shown. |
| DataY Fit | on/off |  | off | Fit the Y values into the chart (instead of Scale and Offset). |
|   ↳ DataY Scale | number | 0 … 100000 | 1 | Multiplies the Y values. |
|   ↳ DataY Offset | number | 0 … 100000 | 0 | Added to the Y values. |
|   ↳ DataY AutoScale | on/off |  | off | Scale the Y values automatically to their range. |
|   ↳ DataY Stop | number | 0 … 100000 | 100 | The last Y value of the range shown. |
| Value Animation | choice | Disable, Timer, Director | Disable | Animate the values to their new size. |
|   ↳ Animation Mode | choice | Concurrent, Left to Right, Right to Left | Concurrent | How the chart animates to new data. |
|   ↳ Balance Speed | on/off |  | on | Animate all values in the same time instead of at the same speed. |
|   ↳ Duration\[sec.\] | number | 0.1 … 60 | 1.5 | How long the animation of a data change takes, in seconds. |
| Data Nodes Animation | choice | Disable, Timer | Disable | Animate the data points one after the other. |
|   ↳ Duration\[sec.\] | number | 0.1 … 60 | 1.5 | How long the animation of a data change takes, in seconds. |
| Horizontal Alignment | choice | Left, Center, Right | Left | Where the shape is put horizontally relative to the container's origin. |
| Line Type | choice | Linear, Spline, Constrained Spline | Linear | The shape of the line of every stacked chart. Linear: straight lines between the values; Spline and Constrained Spline: a smooth curve. |
| Width Mode | choice | Total, Single Line | Total | Total: Width is the width of the whole chart; Single Line: Width is the distance between two values. Set on every stacked chart. |
| Width | number | 0 … 100000 | 50 | The thickness of the line of every stacked chart. |
|   ↳ Tesselation Width | integer | 0 … 500 | 30 | How many pieces the smooth curve of every stacked chart is made of (Spline types). |
| Thickness | number | 0 … 100000 | 10 | The thickness of the line of every stacked chart. |
| Depth | number | 0 … 100000 | 0 | The depth. |
| Tesselation Thickness | integer | 0 … 100 | 0 | Kept for scene compatibility; has no effect. |
| Tesselation Depth | integer | 0 … 100 | 0 | Kept for scene compatibility; has no effect. |
| Const. Thickness | on/off |  | off | Keep the lines equally thick at the corners (unless Miter is on); set on every stacked chart. |
|   ↳ Miter | on/off |  | off | With Const. Thickness, use the plain corner joins instead of the constant-thickness ones; set on every stacked chart. |
| Selection | choice | Relative, Absolute, ID | Relative | Which values the settings below apply to. |
| Const. Speed | on/off |  | on | Animate at a constant speed. |
| Start\[%, abs, \#\] | number | 0 … 100000 | 0 | Where the drawn part of every stacked line begins, in percent, x units or value number, as set by Selection. |
| Stop\[%, abs, \#\] | number | 0 … 100000 | 100 | Where the drawn part of every stacked line ends, in percent, x units or value number, as set by Selection. |
| Reposition Start | on/off |  | off | Where a new animation starts from. |

## Scene plugins {#plugins-scene}

Scene plugins belong to the whole scene, not to one container (a background image, the scene's data fields, presets). They are listed under *Scene* in the Plugins panel; scenes that have them keep and run them.

Categories: [Control](#plugins-scene-control) (1), [Data](#plugins-scene-data) (3), [Default](#plugins-scene-default) (1), [Image](#plugins-scene-image) (1), [RealFX](#plugins-scene-realfx) (1), [Tools](#plugins-scene-tools) (1).

### Control {#plugins-scene-control}

#### Presets {#plugin-presets}

Class `Presets` · category Control · Legacy and Modern.

Scene plugin: named presets of the scene's directors.

*In OBC:* Approximation: Take and Cut only change the current preset; its directors are not run.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Show advanced | on/off |  | off | Show the advanced parameters. |
| Aspect ratio | number | ≥ 0 | 0 | Kept for scene compatibility; has no effect. |
| Update aspect ratio | button |  |  | Kept for scene compatibility; has no effect. |
| Current preset | text |  |  | The name of the preset taken last. |
| Command in | text |  |  | A command for the presets. LIST: gives the preset names; TAKE or CUT followed by a name: takes that preset. |
| Command result | text |  |  | The answer to the last command in Command in. |
| Command error | text |  |  | The error of the last command in Command in, if any. |
| Add superchannel | button |  |  | Kept for scene compatibility; has no effect. |
| Preset name | text |  |  | The name of the preset made by Add preset. |
| No layout transitions (new preset) | on/off |  | off | Make the new preset without transitions to and from the other presets. |
| Add preset | button |  |  | Adds a preset named Preset name, with the transitions to and from the other presets. |
| Preset | choice (list) |  | 0 | The preset that Remove preset acts on. |
| Discard changes | button |  |  | Kept for scene compatibility; has no effect. |
| Apply changes | button |  |  | Kept for scene compatibility; has no effect. |
| Remove preset | button |  |  | Removes the chosen preset and its transitions. |

### Data {#plugins-scene-data}

#### Data Clock {#plugin-dataclock}

Class `DataClock` · category Data · Legacy and Modern.

Scene plugin: the host's clock as data fields (hours, minutes, seconds, …).

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Leading Zero on All (HOURS, MINS, SECS) | on/off |  | on | Write HOURS, MINS and SECS with two digits (07). |
| Leading Zero on MINS, SECS | on/off |  | off | Write MINS and SECS with two digits (07). |

#### Data Material Table {#plugin-datamaterialtable}

Class `DataMaterialTable` · category Data · Legacy and Modern.

Scene plugin: the material rows that Data Material Index chooses from.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Field Name | text |  |  | The DataPool field the plugin reads. |
| Notify Only On Change | on/off |  | off | React only when the field's value changes, not on every assignment. |
| Use Other Container | on/off |  | off | Act on another container instead of this one. |
|   ↳ Which | choice | PARENT, GrPARENT, GrGrPARENT, REMOTE | PARENT | Which other container: the parent, a child, … (with Use Other Container). |
|       ↳ Remote Container | container |  |  | The other container (with Use Other Container). |
| Use Conversion Table | on/off |  | off | Map the value through a conversion table first. |
|   ↳ Conversion Table Name | text |  |  | The conversion table (OBC does not read conversion table files). |
| Save Table to   File | button |  |  | Kept for scene compatibility; has no effect. |
| Load Table from File | button |  |  | Kept for scene compatibility; has no effect. |
| Table File Name | file |  | ".\\MaterialTable.dmt" | Kept for scene compatibility; has no effect. |
| Auto Load Table File | on/off |  | off | Kept for scene compatibility; has no effect. |
| Per Scene Table | on/off |  | off | Give this scene its own table; off: one table is shared by all scenes. |
| Index | integer | 0 … 255 | 0 | The row shown and edited by the settings below (0 … 255). |
| Enlighted | on/off |  | on | Whether the material of the row is lit. |
| Ambient | color |  | #FFFFFF | The ambient colour of the row. |
| Diffuse | color |  | #FFFFFF | The diffuse colour of the row. |
| Specular | color |  | #FFFFFF | The specular colour of the row. |
| Emission | color |  | #FFFFFF | The emission colour of the row. |
| Shininess | number | 0 … 1 | 0.2 | The shininess of the row (0 … 1). |
| Copy from container | container |  |  | Copies the material of this container into the current row. |

#### Data Pool {#plugin-datapool}

Class `DataPool` · category Data · Legacy and Modern.

Scene plugin: the front end of the scene's data fields: requests, outputs, copies and links between fields.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| (text box) | text (several lines) |  |  | Assignments to data fields (name=value;); setting it writes the fields and notifies their readers. |
| DataRequest | text |  |  | The names of the fields to read, separated by semicolons; their values appear in DataOutput. |
| DataOutput | text |  |  | The values of the requested fields, one name=value; line per field. |
| DataCopy | text |  |  | Copies of fields, as target=source; items separated by semicolons. |
| DataLink | text |  |  | Links between fields, as source-\>target; items: the target takes the source's value. |
| DataClear | text |  |  | The names of the fields to empty, separated by semicolons. |
|     ↳ Dump | button |  |  | Kept for scene compatibility; has no effect. |
|   ↳ Dump Spec | button |  |  | Kept for scene compatibility; has no effect. |
|   ↳ Initialize | button |  |  | Reads the current state again and recomputes. |
|   ↳ Clear | button |  |  | Clears it. |
| Execute Copy | button |  |  | Runs the copies of DataCopy now. |
| Execute Link | button |  |  | Runs the links of DataLink now. |
| Reload Configuration Files | button |  |  | Kept for scene compatibility; has no effect. |
| Copy Automatically | on/off |  | off | Run the copies of DataCopy after every assignment through Data. |
| Link Automatically | on/off |  | off | Run the links of DataLink after every assignment through Data, for the fields assigned. |
| Update DataPool On Load | on/off |  | off | Write the assignments of Data to the fields when the scene loads. |
| Enable UDP | on/off |  | off | Kept for scene compatibility; has no effect. |
| Show UDP Messages | on/off |  | off | Kept for scene compatibility; has no effect. |
| UDP Port | integer | 7100 … 9000 | 7124 | Kept for scene compatibility; has no effect. |
| Enable Multicast | on/off |  | off | Kept for scene compatibility; has no effect. |
| Show Multicast Messages | on/off |  | off | Kept for scene compatibility; has no effect. |
| Multicast Port | integer | 1000 … 10000 | 7500 | Kept for scene compatibility; has no effect. |
| Multicast Address | text |  | "230.1.1.1" | Kept for scene compatibility; has no effect. |
| Track DP\_COMMAND in Scene SHM | on/off |  | on | Kept for scene compatibility; has no effect. |
| Track DP\_COMMAND in Global SHM | on/off |  | off | Kept for scene compatibility; has no effect. |
| Track DP\_COMMAND in Distributed SHM | on/off |  | off | Kept for scene compatibility; has no effect. |
| Reload Conversion Tables | button |  |  | Kept for scene compatibility; has no effect. |

### Default {#plugins-scene-default}

#### Background {#plugin-backgroundimage}

Class `BackgroundImage` · category Default · Legacy.

A scene plugin that draws an image behind the whole scene.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Image | image |  |  | The image. |
| Key | on/off |  | on | Include the image in the key signal. |

### Image {#plugins-scene-image}

#### Background {#plugin-backgroundclip}

Class `BackGroundClip` · category Image · Legacy and Modern.

A scene plugin that plays an image sequence behind the scene.

*In OBC:* Stored only: OBC has no image-sequence loader; nothing is loaded or played.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Image | file |  |  | The image. |
| Play Mode | choice | Once, Loop, Swing | Once | How the sequence plays. Once: to the end and stops; Loop: over and over; Swing: forwards and backwards. |
| Reverse | on/off |  | off | Run backwards. |
| Play speed | number | 1 … 10000 | 100 | The play speed, in percent of normal. |
| Advanced | on/off |  | off | Show the advanced parameters. |
| Stand Alone Image | on/off |  | off | Treat the file as one image, not as part of a sequence. |
| First Image | integer | 0 … 10000 | 0 | The number of the first image loaded. |
| Nof Images | integer | 0 … 10000 | 0 | How many images are loaded (0: all). |
| Crop | on/off |  | off | Cut the images down to Left, Right, Bottom and Top. |
| Left (%) | number | 0 … 100 | 0 | The left edge of the part kept, in percent of the image width. |
| Right(%) | number | 0 … 100 | 100 | The right edge of the part kept, in percent of the image width. |
| Bottom (%) | number | 0 … 100 | 0 | The bottom edge of the part kept, in percent of the image height. |
| Top (%) | number | 0 … 100 | 100 | The top edge of the part kept, in percent of the image height. |
| Scale By | on/off |  | off | Scale the images by Scale (%) when they are loaded. |
| Scale (%) | number | 1 … 1000 | 100 | How much the images are scaled when loaded, in percent. |
| Keep Under | choice | No, 64, 128, 256, 512, 1024 | No | Scale the images down so they are no larger than this many pixels (No: keep their size). |
| Base Path | text |  |  | The folder the image sequence is loaded from. |
| Format | choice | Image, Alpha, luminance, l-Alpha, Rgb, Rgba | Image | How the value is read (one number, a vector, …). |
| Weather | on/off |  | off | Take the images from an external weather source. |
| Play | button |  |  | Starts playing. |
| Stop | button |  |  | Stops. |
| Reinitialize | button |  |  | Loads again. |

### RealFX {#plugins-scene-realfx}

#### Collision Mgr. {#plugin-rfxcollisionmanager}

Class `RFxCollisionManager` · category RealFX · Legacy and Modern (acts in Legacy scenes only).

Collision Mgr.: the scene's list of collision obstacles for the RealFX particles. Add it with the scene plugins; adding a Collider Source does not add it.

*In OBC:* Stored only: kept with the scene; OBC finds the obstacles without it.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Spheres | integer | -1000 … 1000 | 0 | Kept for scene compatibility; has no effect. |
| Boxes | integer | -1000 … 1000 | 0 | Kept for scene compatibility; has no effect. |

### Tools {#plugins-scene-tools}

#### LOD Manager {#plugin-lodmanager}

Class `LODManager` · category Tools · Legacy and Modern.

Scene plugin: the reference zoom and scale for the LOD plugins.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Reference Zoom | number | 1 … 179 | 45 | The camera zoom at which the distances of the LOD plugins apply as set; other zooms scale them. |
| Reference Width | number | 1 … 2000 | 720 | Kept for scene compatibility; has no effect. |
| Reference Height | number | 1 … 2000 | 576 | Kept for scene compatibility; has no effect. |
| Range Scale | number | 0 … 100 | 1 | Scales the camera distance measured by every LOD plugin in the scene (above 1: the simpler levels come sooner). |

## Shader plugins {#plugins-shader}

Shader plugins change how a container is drawn, pixel by pixel. They are classic shaders of the Legacy pipeline: the Plugins panel lists them in Legacy scenes only (Multi Texture in both). They are listed under *Shader* in the Plugins panel.

Categories: [Effect](#plugins-shader-effect) (5), [Filter](#plugins-shader-filter) (6), [Material](#plugins-shader-material) (6), [RealFX](#plugins-shader-realfx) (3), [Texture](#plugins-shader-texture) (3).

### Effect {#plugins-shader-effect}

#### Chroma Key {#plugin-chromakeyer}

Class `ChromaKeyer` · category Effect · Legacy.

Keys a colour out of a video texture, making it transparent.

*In OBC:* Approximation: the keying settings are not applied; only Blend and Invert act.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Feedback Mode | integer | 0 … 1 | 0 | Kept for scene compatibility; has no effect. |
| Video | choice | Live1, Live2, Live3, Live4, Stream1, Stream2 | Live1 | Kept for scene compatibility; has no effect. |
| Blend | number | 0 … 100 | 50 | How strongly the result is mixed in. |
| Fit | choice | Screen, Object | Screen | Kept for scene compatibility; has no effect. |
| Invert | on/off |  | off | Invert the result. |
| Method2 | on/off |  | on | Kept for scene compatibility; has no effect. |
| Sampling Filter | choice | Nearest, 1D-Filter, 2D-Filter | Nearest | Kept for scene compatibility; has no effect. |
| Soft1 | on/off |  | off | Kept for scene compatibility; has no effect. |
| Soft2 | on/off |  | off | Kept for scene compatibility; has no effect. |
| Luminance | number | -1 … 2 | 0.5 | Kept for scene compatibility; has no effect. |
| U-Color: | number | 0 … 1 | 0.7 | Kept for scene compatibility; has no effect. |
| V-Color: | number | 0 … 1 | 0.3 | Kept for scene compatibility; has no effect. |
| UVDiameter | number | 0.01 … 0.2 | 0.05 | Kept for scene compatibility; has no effect. |
| UVGradient | number | 0.01 … 1 | 0.2 | Kept for scene compatibility; has no effect. |
| UVScale | number | 0 … 100 | 1 | Kept for scene compatibility; has no effect. |
| UVRangeCheck | on/off |  | off | Kept for scene compatibility; has no effect. |
| URangeMin | number | 0 … 1 | 0 | Kept for scene compatibility; has no effect. |
| URangeMax | number | 0 … 1 | 1 | Kept for scene compatibility; has no effect. |
| VRangeMin | number | 0 … 1 | 0 | Kept for scene compatibility; has no effect. |
| VRangeMax | number | 0 … 1 | 1 | Kept for scene compatibility; has no effect. |
| SampleTrustiness\[%\] | number | 0 … 100 | 0 | Kept for scene compatibility; has no effect. |
| HueAngle | number | -180 … 180 | 0 | Kept for scene compatibility; has no effect. |
| OpeningAngle | number | 1 … 90 | 10 | Kept for scene compatibility; has no effect. |
| KeyGain | number | 1 … 10 | 1 | Kept for scene compatibility; has no effect. |
| SatMin | number | 0 … 1 | 0 | Kept for scene compatibility; has no effect. |
| SatMinGrad | number | 0.01 … 1 | 0.1 | Kept for scene compatibility; has no effect. |
| SatMax | number | 0 … 1 | 1 | Kept for scene compatibility; has no effect. |
| SatMaxGrad | number | 0.01 … 1 | 0.1 | Kept for scene compatibility; has no effect. |
| LumMin | number | 0 … 1 | 0.15 | Kept for scene compatibility; has no effect. |
| LumMinGrad | number | 0.01 … 1 | 0.1 | Kept for scene compatibility; has no effect. |
| LumMax | number | 0 … 1 | 0.15 | Kept for scene compatibility; has no effect. |
| LumMaxGrad | number | 0.01 … 1 | 0.1 | Kept for scene compatibility; has no effect. |
| Pos. X | integer | 0 … 999999 | 0 | Kept for scene compatibility; has no effect. |
| Pos. Y | integer | 0 … 999999 | 0 | Kept for scene compatibility; has no effect. |
| Width | integer | 0 … 999999 | 10 | The width. |
| Height | integer | 0 … 999999 | 10 | The height. |
| SampleAtPos | on/off |  | off | Kept for scene compatibility; has no effect. |
| SendID | on/off |  | on | Kept for scene compatibility; has no effect. |
| Sample Now | button |  |  | Kept for scene compatibility; has no effect. |
| Get Sample | button |  |  | Kept for scene compatibility; has no effect. |
| Send Feedback | button |  |  | Kept for scene compatibility; has no effect. |

#### Frame Mask {#plugin-framemask}

Class `FrameMask` · category Effect · Legacy.

Fades the edges of the frame (left, right, top, bottom) softly to transparent.

*In OBC:* Approximation: a custom aspect box is modelled; tracking is not followed.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Left Edge | number | 0 … 200 | 5 | Where the fade at the left side ends, in percent of the width from that side. |
| Left Gradient | number | 0 … 100 | 5 | How wide the soft fade at the left side is (0: a hard edge). |
| Right Edge | number | 0 … 200 | 5 | Where the fade at the right side ends, in percent of the width from that side. |
| Right Gradient | number | 0 … 100 | 5 | How wide the soft fade at the right side is (0: a hard edge). |
| Top Edge | number | 0 … 200 | 5 | Where the fade at the top ends, in percent of the height from that side. |
| Top Gradient | number | 0 … 100 | 5 | How wide the soft fade at the top is (0: a hard edge). |
| Bottom Edge | number | 0 … 200 | 5 | Where the fade at the bottom ends, in percent of the height from that side. |
| Bottom Gradient | number | 0 … 100 | 5 | How wide the soft fade at the bottom is (0: a hard edge). |
| Aspect Ratio | choice | Off, Custom, 16:9, 4:3 | Off | The area the edges are measured in. Off and 16:9: the whole frame; 4:3: a centred 4:3 box; Custom: a centred box of the Custom aspect. Outside the box nothing is drawn. |
| Custom | number | 0 … 100 | 1 | The width-to-height ratio of the box (Aspect Ratio Custom). |
| Tracking | container |  |  | Follow a container on the screen. |
|   ↳ Left Edge | number | 0 … 200 | 5 | Kept for scene compatibility; has no effect. |
|   ↳ Right Edge | number | 0 … 200 | 5 | Kept for scene compatibility; has no effect. |
|   ↳ Top Edge | number | 0 … 200 | 5 | Kept for scene compatibility; has no effect. |
|   ↳ Bottom Edge | number | 0 … 200 | 5 | Kept for scene compatibility; has no effect. |

#### Image Mask {#plugin-imagemask}

Class `ImageMask` · category Effect · Legacy.

Uses an image as an alpha mask.

*In OBC:* Approximation: the mask aspect and soft mask settings are ignored.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Image | image |  |  | The image. |
| Blend | number | 0 … 100 | 50 | How strongly the result is mixed in. |
| Position X % | number | -9999999 … 9999999 | 0 | The position, X. |
| Position Y % | number | -9999999 … 9999999 | 0 | The position, Y. |
| Scale X % | number | 0 … 9999999 | 100 | The width of the mask image, in percent. |
| Scale Y % | number | 0 … 9999999 | 100 | The height of the mask image, in percent. |
| Fit | choice | Screen, Object | Screen | What the mask is stretched over. Screen: the whole frame; Object: the object, by its texture coordinates. |
| Wrap | choice | Repeat, Clamp | Repeat | How the image repeats outside its area. |
| Mask Aspect | choice | Screen, Mask | Screen | Kept for scene compatibility; has no effect. |
| Invert | on/off |  | off | Invert the result. |
| Alpha Only | on/off |  | off | Take the mask from the image's alpha; off takes it from the image's brightness. |
| Soft Mask | on/off |  | off | Kept for scene compatibility; has no effect. |

#### LED Panel {#plugin-ledpanel}

Class `LEDPanel` · category Effect · Legacy.

Draws the texture as the dots of an LED panel.

*In OBC:* Approximation: modelled from the documentation.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Pixel Size | integer | 0 … 100000 | 10 | The size of one dot; with the billboard size it sets how many dots there are. |
| Billboard Size X | integer | 0 … 100000 | 100 | The width of the panel; with Pixel Size it sets how many dots there are across. |
| Billboard Size Y | integer | 0 … 100000 | 100 | The height of the panel; with Pixel Size it sets how many dots there are up and down. |
| Tolerance | number | 0 … 100 | 0.1 | Kept for scene compatibility; has no effect. |
| Pixel Radius | number | 0 … 1 | 0.3 | The radius of a dot, as a part of its cell. |
| Luminance Steps | integer | 0 … 255 | 100 | How many brightness levels a dot can show. |
| Luminance Boost | number | 0 … 100 | 0 | Makes the dots brighter, in percent. |
| Color Boost | number | 0 … 1000 | 0 | Makes the colours of the dots stronger, in percent. |
| Noise | image |  |  | An image that picks which dots are burnt out; without it they are picked at random. |
| Wrap | choice | Repeat, Clamp | Repeat | How the image repeats outside its area. |
| Burnt Out Percent | number | 0 … 100 | 0 | How many of the dots are off, in percent. |
| Background Color | color |  | #191919 | The colour between the dots. |

#### SoftMask {#plugin-softmask}

Class `SoftMask` · category Effect · Legacy.

A soft-edged wipe of the alpha, for reveals.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Progress | number | -300 … 300 | 0 | How far the wipe has gone; animate it. |
| Rotation | number | 0 … 3600 | 0 | A rotation, in degrees. |
| Keep Aspect | on/off |  | on | Kept for scene compatibility; has no effect. |
| Center X | number | 0 … 100 | 50 | The centre, X. |
| Center Y | number | 0 … 100 | 50 | The centre, Y. |
| Gradient Width | number | 0 … 100 | 5 | The width of the soft edge. |
| Invert | on/off |  | off | Invert the result. |
| Mirror Gradient | on/off |  | off | Fade on both sides of the centre line, leaving a band visible. |
| Blank | number | 0 … 100 | 0 | Moves the soft edge further, leaving a wider fully visible part, in percent of the frame width. |
| Tracking | container |  |  | Follow a container on the screen. |

### Filter {#plugins-shader-filter}

#### Blend Image {#plugin-filterblendimage}

Class `FilterBlendImage` · category Filter · Legacy.

Blends an image over the drawing (multiply, add, …).

*In OBC:* Approximation: modelled from the documentation.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Image | image |  |  | The image. |
| Mode | list | Blend, Darken, Lighten, Multiply, Screen, Color Burn, Color Dodge, Overlay, Soft Light, Hard Light, Add, Subtract, … (16) | Blend | How the shape is drawn. |
| Multiply Alpha | on/off |  | on | Blend the image only where it is opaque, by its own alpha. |
| Blend | number | 0 … 100 | 50 | How strongly the result is mixed in. |
| Position X % | number | -9999999 … 9999999 | 0 | The position, X. |
| Position Y % | number | -9999999 … 9999999 | 0 | The position, Y. |
| Scale X % | number | 0 … 9999999 | 100 | The width of the blended image, in percent. |
| Scale Y % | number | 0 … 9999999 | 100 | The height of the blended image, in percent. |
| Wrap | choice | Repeat, Clamp | Repeat | How the image repeats outside its area. |

#### Blur {#plugin-filterblur}

Class `FilterBlur` · category Filter · Legacy.

Blurs the texture.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Quality | choice | Low, Normal, High | Low | The number of samples: higher is smoother and slower. |
| Range | number | 0 … 100 | 25 | How far the blur reaches; 0 leaves the texture sharp. |

#### Color Balance {#plugin-filtercolorbalance}

Class `FilterColorBalance` · category Filter · Legacy.

Changes brightness, contrast, saturation and hue.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Brightness | number | 0 … 1000 | 100 | The brightness of the texture, in percent (100: unchanged). |
| Contrast | number | -1000 … 1000 | 100 | The contrast of the texture, in percent (100: unchanged; negative values invert it). |
| Saturation | number | -1000 … 1000 | 100 | The colour strength of the texture, in percent (100: unchanged; 0: grey). |
| Hue | number | 0 … 360 | 0 | Turns the colours of the texture around the colour wheel, in degrees. |

#### Radial Blur {#plugin-filterradialblur}

Class `FilterRadialBlur` · category Filter · Legacy.

Blurs the texture towards a centre.

*In OBC:* Approximation: modelled from the documentation.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Quality | choice | Low, Normal, High, Very High | Low | The number of samples: higher is smoother and slower. |
| Center X | number | -100 … 100 | 0 | The centre, X. |
| Center Y | number | -100 … 100 | 0 | The centre, Y. |
| Inner Range | number | 0 … 100 | 25 | The radius around the centre that stays sharp; the blur starts outside it. |
| Scale | number | 0 … 50 | 10 | A scale factor. |

#### Sepia {#plugin-filtersepia}

Class `FilterSepia` · category Filter · Legacy.

Turns the colours into two tones (sepia by default).

*In OBC:* Approximation: modelled from the documentation.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Desaturation | number | 0 … 100 | 50 | How much of the two-tone colour replaces the original colour, in percent. |
| Tone | number | 0 … 100 | 100 | How much the grey levels are tinted between Dark Color and Light Color, in percent. |
| Light Color | color |  | #FFE680 | The colour of the bright parts. |
| Dark Color | color |  | #330200 | The colour of the dark parts. |

#### Sharpen {#plugin-filtersharpen}

Class `FilterSharpen` · category Filter · Legacy.

Sharpens the texture.

*In OBC:* Approximation: modelled from the documentation.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Quality | choice | Low, Normal, High | Low | The number of samples: higher is smoother and slower. |
| Range | number | 0 … 100 | 25 | How wide the area compared for sharpening is; 0 leaves the texture unchanged. |
| Scale | number | 0 … 1000 | 100 | A scale factor. |

### Material {#plugins-shader-material}

#### Anisotropic Light {#plugin-anisotropiclight}

Class `AnisotropicLight` · category Material · Legacy.

Lighting with a brushed, stretched highlight (like brushed metal).

*In OBC:* Approximation: the lighting model is close to the original's, not identical.

No parameters.

#### BumpMap {#plugin-bumpmap}

Class `BumpMap` · category Material · Legacy.

Per-pixel lighting with a normal map, for surface detail.

*In OBC:* Approximation: the lighting model is close to the original's; parallax mapping is not drawn.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| NormalMap | image |  |  | The normal map image that gives the surface its detail. |
| HeightMap | image |  |  | Kept for scene compatibility; has no effect. |
| Light Source | integer | 1 … 8 | 1 | The number of the scene light that lights the surface. |
| Position X | number | -100000 … 1000000 | 0 | The position, X. |
| Position Y | number | -100000 … 1000000 | 0 | The position, Y. |
| Scale X | number | -100000 … 1000000 | 100 | A scale on X. |
| Scale Y | number | -100000 … 1000000 | 100 | A scale on Y. |
| Wrap | choice | Repeat, Clamp | Repeat | How the image repeats outside its area. |
| Toggle X | on/off |  | off | Flip the x direction of the normal map (bumps become dents across). |
| Toggle Y | on/off |  | off | Flip the y direction of the normal map (bumps become dents up and down). |
| Scale Height | number | -100000 … 100000 | 100 | Kept for scene compatibility; has no effect. |
| Parallax Mapping | on/off |  | off | Kept for scene compatibility; has no effect. |

#### Cartoon {#plugin-cartoon}

Class `Cartoon` · category Material · Legacy.

Cartoon (toon) shading in a few flat bands, with a silhouette line.

*In OBC:* Approximation: the edges and silhouette are close to the original's.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Shades | choice | 1, 2, 3, 4, 5, 6, 7, 8, 9, 10 | 5 | How many flat bands of light the surface is shaded in. |
| Edge Width | number | 0 … 100 | 10 | How soft the borders between the bands are, in percent of a band. |
| Siluette Width | number | 0 … 100 | 0 | How wide the silhouette line along the outline is. |
| Siluette Color | color |  | #000000 | The colour of the silhouette line. |
| Surface High | color |  | #FFFFFF | The colour of the brightest band. |
| Surface Low | color |  | #202020 | The colour of the darkest band and of the unlit side. |

#### Gooch {#plugin-gooch}

Class `Gooch` · category Material · Legacy.

Cool-to-warm (Gooch) shading, as in technical illustrations.

*In OBC:* Approximation: the standard Gooch weights.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Surface | color |  | #A0A0A0 | The base colour of the surface, mixed into both the cool and the warm side. |
| Cool | color |  | #A000A0 | The colour of the side turned away from the light. |
| Warm | color |  | #00A0A0 | The colour of the side facing the light. |
| Highlight | number | 0 … 100 | 50 | How tight the white highlight is (higher: a smaller spot). |
| Highlight Alpha | number | 0 … 100 | 100 | How strong the white highlight is, in percent. |
| Texture Alpha | number | 0 … 100 | 100 | How much the texture shows through the shading, in percent. |

#### Lighting {#plugin-lightingshader}

Class `LightingShader` · category Material · Legacy.

The Legacy lighting computed per pixel instead of per vertex.

*In OBC:* Approximation: the specular models are close to the original's.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Specular Type | choice | Static, Phong, Blinn, Lambert | Static | How the shine is computed. Static and Blinn: the Blinn highlight; Phong: the Phong highlight; Lambert: no shine. |

#### Simple BumpMap {#plugin-simplebumpmap}

Class `SimpleBumpMap` · category Material · Legacy.

Per-pixel lighting with a normal map (simpler than Bump Map).

*In OBC:* Approximation: the lighting model is close to the original's; parallax mapping is not drawn.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| NormalMap | image |  |  | The normal map image that gives the surface its detail. |
| HeightMap | image |  |  | Kept for scene compatibility; has no effect. |
| Light Source | integer | 1 … 8 | 1 | The number of the scene light that lights the surface. |
| Position X | number | -100000 … 1000000 | 0 | The position, X. |
| Position Y | number | -100000 … 1000000 | 0 | The position, Y. |
| Scale X | number | -100000 … 1000000 | 100 | A scale on X. |
| Scale Y | number | -100000 … 1000000 | 100 | A scale on Y. |
| Wrap | choice | Repeat, Clamp | Repeat | How the image repeats outside its area. |
| Toggle X | on/off |  | off | Flip the x direction of the normal map (bumps become dents across). |
| Toggle Y | on/off |  | off | Flip the y direction of the normal map (bumps become dents up and down). |
| Scale Height | number | -100000 … 100000 | 100 | Kept for scene compatibility; has no effect. |
| Parallax Mapping | on/off |  | off | Kept for scene compatibility; has no effect. |

### RealFX {#plugins-shader-realfx}

#### 2D Sphere {#plugin-rfx2dsphere}

Class `RFx2DSphere` · category RealFX · Legacy.

2D Sphere: draws each particle of an RFxSmoke as a small lit ball.

*In OBC:* Approximation: the shading is close to the original's.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Color Mode | choice | Material, Color, Color-Material | Color-Material | Material: the lit material colour. Color: the particle colour, lit. Color-Material: both multiplied. |
| Radius | number | 1 … 100 | 100 | The ball's size in percent of the sprite. |
| Blend | number (slider) | 0 … 100 | 0 | Mixes back towards the flat sprite, in percent. |

#### RFx Clouds {#plugin-rfxclouds}

Class `RFxClouds` · category RealFX · Legacy.

RFx Clouds: gives each particle of an RFxSmoke a soft, slowly changing cloud texture.

*In OBC:* Approximation: the texture is close to the original's.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Brightness | number | 0 … 10000 | 100 | The brightness of the clouds, in percent. |
| Turb Scale X | number | 1 … 10000 | 100 | The size of the cloud pattern across, in percent. |
| Turb Scale Y | number | 1 … 10000 | 100 | The size of the cloud pattern up and down, in percent. |
| Turb Speed | number | 0 … 10000 | 100 | How fast the pattern changes. |

#### RFx Flame {#plugin-rfxflame}

Class `RFxFlame` · category RealFX · Legacy.

RFx Flame: gives each particle of an RFxSmoke a flickering flame texture in the particle's colour.

*In OBC:* Approximation: the texture is close to the original's.

No parameters.

### Texture {#plugins-shader-texture}

#### Drop Shadow {#plugin-dropshadow}

Class `DropShadow` · category Texture · Legacy.

A flat shadow of the texture's alpha, offset in a direction.

*In OBC:* Approximation: modelled from the documentation.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Distance | number | 0 … 100 | 1 | How far the shadow is from the texture, in percent of the texture size. |
| Direction | number | -360 … 360 | 45 | The direction or order in which the effect runs. |
| Threshold | number | 0 … 100 | 50 | The limit at which it acts. |
| Soft Shadow | on/off |  | off | Give the shadow a soft edge. |
| Soft Distance | number | 0 … 1 | 0.5 | How wide the soft edge of the shadow is (Soft Shadow). |
| Color | color |  | #000000 | The colour. |

#### Emboss {#plugin-emboss}

Class `Emboss` · category Texture · Legacy.

A relief made from the texture.

*In OBC:* Approximation: modelled from the documentation.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Direction | choice | None, South-East, South-West, North-East, North-West | South-East | The direction or order in which the effect runs. |
| Emboss | number | 0 … 100 | 50 | How strong the relief is. |

#### Multi Texture {#plugin-multitextureblend}

Class `MultiTextureBlend` · category Texture · Legacy and Modern (acts in Legacy scenes only).

Mixes the textures of texture units 1 and 2 of a surface, both placed as unit 1's texture is; the result is multiplied with the material colour. The texture environments and units 3 and 4 are not used. With nothing on unit 2 the surface shows unit 1's texture unchanged, without the material colour.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Blend | number | 0 … 100 | 0 | 0 shows unit 2's texture, 100 unit 1's; values between mix the two. |

## Material plugins {#plugins-material}

Material plugins are the material of a container in the Modern pipeline: they draw the container in their own way, in place of its geometry. The Plugins panel lists them in Modern scenes only, under *Shader*; a container has at most one.

Categories: [Material](#plugins-material-material) (1).

### Material {#plugins-material-material}

#### Particle System {#plugin-particlesystem}

Class `ParticleSystem` · category Material · Modern.

Emits textured sprites (up to 65 536) from a sphere, a cube or a face, and moves them with gravity, wind, air resistance and turbulence. Over its life a particle changes its size, colour, alpha and sprite-sheet tile along the curves you draw. The container's own geometry is not drawn while the plugin is on.

The simulation runs at 50 steps a second from the last reset; the same Random seed gives the same particles. Scrubbing the timeline or rendering a clip simulates the frames in order, so a frame always shows the same picture. Scene icons show the first tenth of a second.

*In OBC:* The particles are simulated on the CPU (on several cores), not on the graphics card. The turbulence law and the exact spawn distribution are close to the original's, not measured.

| Parameter | Type | Range / values | Default | Meaning |
|------------------|---------|--------------|------------|-------------------------|
| Emission Rate | number | 0 … 10000000 | 40 | New particles per second (fractions allowed). |
| Number of Particles | choice | 0, 128, 256, 512, 1024, 2048, 4096, 8192, 16384, 32768, 65536 | 1024 | The particle limit; births beyond it are dropped until particles die. |
| Life Time | number | 0 … 10000000 | 3 | How long a particle lives, in seconds. |
| Life Time Spread | number | 0 … 10000000 | 0 | A random amount added to or taken from the life time. |
| Emitter Type | choice | Cube, Sphere, Face | Sphere | Where particles are born: in a cube, a sphere or on a face (the XZ plane). |
| Emitter Space | choice | Surface, All | All | Surface: on the emitter's surface only; All: anywhere inside it. |
| Radius | number | 0.1 … 10000000 | 25 | The sphere emitter's radius. |
| X | number | 0.1 … 10000000 | 25 | The cube's (or face's) size along x. |
| Y | number | 0.1 … 10000000 | 25 | The cube's size along y. |
| Z | number | 0.1 … 10000000 | 25 | The cube's (or face's) size along z. |
| Initial Speed | number | -1e06 … 1e06 | 50 | The speed at birth, along the emitter's direction. |
| Initial Speed Spread | number | 0 … 10000000 | 0 | A random amount added to or taken from the initial speed. |
| Initial Rot X | number | -1e06 … 1e06 | 0 | Turns the birth direction about the x axis, in degrees. |
| Initial Rot Z | number | -1e06 … 1e06 | 0 | Turns the birth direction about the z axis, in degrees. |
| Gravity | number | -1e06 … 1e06 | 0 | The downward acceleration, in units per second squared. |
| Turbulence X | number | -1e06 … 1e06 | 0 | Random changes of the speed along x. |
| Turbulence Y | number | -1e06 … 1e06 | 0 | Random changes of the speed along y. |
| Turbulence Z | number | -1e06 … 1e06 | 0 | Random changes of the speed along z. |
| Wind Force | number | -1e06 … 1e06 | 0 | A constant acceleration, upwards when both wind rotations are 0. |
| Wind Rot X | number | -1e06 … 1e06 | 0 | Turns the wind about the x axis, in degrees. |
| Wind Rot Z | number | -1e06 … 1e06 | 0 | Turns the wind about the z axis, in degrees. |
| Air Resistance | number | 0 … 100 | 0 | Drag: slows particles in proportion to their speed. |
| Azimuth Range | number | 0 … 360 | 360 | The sphere emitter's opening around the vertical axis, in degrees (360: all round). |
| Polar Range | number | 0 … 360 | 20 | The sphere emitter's opening from the vertical, in degrees (360: every direction). |
| Reference | choice | Local, World | World | World: born particles stay where they were born when the container moves; Local: they move with the container. |
| Billboard | choice | None, Particle | Particle | Particle: every sprite faces the camera; None: sprites lie in the container's XY plane. |
| Texture | image |  |  | The sprite image (one tile or a sprite sheet). |
| Is sRGB | on/off |  | on | The texture's colours are sRGB-encoded (most images are). |
| Pre-Multiply Alpha | on/off |  | off | The texture's colours are already multiplied by its alpha. |
| Texture horizontal Tiles | integer | 1 … 100 | 1 | The sprite sheet's columns. |
| Texture vertical Tiles | integer | 1 … 100 | 1 | The sprite sheet's rows. |
| Linear tile animation | on/off |  | on | Step through the tiles evenly over the life; off: follow the Tile Curve. |
| Tile Curve | text |  | "0.0 0.0 1.0 1.0" | The tile over the life (with Linear tile animation off): pairs of life (0 birth, 1 death) and position in the tiles (0 first, 1 last). |
| Tile Return Value | text |  |  | Kept for scene compatibility; has no effect. |
| Build Tile | button |  |  | Applies an edited Tile Curve. |
| Alpha Curve | text |  | "0.0 1.0 1.0 0.0" | The alpha over the life: pairs of life (0 birth, 1 death) and alpha (0 to 1). |
| Alpha Return Value | text |  |  | Kept for scene compatibility; has no effect. |
| Build Alpha | button |  |  | Applies an edited Alpha Curve. |
| Size Curve X | text |  | "0.0 0.33 1.0 1.0" | The width over the life: pairs of life (0 birth, 1 death) and a factor of Size Scale X. |
| Size Return Value X | text |  |  | Kept for scene compatibility; has no effect. |
| Size Scale X | number | 0 … 1000000000 | 30 | The sprite's width. |
| Size Spread X | number | 0 … 10000000 | 0 | A random amount added to or taken from the width. |
| Build Size X | button |  |  | Applies an edited Size Curve X. |
| Size Curve Y | text |  | "0.0 0.33 1.0 1.0" | The height over the life: pairs of life (0 birth, 1 death) and a factor of Size Scale Y. |
| Size Return Value Y | text |  |  | Kept for scene compatibility; has no effect. |
| Size Scale Y | number | 0 … 1000000000 | 30 | The sprite's height. |
| Size Spread Y | number | 0 … 10000000 | 0 | A random amount added to or taken from the height. |
| Build Size Y | button |  |  | Applies an edited Size Curve Y. |
| Color | text |  | "0.0 1.0 1.0 1.0 1.0 1.0 1.0 1.0" | The colour gradient over the life: groups of life (0 birth, 1 death) and red, green, blue (0 to 1). |
| Random seed | integer | 0 … 99999 | 0 | Different seeds give different particles; the same seed repeats them. |
| Burst Mode | on/off |  | off | Emit all particles (the limit) at once after a reset, then none. |
| Particle rotation speed (Z axis) | number | -10000000 … 10000000 | 0 | How fast each sprite turns, in degrees per second. |
| Particle rotation speed spread (Z axis) | number | 0 … 10000000 | 0 | A random amount added to or taken from the turning speed. |
| Sort Particles | on/off |  | on | Draw the far particles first; keep it on with transparent textures. |
| Pause Simulation | on/off |  | off | Stop the particles where they are. |
| Reset Simulation | button |  |  | Clear all particles and start again. |
| Enable alpha mask | on/off |  | off | Leave out the texture's pixels whose alpha is under the threshold. |
| Alpha mask threshold | number | 0 … 100 | 50 | The alpha under which pixels are left out, in percent. |

<!-- END GENERATED -->

## Writing plugins {#plugins-sdk}

Plugins of other vendors, and your own, are built with the plugin SDK: the
`integra-obc-sdk` package ([installation](#installation-sdk)). It holds:

* the C interface `obc/plugin.h` (C99) and a header-only C++ layer `obc/plugin.hpp`: a
  plugin declares its classes (geometry, container function, scene function or shader),
  their parameters with labels, defaults and ranges — from which OBC Editor generates the
  plugin's page — and the callbacks it implements (build a geometry, run every frame,
  adjust the drawing of its container, a shader stage in GLSL, react to a button …);
* the CMake package `OBCPluginSDK` with `obc_add_plugin()`, which builds the module and
  its **bundle**: a folder `<Name>.obcplugin` with `manifest.json`, the binary for each
  platform (`bin/linux-x86_64/<Name>.so`, `bin/windows-x86_64/<Name>.dll`,
  `bin/macos-…/<Name>.dylib`) and the icons;
* examples in `share/obc/sdk/examples` (a container function in C++ and in C, a geometry,
  shader stages), each a complete CMake project;
* **obc-plugin-check**, which checks bundles before they are shipped:

```
obc-plugin-check MyPlugin.obcplugin              # manifest, binary, exported symbols, dependencies
obc-plugin-check MyPlugin.obcplugin --load       # loads it and prints every class and parameter
obc-plugin-check MyPlugin.obcplugin --describe   # the same as JSON
```

A plugin module depends on nothing of OBC: it exports exactly three entry points and
links only the C library and the C++ runtime, so one build runs with every OBC version of
the same interface version (the `abi` of the manifest). Install the finished bundle as
described in [Installing third-party plugins](#editor-plugins-installing).
