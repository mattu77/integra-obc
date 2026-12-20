# Concepts {#concepts}

This chapter explains the ideas the rest of the manual builds on: what the four programs
do together, what a scene is made of, how it is animated, where its assets live and how a
renderer plays it out.

## The four programs and how they work together {#concepts-programs}

Integra OBC splits the work of a graphics system into four programs that talk to each
other over the network, so that each can run on the computer where it is needed:

| Program | Role | Talks to |
|---|---|---|
| **OBC Database** | Keeps the assets: scenes, images, fonts, materials, geometries, in folders, with users and rights. | Every other program (the Graphic Hub protocol, ports 19396 and 19397 by default). |
| **OBC Editor** | Builds scenes. It draws no picture of its own: every edit is a command to a renderer, and the picture in the editor is that renderer's. | One OBC Renderer (its editor port) and the database. |
| **OBC Renderer** | Draws scenes in real time and sends the picture to windows, displays and streams. | Takes commands on its *command port* (6100) and its editor port; loads scenes from the database. |
| **OBC Control** | The operator's panel: buttons (actions) that load scenes, start animations and change texts on one or more renderers. | Renderers (command port) and the database. |

A small setup runs everything on one computer: OBC Database as a service, OBC Editor
starting a renderer of its own. A studio setup has the database on a server, editors on
the designers' computers and one renderer per output on the playout machines, each driven
by OBC Control or by another control system that speaks the same commands.

