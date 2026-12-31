# OBC Editor: scripts {#editor-scripts}

A script is a small program that lives in a scene. It can react when the scene loads,
when the operator changes one of its parameters, on every rendered frame or when a
button is pressed, and it can change the containers of the scene, start animations and
send commands to the Renderer. The language is a VBScript-like language (`Sub`, `Dim`,
`If … Then … End If`); it is described in the [reference](#editor-scripts-language) at the
end of this chapter.

Scripts run inside the Renderer, not in the editor. The editor only shows and changes the
source text and sends **Compile and Run** to the Renderer, so a script behaves the same in
the editor's preview and on air.

## The Script Editor {#editor-scripts-editor}

![The Script Editor with a container script; the Callbacks tab shows the callbacks it uses in bold](images/editor-scripts-editor.png){width=100%}

The **Script Editor** panel (see [docks](#editor-dock-script-editor)) has two tabs:
**Container Script** shows the script of the selected container, **Scene Script** the
script of the scene. Selecting another container with a script, or clicking a script
icon in the Scene Tree, shows that script.

**Toolbar**

| Control | What it does |
|---|---|
| **Compile and Run** (Ctrl+R) | Sends the text to the Renderer, compiles it and starts the script. While the script runs and the text has no changes the button becomes **Stop Script**. |
| **Check** | Compiles the text without running it: shows errors, leaves a running script alone. |
| **Search and Replace** | Shows or hides the find bar (below). |
| **Revert** | Loads the source again from the Renderer and drops the changes that were not sent (asks first: **Discard your unsent edits?**). |
| Target | What is edited: **Scene script**, **Container** and the container's name, or **(no script)**. |
| **Name** | The script's name; type a new name and press Enter to rename it. |
| Status | **running** (green), **editing** (the script is not running) or **error** (the last run stopped with an error); **• unsent edits** is added while the text has changes that the Renderer does not have yet. |

When another client changes the same script while you edit it, a bar says **The script
was changed elsewhere.** **Reload** takes the other version, **Keep mine** keeps yours.

**Editing**

* Keywords, types, strings, numbers and comments are coloured; the built-in objects
  `This`, `Scene`, `Stage` and `System` are coloured like the types. The left margin shows
  line numbers; the current line is highlighted.
* **Ctrl+Space** opens the completion list (functions, callbacks, members and the
  script's own names). It also opens by itself after two letters of a known name.
* **F5** comments out the selected lines (adds `'`), **F6** removes the comment.
* **Ctrl + mouse wheel** changes the font size (6–32 points); the size is remembered.

**Find bar.** **Find** and **Replace with** fields; **Aa** (match case), **ab** (whole
words) and **.\*** (regular expression); **Previous**, **Next**, **Replace** and
**Replace All**. **F3** finds the next match, **F4** searches for the word under the cursor.

**Side tabs** (the tabs on the right edge open a list beside the text):

| Tab | What it shows |
|---|---|
| **Functions** | The `Sub`s and `Function`s of the script. Click one to go to it. |
| **Callbacks** | Every callback a script of this kind can have ([callbacks](#editor-scripts-callbacks)). The ones the script has are **bold**; clicking one goes to it, clicking another adds an empty `Sub` for it at the end of the script. |
| **Symbols** | Every function, type, structure and variable the language knows, marked **[F]**, **[T]**, **[S]** and **[V]**. **Filter** narrows the list; a double-click inserts the name at the cursor. |
| **Debug** | Tracepoints ([below](#editor-scripts-running)): one entry per time a marked line ran, **Line N @ time**, with the **Name** and **Value** of the variables at that moment. **Delete All Tracepoints** and **Clear Traces**. |
| **Help** | **Open Script Reference** opens the [script language reference](#editor-scripts-language) of this manual in the help window; **Help for the word under the cursor** opens it too and searches the manual for that word. Shown when the manual is installed. |

The line under the text is the **compile status**: **Compile Status: OK** in green, or
the error in red. After an error the editor jumps to the line and marks it; clicking the
status jumps there again.

![A compile error: the line is marked and the status line shows the message](images/editor-scripts-error.png){width=100%}

**Leaving with changes.** When you select another container, switch the tab or open
another scene while the text has unsent changes, the editor asks **Apply script
changes?**: **Apply** sends the text (without compiling), **Discard** throws the changes
away, **Cancel** stays.

## Scene and container scripts {#editor-scripts-kinds}

**Container scripts** belong to a container. Add one with **Add Script** in the
container's context menu in the Scene Tree, or drag **Script** from the Built-in kind of
the [Plugins panel](#editor-plugins-panel) onto a container. The container's row gets a
script icon; a new script starts with an empty `OnInit` and exists only in the editor
until it is compiled for the first time. A container script works with "its" container:
`This` is that container, and `Geometry`, `Material`, `Position` and the other container
members written without a prefix are those of `This`.

**The scene script** belongs to the scene (one per scene). Open the **Scene Script** tab,
type the script and compile it. Members of the scene are reached through `Scene`
(`Scene.RootContainer`, `Scene.FindContainer(name)` …). Container scripts can call the scene script's procedures and
read its global variables as `Scene.<name>` (see [cross-script calls](#editor-scripts-language)).

Both kinds are saved with the scene, with their source, their parameter values and their
name, and start again when the scene is loaded.

### Script parameters {#editor-scripts-parameters}

![The parameters of the sample script on the Script page of the Container panel](images/editor-scripts-parameters.png){width=60%}

A script can register **parameters** in its `OnInitParameters` callback. They appear like
the fields of a plugin: on the script's page in the **Container** panel (click the
container's script icon) or on the **Scene Script** page of the **Scene** panel. With
several containers selected the page says **Select a single container to edit Script.**

| Registered with | Shown as |
|---|---|
| `RegisterParameterInt`, `RegisterParameterDouble` | A number field with its limits; `RegisterParameterSliderInt` / `…SliderDouble` add a slider. |
| `RegisterParameterString`, `RegisterParameterText` | A one-line field; a multi-line text box. |
| `RegisterParameterBool` | A check box. |
| `RegisterParameterColor` | A colour field. |
| `RegisterParameterContainer` | A container slot: drag a Scene Tree row onto it; it shows the container's name, and a double-click on its icon selects the container in the Scene Tree. |
| `RegisterParameterImage` | An image slot: drop an image from the [Asset View](#editor-asset-view). |
| `RegisterParameterList`, `…DropDown`, `…HList`, `RegisterRadioButton` | A choice of entries. |
| `RegisterFileSelector`, `RegisterDirSelector` | A path field. |
| `RegisterPushButton` | A button; pressing it calls `OnExecAction` with the button's id. |
| `RegisterParameterLabel`, `RegisterInfoText` | A text line without a field. |
| `RegisterParameterSeparator`, `RegisterParameterSpacer` | A rule with a label; empty space. |

The page's first row, **Script Plugin Name:**, names the script; the name is saved and
shown for the script's animated parameters in the Stage. Numbers, colours and the
like can be animated (the diamond beside the field) when the script allows it with
`SetAnimateParameter`. `SetHideParameter` hides a field, and the `SendGuiParameter…`
functions change a field's label or limits while the script runs.

## Compiling, running and stopping scripts {#editor-scripts-running}

**Compile and Run** sends the text and starts the script; in the Scene Tree's top bar
**Compile and run all scripts** starts every script of the scene that is not running and
**Stop all scripts** stops them all. Stopping the scene script stops the container
scripts too.

**Start order.** When a script starts, the Renderer:

1. runs the global statements (the `Dim`s at the top and their initial values);
2. calls `OnInitParameters`, which registers the parameters;
3. gives each parameter its value: the stored value when the scene has one, otherwise the
   default value of the `Register…` call;
4. calls `OnInit`;
5. calls `OnParameterChanged` once for every registered parameter, in the order they were
   registered (push buttons and info texts included), so that the script can apply the
   initial values the same way as later changes.

When a scene loads, every container script first runs `OnInitParameters` (top to bottom
in the tree), then the scene script runs all the steps, then the container scripts run
steps 3–5, and at last the scene script's `OnPostLoad` is called.

**After the start**, `OnParameterChanged(parameterName)` is called each time a parameter's
value really changes, from the panel, from a command, from another script or from an
animation (once per channel and frame while it plays). Values are clamped to the
registered limits; Double parameters are stored with single precision. `OnExecPerField`
runs once per rendered frame for the scene that is shown (the scene script first, then
the container scripts from the top of the tree).

**Messages.** `Println` writes to the [Renderer console](#editor-dock-renderer-console)
(channel *Script*, with the name of the container) and to the editor's status bar as
**Println #c: text**.

**Run-time errors.** The script stops when:

* a callback runs longer than 250 ms: the status shows **error** and the message
  **script stopped: time limit exceeded in** and the callback's name;
* procedures call each other more than 200 levels deep.

Fix the script and press **Compile and Run** again.

**Tracepoints.** Click the margin left of a line to put a red dot on it; click again to
remove it. Each time the running script passes the line, the **Debug** tab gets an entry
with the time and the values of the variables.

**What scripts cannot do.** For safety, scripts run in a closed box: functions that read
or write files (`LoadTextFile`, `SaveTextFile`, `DeleteFile`, `GetDirectoryContent`,
`Json.LoadFile` …), open network connections (`SendRemoteCommand`, `TcpSend…`), start
programs or documents (`StartApplication`, `OpenDocument`), play sounds or read the
keyboard and mouse compile, but do nothing and return an empty value. Mouse, key, touch
and gesture callbacks are accepted and never called.

### Callbacks {#editor-scripts-callbacks}

A callback is a `Sub` with a fixed name that the Renderer calls; parameters are written
as shown. Both kinds of script have:

| Callback | When |
|---|---|
| `OnInitParameters()` | At the start, to register the parameters. |
| `OnInit()` | At the start, after the parameters have their values. |
| `OnParameterChanged(parameterName As String)` | A parameter's value changed (and once per parameter at the start). |
| `OnExecAction(buttonId As Integer)` | A push button was pressed. |
| `OnExecPerField()` | Every rendered frame. |
| `OnScenePreSave()`, `OnScenePostSave()` | Before and after the scene is saved (the scene script first). |
| `OnSceneClose()` | The scene is closed. |
| `OnGuiStatus()` | The editor reads the parameter values (for example when the script's page is shown). |
| `OnSharedMemoryVariableChanged(map As SharedMemory, mapKey As String)` | A shared memory value the script watches (`map.RegisterChangedCallback(key)`) changed. |
| `OnSharedMemoryVariableDeleted(map As SharedMemory, mapKey As String)` | A watched value was deleted. |
| `OnGeometryChanged(geom As Geometry)` | A geometry the script watches (`geom.RegisterChangedCallback()` or `RegisterTextChangedCallback()`) changed. |

The scene script also has `OnPostLoad()` (the scene has finished loading).

The **Callbacks** tab lists further callbacks — `OnEnter`, `OnLeave`,
`OnEnterSubContainer` and `OnLeaveSubContainer` (container scripts), mouse and keys (`OnMouseMove`,
`OnLButtonDown`, `OnKeyDown` …), 6DOF devices, multi-touch (`OnMT…`, `OnTouchTrace`,
`OnGesture`), `OnPreview`, `OnEvent`, `OnRequest`, `OnResponse` and
`OnRequestStatusUpdate`. Scripts with them compile, but OBC never calls them.

## Script language reference {#editor-scripts-language}

The language is not case-sensitive (`dim` and `Dim` are the same). There is one statement
per line; a line cannot be continued on the next one. `'` or `Rem` starts a comment.

### Types and variables

| Type | Values |
|---|---|
| `Integer` | Whole numbers, 32-bit (they wrap around on overflow). |
| `Double` | Floating-point numbers. |
| `Boolean` | `True`, `False`. |
| `String` | Text. `\"`, `\\`, `\n` and `\t` inside quotes are a quote, a backslash, a new line and a tab. |
| `Vertex` | Three numbers `x`, `y`, `z` (a position, a size, a direction). |
| `Color` | `Red`, `Green`, `Blue`, `Alpha` (0–1). |
| `Matrix` | A 4×4 transformation matrix. |
| `Array[T]` | A list of values of type `T`: `Dim a As Array[Integer]`. |
| `Structure` | A record of your own: `Structure Point … End Structure`. |
| `Variant` | Any value. |
| `DateTime`, `Uuid`, `StringMap`, `Json` | Date and time; a unique id; a text-to-text map; JSON data. |
| `Container`, `Geometry`, `Scene`, `Director`, `Keyframe`, `Channel`, `PluginInstance`, `SharedMemory` … | References to objects of the scene. A reference that is `Null` does nothing. |

Variables are declared with `Dim`: `Dim n As Integer`, `Dim n As Integer = 5`,
`Dim s = "text"` (the type is taken from the value) or `Dim a, b As Double`. A `Dim` outside
any procedure is a global variable of the script; it keeps its value between callbacks.
A `Dim` inside a loop is set to its initial value again in every pass. A name cannot be
declared twice in nested blocks.

Arrays count from 0. `a[-1]` is the last element; reading outside the array gives the
type's empty value and writing there does nothing. `Size` (which can be set), `Push`,
`Pop`, `Insert`, `Erase`, `Clear` and `Sort` change the array.

### Operators

From the strongest to the weakest binding:

| Operators | Meaning |
|---|---|
| `-` (sign), `Not` | Negation. `-2 ^ 2` is 4. |
| `^` | Power (read from the left: `2 ^ 3 ^ 2` is 64). |
| `*`, `/`, `\`, `Mod` | Multiply; divide (two Integers give an Integer); integer division; remainder. Dividing by zero gives 0. |
| `+`, `-`, `&` | Add, subtract; `&` joins text (numbers are written with 4 decimals, Booleans as `true` / `false`). |
| `=`, `==`, `<>`, `<`, `<=`, `>`, `>=` | Comparisons. |
| `And`, `Or`, `Xor` | Logic; `And` and `Or` stop as soon as the result is known. |

`=` compares inside a condition (`If a = 1 Then`) and assigns elsewhere; `==` always
compares. `+=`, `-=`, `*=`, `/=`, `\=`, `^=` and `&=` change a variable in place. Integers become
Doubles where a Double is needed; `CInt` (drops the decimals), `CDbl`, `CBool`, `CStr`,
`CVertex`, `CColor` and `CUuid` convert explicitly.

### Statements

| Statement | Form |
|---|---|
| If | `If cond Then statement` on one line, or `If cond Then` … `ElseIf cond Then` … `Else` … `End If`. |
| Select | `Select Case value` … `Case 1, 2` … `Case 3 To 9` … `Case Is > 10` … `Case Else` … `End Select`. |
| For | `For i = 1 To 10 Step 2` … `Next`. `For Each item In array` … `Next`. |
| Do | `Do While cond` … `Loop`; `Do` … `Loop While cond`; `Do` … `Loop Until cond`; `Do` … `Loop` (leave it with `Exit Do`). |
| Exit | `Exit Sub`, `Exit Function`, `Exit For`, `Exit Do`, `Exit Select`. |
| Procedures | `Sub Name(a As Integer, b As String)` … `End Sub`; `Function Name(x As Double) As Double` … `Name = result` … `End Function`. Parentheses are always written. Parameters are passed by reference (`ByVal` copies). Procedures can call themselves. |

**Cross-script calls.** `Scene.Name()` calls a procedure of the scene script and
`Scene.counter` reads its global variable. `someContainer.Script.Name()` calls a procedure
of another container's script; its result is a `Variant`.

**Compile errors** stop at the first error; the message ends with the line and the column,
`(line/column)`. An expression that ends with an operator (`x = 1 +`) or an `Exit` where it
does not belong (`Exit For` outside a loop) is shown as **syntax error: incomplete
expression or misplaced statement**; its position is the start of the next line for an
unfinished expression.

### Built-in functions

| Group | Functions |
|---|---|
| Mathematics | `Abs`, `Sqr`, `Sqrt`, `Exp`, `Log`, `Sin`, `Cos`, `Tan`, `Asin`, `Acos`, `Atan`, `Atan2`, `Sinh`, `Cosh` (angles in radians), `Floor`, `Ceil`, `Fix`, `Int`, `Round`, `Sign`, `Min`, `Max`, `Random`. |
| Conversion and text | `CInt`, `CDbl`, `CBool`, `CStr`, `CType`, `CVertex`, `CColor`, `CUuid`, `Len`, `Asc`, `Chr`, `IntToString(value, width[, zeros])`, `DoubleToString(value, decimals[, width])`. |
| Geometry | `Distance`, `Distance2`, `AngleBetweenVectors`, `Determinant`, `TriangleArea`, `TriangleCenter`, `LineLineIntersection`, `PlaneLineIntersection`. |
| Time | `GetTickCount`, `GetCurrentTime` (a `DateTime`). |
| Output and commands | `Println`; `System.SendCommand(command)` sends a [Renderer command](#renderer-console-commands) and returns its answer (`ERROR …` when it fails). |
| Parameters | `RegisterParameter…`, `RegisterPushButton`, `RegisterInfoText` (see [parameters](#editor-scripts-parameters)); `GetParameterBool`, `GetParameterInt`, `GetParameterDouble`, `GetParameterString`, `GetParameterColor`, `GetParameterContainer`; `SetHideParameter`, `SetAnimateParameter`, `SendGuiParameterShow`, `SendGuiParameterUpdate`, `SendGuiStatus`, `SendGuiRefresh`, `UpdateGuiParameterIntDefMinMax`, `UpdateGuiParameterDoubleDefMinMax`, `UpdateGuiParameterEntries`. |

### Objects

| Object | Main members |
|---|---|
| Container | `Name`, `Active`, `Open`, `Position`, `Rotation`, `Scaling`, `Center` (each with `x`, `y`, `z`, `xyz`), `Alpha.Value`, `Key`, `Expert`, `Material`, `Texture`, `Geometry`, `Matrix`, `Uuid`, `Script`, `ScriptPluginInstance`; the tree: `ParentContainer`, `FirstChildContainer`, `LastChildContainer`, `NextContainer`, `PreviousContainer`, `ChildContainerCount`, `GetChildContainerByIndex`, `FindSubContainer`, `FindSuperContainer`, `FindSiblingSubContainer`, `ShowOneChildContainer`, `Show/HideAllChildContainers`, `GetFirstActiveChildContainer`; changes: `AddContainer(TL_NEXT / TL_PREVIOUS / TL_DOWN)`, `Delete`, `DeleteChildren`, `CopyTo`, `MoveTo`, `MoveToKeepTransformation`, `CreateGeometry`, `CreateAlpha`, `CreateMaterial`, `CreateTexture`, `CreateFunction` and their `Delete…`; plugins: `GetGeometryPluginInstance`, `GetFunctionPluginInstance`, `GetShaderPluginInstance`; space: `LocalPosToWorldPos`, `WorldPosToLocalPos`, `GetBoundingBox`, `GetBoundingBoxDimensions`, `GetTransformedBoundingBox`, `IsVertexInBoundingBox`. |
| Geometry | `Text` (the text of a text geometry), `Name`, `PluginInstance`, `RegisterChangedCallback`, `RegisterTextChangedCallback`, `UnregisterChangedCallback`. |
| PluginInstance | `GetParameterInt` / `…Double` / `…String` / `…Bool` / `…Color`, the matching `SetParameter…`, `PluginName`, `PushButton`. |
| Scene | `Name`, `Location`, `RootContainer`, `FindContainer(name)`, `Map` (the scene's shared memory), `Script`, `IsRendered`, `IsMainlayer`, `AddLogMessage`, `UpdateSceneTree`. |
| Stage, Director | `Stage.FindDirector(name)`, `Stage.RootDirector`, `Stage.StartAnimation`, `StopAnimation`, `ContinueAnimation`; a director's `Time`, `Reverse`, `Show(time)`, `Start`, `StartReverse`, `Stop`, `Continue`, `ContinueReverse`, `IsAnimationRunning`, `FindKeyframe`. |
| Keyframe, Channel | `Time`, `FloatValue`, `XyzValue`, `Name`, `UpdateAnimation`; `KeyframeCount`. |
| System | `Map` (shared memory of the Renderer), `HostName`, `IPAddressString`, `GetElapsedTime`, `OutputRefreshRate`, `CurrentRefreshRate`, `VideoWidth`, `VideoHeight`, `MainScene`, `SendCommand`. `VizCommunication.Map` is shared by all scenes of the Renderer. |
| SharedMemory | `map["key"]` reads and writes a value; `RegisterChangedCallback(key)`, `UnregisterChangedCallback`. |
| String | `Length`, `Find`, `RFind`, `GetSubstring`, `Left`, `Right`, `StartsWith`, `EndsWith`, `Match`, `MakeUpper`, `MakeLower`, `Trim`, `Append`, `Insert`, `Erase`, `Replace`, `PadLeft`, `PadRight`, `Split`, `Join`, `Substitute(regex, replacement, all)`, `URLEncode`, `URLDecode`. |
| Vertex, Color, Matrix | `Length`, `Normalize`, `DistanceTo…`, `ProjectOn…`, `MirrorAround…`; `Red` … `Alpha`, `Red8` …, `Rgb`; the matrix operations. |
| DateTime, Uuid | Date and time fields, `TotalSeconds`, `ToString`; `String`, `FullString`, `GenerateNewUuid`. |

The **Symbols** tab lists every name the compiler knows. A few of them belong to
features that OBC does not have; they compile and do nothing.

**An example** — the script in the picture at the top of this chapter shows a value with
its unit as the text of its container:

```
' Shows a value and its unit as the text of this container.
Dim changes As Integer

Sub OnInitParameters()
    RegisterParameterDouble("value", "Value", 42.0, 0.0, 1000.0)
    RegisterParameterString("unit", "Unit", "km/h", 10, 20, "")
    RegisterParameterBool("upper", "Upper case", False)
    RegisterPushButton("reset", "Reset", 1)
End Sub

Sub OnInit()
    changes = 0
End Sub

Sub OnParameterChanged(parameterName As String)
    Dim s As String = DoubleToString(GetParameterDouble("value"), 1)
    s &= " " & GetParameterString("unit")
    If GetParameterBool("upper") Then s.MakeUpper()
    Geometry.Text = s
    changes += 1
    Println "changed " & parameterName & ": " & s
End Sub

Sub OnExecAction(buttonId As Integer)
    If buttonId = 1 Then ScriptPluginInstance.SetParameterDouble("value", 0.0)
End Sub
```
