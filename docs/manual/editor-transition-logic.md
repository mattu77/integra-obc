# OBC Editor: Transition Logic {#editor-transition-logic}

Transition Logic plays graphics through one **background scene** (the master) that stays on
air, with **layers** that each show one object at a time and move between **states**
([how it works in the renderer](#renderer-transition-logic)). The **Transition Logic** panel
of OBC Editor builds the background scene, makes the **object scenes** that go into it and
tries them out, all in the scene that is open in the editor. Show it with
**Docks → Transition Logic** in the main menu.

## The Transition Logic panel {#editor-tl-panel}

![The Transition Logic panel: layer Lower with its states, the layer at state LOWER](images/editor-dock-transition-logic.png){width=100%}

The top bar shows where the background scene is saved; its folder is the folder of its
object scenes. **Read the scene again** (the arrows) reads the layers, the states and the
scenes again. You do not need it after changing the scene elsewhere: while the panel is shown it
follows the scene tree and the Stage by itself. A layer container renamed or moved in the scene
tree, a layer director renamed or moved on the Stage, stops added, renamed, moved or deleted,
Toggle's keys moved, an undo or a redo: the lists and the graph show the change a moment later,
and a renamed layer stays selected. After a save the panel also lists the scenes of the folder
again.

| Part | What it shows and does |
|---|---|
| **Layers** | The containers of the scene that have the Toggle function. **Add a layer** asks for a name; **Delete the layer** deletes it. Click a selected layer (or press F2) to rename it. |
| **States** | The states of the selected layer: the stop points of the director named like the layer, in time order. `O` is the out state. **Add a state** asks for a name; **Delete the state** deletes it. Click a selected state (or press F2) to rename it. Double-click a state to animate the layer to it; Shift+double-click jumps to it. |
| **Scenes** | The scenes of the background scene's folder, coloured by how they fit (below). Click an object scene to take it. **Create an object scene** makes a new one for the selected layer and state; **Check the scene again** reads the selected scene again. |
| **State graph** | The states of the selected layer as circles, in time order, and its transitions as arcs: the layer can animate between two states that an arc joins. The current state is filled; the states it can go to have a blue ring. Click a state to animate the layer to it, Shift+click to jump. |
| Status line | What the last action did, or why it failed (in red). |

The right-click menus of the lists have the same commands, plus **Animate To**, **Jump To**
and **Take Out** for a state.

## Building the background scene {#editor-tl-building}

1. Start with a new scene and save it into a folder of its own: the object scenes are kept
   next to it.
2. **Add a layer** for each part of the graphics that changes on its own (a lower third, a
   bug, a ticker). A layer is:
   * a container at the end of the scene tree, named like the layer, with the
     [Toggle](#plugin-toggle) function, which adds the two sides `<layer>,A` and `<layer>,B`
     and the four directors `<layer>,AX`, `<layer>,AO`, `<layer>,BX` and `<layer>,BO`;
   * a director with the same name, the **layer director**, with a stop `O` at 0 s and the
     three button channels of Toggle (**switch**, **out**, **switch_in**).
3. **Add a state** for each place the layer can be in (`LOWER`, `FULL` …). Each new state is a
   stop one second after the last one, and the stretch from the previous stop to it gets
   Toggle's keys (below). To come back out from a state, add `O` again after it: states
   with the same name may be on the director more than once.
4. Animate the background (backplates, positions) on the layer director between the stops,
   as on any director. Keep the layer director at `O` when you save.

**Rename** a layer: its container, its director, its sides and Toggle's four directors all
get the new name, so the layer keeps working. **Delete** a layer: its container (with
everything in it), its director and Toggle's directors go. **Delete** a state: its stop points
become tags named `deleted_<state>` (they stay where they are, so the animation does not move;
delete them on the Stage when they are no longer needed). The out state `O` cannot be renamed
or deleted. Every edit is one step of **Undo**.

### Toggle's keys on the Stage {#editor-tl-keys}

![The Stage: the layer director Lower with the out, switch and switch_in channels of Toggle and their keys](images/editor-stage-toggle-keys.png){width=100%}

A layer director has one channel for each of Toggle's buttons. Their keys are drawn as
triangles: ▶ presses the button when the director plays **forward** over the key, ◀ when it
plays **backwards**, ◆ either way. Each stretch between two states gets four keys:

* **out** just after the first stop (forward) and just before the second (backwards): the
  object that was on the layer goes out;
* **switch_in** just before the second stop (forward) and just after the first (backwards):
  the new object comes in.

Keys are selected, moved, copied and deleted like other key frames; the key editor has the
key's **Time** and its **Direction** (Normal, Reverse or Both). **Default Keyframes** on
Toggle's page adds these keys for every stretch of the director (pressing it twice adds them
twice); **Delete Default Keyframes** removes every key of the three channels. Jumping to a state (**Show** on the director, Shift+click in the graph)
presses nothing.

## Object scenes {#editor-tl-objects}

An object scene holds what a layer shows: texts, images, its own animation. Its root
container `object` has a **ControlObject** with **Transition Logic** on and three settings:

| ControlObject field | Meaning |
|---|---|
| **Layer identifier** | The layer that shows the scene. |
| **State identifier** | The state the layer goes to when the scene is taken. |
| **Background scene** | The name of the background scene it is made for. |
| **Filter Continues** | On: **Continue** does not continue this object. |

When the layer loads the scene, it takes only the ControlObject's container and what is
below it. Anything else in the scene (helper containers next to `object`, for example) is
not shown in the background scene, so keep everything the layer should show below that
container.

**Create an object scene** makes such a scene for the selected layer and state, saves it in
the background scene's folder and leaves it closed: open it from the asset browser to fill it.
The scene list colours the scenes of the folder:

| Colour | Meaning |
|---|---|
| White | An object scene of this background scene: its layer and state exist. Shown with its layer and state. |
| Red | An object scene that does not fit: made for another background scene, or its layer or state is not in this one (the tooltip says which). |
| Orange | An object scene of the older kind that names several layers at once; it cannot be taken here. |
| Dark grey | Not an object scene (no ControlObject, or Transition Logic off). |
| Grey, italic | Not read yet, or it could not be read. |

After changing an object scene, select it and press **Check the scene again**.

## Trying it out {#editor-tl-testing}

The background scene plays in the editor's renderer as it will on air:

* **Click an object scene** in the list: it is loaded into its layer and the layer animates
  from its current state to the scene's state. When the layer is already in that state, the
  new object replaces the old one at once.
* **Click a state** in the graph (or double-click it in the States list) to animate the layer
  to it; **Shift** jumps to the state without animation. Clicking `O` takes the layer out: the
  object is removed first, so that nothing comes back in.

A layer animates only between states that follow each other on its director; for any
other pair the status line says so. The panel remembers each layer's current state while
the scene is open (at first: the stop the layer director stands on, else `O`). When you scrub
or play the layer director on the Stage, or another program moves it, the current state
follows: it becomes the state whose stop the director stops on. Between two stops the panel
keeps the last state.

The panel sends only commands that Viz Engine also knows, so the same background scene and
object scenes work with either renderer.