The renderer OBC Editor starts by itself (from the menu, or with `--engine spawn`) runs in
*edit* mode and ends with the editor. A renderer on a playout machine runs in *on-air*
mode: it starts with the computer, shows its picture on the outputs and waits for
commands ([Edit and on-air modes](#renderer-modes)).

## Scenes, containers and the scene tree {#concepts-scenes}

A **scene** is one piece of graphics: a lower third, a full-screen table, a clock, a whole
virtual set. It is stored in the database as one asset and loaded by the renderer as a
whole.

A scene is a tree of **containers**. A container is a node with a transformation
(position, rotation, scaling) and any number of **properties**: a geometry (a rectangle,
a text, an imported 3D model …), a material or texture, functions that compute something
every frame, and settings such as Alpha or Key. Children inherit the transformation of
their parent: moving a group moves everything in it. The order of the containers is the
drawing order.

![The containers of the demo scene simple_vs](images/editor-tree-expanded.png){width=60%}

Besides its containers a scene has its **cameras** (up to 16), its **lights**, its
**stage** (the animation, [below](#concepts-animation)), its **scripts** and its scene-wide
settings: the render pipeline, the background, the key mode and more
([Scene settings](#editor-props-scene)). A scene can contain another scene: a
**subscene** is a container that shows a scene stored elsewhere in the database
([Scripts and subscenes in the tree](#editor-tree-scripts)).

In OBC Editor the [Scene Tree](#editor-scene-tree) shows the containers, the property
panels edit the selected container and the [Stage](#editor-stage) its animation.

## Legacy (V3) and Modern (V4) scenes {#concepts-scene-versions}

Every scene is drawn by one of two render pipelines, chosen in the scene settings
(**Renderer** on the **Scene Rendering** page):

* **Legacy** (V3) — the classic pipeline: classic materials and textures on each
  container, the scene's lights in the Light panel, classic shaders, the Legacy text
  engine. Older scenes are Legacy scenes.
* **Modern** (V4) — the physically based pipeline: material definitions (Phong or PBR)
  with texture maps, lights as properties of containers, shadows, environment maps,
  the Modern text engine.

The pipeline decides which properties and plugins a container can have: the Plugins
panel and the Plug-in Overlay offer only what the scene's pipeline draws (for example,
classic materials only in Legacy scenes, material definitions only in Modern ones).
OBC Renderer draws both. New scenes get the pipeline of the renderer's scene defaults
([Scene Default Values](#editor-config-scene-defaults)).

## Built-in properties and plugins {#concepts-plugins}

The properties of a container come in two kinds:

* **built-in properties** are part of the renderer: Transformation, Alpha, Key, Expert,
  Material, Texture, Text, Light, Masks, Extrusion and the others listed in the Plugins
  panel under *Built-in*;
* **plugins** are loadable modules: *geometry* plugins (Rectangle, Circle, Noggi, charts
  …), *container* plugins or functions (counters, arrangers, data bindings, effects …),
  *scene* plugins (a background image …) and *shaders*.

Both are added to a container the same way: dragged from the Plugins panel onto it, or
chosen in the [Plug-in Overlay](#editor-tree-add-plugins). Each has a page in the
Container panel with its parameters ([Working with plugins](#editor-plugins)). The plugins
are files next to the renderer; plugins of other vendors can be built with the plugin
SDK ([Plugin reference](#plugins)).

## Directors, the stage and animation {#concepts-animation}

Animation is kept on the scene's **stage**. The stage holds **directors**: each is a
timeline of its own that can be started, stopped and reversed independently, so that,
for example, the in-animation of a lower third and a looping logo run separately. A
director can contain sub-directors.

When a property of a container changes over time, the director gets an **actor** for the
container and, under it, a **channel** for the property (Position, Alpha, a plugin
parameter …). A channel holds **key frames**: the value of the property at a time.
Between key frames the renderer interpolates, following the curve the key frames' handles
give.

Directors also hold **events**. A **stop point** halts the director when the time reaches
it (an operator continues it, for example for the out-animation); a **tag** marks a time
by name. **Action channels** send commands when the time passes their keys.

![A director with a camera's channels and their key frames](images/editor-stage-keys.png){width=100%}

How to build animation in OBC Editor is the subject of [Stage and animation](#editor-stage).

## Assets and the database {#concepts-assets}

Everything a scene uses that is not part of the scene itself is an **asset** in the
database: images, fonts (font styles, faces and files), classic materials, material
definitions, geometries (imported 3D models), audio, shaders and other scenes. A scene
refers to its assets by their identifier (a UUID), not by their name or folder, so an
asset can be renamed or moved without breaking the scenes that use it.

The database keeps the assets in **folders** (projects), with **users** and **groups**
that own them and have rights on them. An asset being changed can be **checked out** so
that nobody else changes it at the same time. Assets are moved between databases with
**archives**: one file holding scenes together with everything they use.

OBC Database is compatible with the Graphic Hub protocol: OBC Editor, OBC Renderer and
OBC Control log in to it, and so can the original programs of that family. In OBC Editor
the [Asset View](#editor-asset-view) browses the database; the database's own [web
pages](#database-web) manage users, backups and maintenance.

## Layers, channels and outputs {#concepts-layers}

A renderer shows up to three scenes at the same time, on three **layers**: the *back*
layer, the *main* layer and the *front* layer, drawn in that order. A typical use is a
background on the back layer, the programme graphics on the main layer and a clock or a
logo on the front layer. In edit mode the renderer shows the scene being edited instead.

The picture of a renderer goes to its **outputs**: a window, a dedicated display (an
acquired DisplayPort or HDMI output, with fill and key), and SRT or RTMP streams. Live
video comes in through **inputs** (Live, Clip players, GFX channels) that scenes use as
textures or video planes ([Outputs](#renderer-outputs), [Inputs](#renderer-inputs)).

In OBC Control the renderers are grouped into **channels**. The *Program* channel is
what goes on air: every action is sent to all its renderers at once. A *Preview* channel
shows what an action will do before it is taken ([Renderers and
channels](#control-renderers-channels)).

## On Air and editing {#concepts-onair}

Building a scene and playing it out are separate states:

* **Editing.** OBC Editor loads the scene into its renderer's edit view. Every change is
  applied at once and shown in the Scene Editor, but nothing goes to air; the scene in
  the database changes only when it is saved.
* **On air.** A scene is loaded into a layer of a renderer and its directors are
  started, stopped and continued by commands — from OBC Control, from another control
  system, or from OBC Editor's [On Air](#editor-onair) page, which turns the editor into a
  simple playout tool for testing.

A renderer in on-air mode keeps the scenes it shows in memory; changing a scene in the
editor and saving it does not change what is on air until the scene is loaded again.

## The command port and compatibility {#concepts-commands}

Every program in the suite drives the renderer with the same text commands, sent over TCP
to its command port (6100 by default). A command names an object and what to do with it,
for example:

```
RENDERER*MAIN_LAYER SET_OBJECT SCENE*/Demo/simple_vs
RENDERER*MAIN_LAYER*STAGE START
```

The commands, their replies and the port numbers are those of the Viz Engine family, so
control systems written for it drive OBC Renderer unchanged; additions of OBC are new
commands only. The renderer's [console](#renderer-console) shows every command it
receives; **Show Commands** (Alt+C) in OBC Editor opens it.
