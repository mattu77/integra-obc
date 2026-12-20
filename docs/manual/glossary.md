# Glossary {#glossary}

The terms this manual uses, in alphabetical order, with the chapter that explains each.

[Action]{#glossary-action}
:   In OBC Control, one tile of a project: a type (Scene Loader, Template, Director, Text …),
    its fields and the channel its commands go to. Its **verbs** run it
    ([Actions](#control-actions)).

[Action channel]{#glossary-action-channel}
:   A channel of a director that sends commands when the time passes its keys
    ([Directors, the stage and animation](#concepts-animation)).

[Actor]{#glossary-actor}
:   The entry of a container on a director, holding the channels of the container's animated
    properties ([Channels and key frames](#editor-stage-keyframes)).

[Archive]{#glossary-archive}
:   A file (`.via`) holding scenes together with everything they use, for moving them
    between databases ([Archives](#editor-archive)).

[Asset]{#glossary-asset}
:   Anything a scene uses that is stored in the database on its own: images, fonts,
    materials, geometries, other scenes. A scene refers to an asset by its UUID
    ([Assets and the database](#concepts-assets)).

[Asset server]{#glossary-asset-server}
:   The database the programs load assets from and save them to: OBC Database, or another
    server of the Graphic Hub family. See [Graphic Hub-compatible database](#glossary-database).

[Back, main and front layer]{#glossary-layer}
:   The three layers of a renderer, drawn in that order: up to three scenes on air at once,
    for example a background, the programme graphics and a clock
    ([Layers, channels and outputs](#concepts-layers)).

[Builder and On Air mode]{#glossary-builder}
:   The two modes of OBC Control: **Builder**, where the project is made and changed, and
    **On Air**, where its actions only run ([Builder and On Air modes](#control-modes)).
    Not the same as the renderer's [on-air mode](#glossary-edit-mode).

[Built-in property]{#glossary-built-in-property}
:   A property that is part of the renderer, such as Transformation, Alpha, Key, Material,
    Texture or Text, as opposed to a [plugin](#glossary-plugin)
    ([Built-in properties and plugins](#concepts-plugins)).

[Bundle]{#glossary-bundle}
:   A plugin as a folder, `<Name>.obcplugin`, with its manifest, its library for each
    platform and its icons ([Installing third-party plugins](#editor-plugins-installing)).

[Channel (animation)]{#glossary-channel-animation}
:   The animation of one property of a container (Position, Alpha, a plugin parameter …) on
    a director: a row of key frames ([Channels and key frames](#editor-stage-keyframes)).

[Channel (OBC Control)]{#glossary-channel-control}
:   A group of renderers that get the same actions: the **Program** channel goes on air, a
    **Preview** channel shows an action before it is taken
    ([Renderers and channels](#control-renderers-channels)).

[Channel (renderer inputs)]{#glossary-channel-input}
:   A Live, Clip or GFX channel of a renderer: live video, a clip player or another scene,
    used by scenes as a texture or a video plane ([Video inputs](#renderer-inputs)).

[Check out, check in]{#glossary-check-out}
:   Reserving a file of the database so that nobody else saves it, and releasing it again
    ([Check out and check in](#editor-asset-checkout)).

[Command port]{#glossary-command-port}
:   The TCP port (6100 by default) where a renderer takes commands in the language of the
    Viz Engine family, from OBC Control and other control systems
    ([The command port](#renderer-command-port)).

[Console]{#glossary-console}
:   OBC Renderer's window: its messages, the commands it receives, and an input line for
    console commands ([The console](#renderer-console)).

[Container]{#glossary-container}
:   A node of a scene's tree: a transformation and any number of properties (a geometry, a
    material, functions …). Children inherit the transformation of their parent
    ([Scenes, containers and the scene tree](#concepts-scenes)).

[ControlObject]{#glossary-controlobject}
:   The container function that makes a scene a **template**: it lists the fields OBC
    Control fills ([Templates and their fields](#control-templates)).

[Director]{#glossary-director}
:   A timeline of a scene's stage that is started, stopped and reversed on its own; it holds
    the actors, channels, key frames, stop points and tags of its animation
    ([Directors, the stage and animation](#concepts-animation)).

[Edit mode, on-air mode]{#glossary-edit-mode}
:   The two start modes of OBC Renderer: **edit** for the renderer OBC Editor starts and
    works in, **on air** for a play-out renderer that shows its picture on the outputs and
    waits for commands ([Edit and on-air modes](#renderer-modes)).

[Editor port]{#glossary-editor-port}
:   The ports (6999 and 6998 by default) where OBC Editor connects to a renderer; by default
    open to editors on the same computer only ([Command-line options](#renderer-options)).

[Fill and key]{#glossary-fill-key}
:   The two signals of graphics for a video mixer: the **fill** is the picture, the **key**
    its transparency (the alpha channel) as a picture of its own. A container's **Key**
    property decides what it adds to the key ([Alpha and Key](#editor-props-alpha-key));
    display outputs can send fill and key ([Outputs](#renderer-outputs)).

[Folder (project)]{#glossary-folder}
:   A folder of the database. Some programs of the family call the database's folders
    *projects*; in OBC Control a *project* is something else (below)
    ([Folders, files and bookmarks](#editor-asset-folders)).

[Font, font face, font file]{#glossary-font}
:   Legacy texts use classic **fonts**; Modern texts use the **font faces** (Regular, Bold …)
    of an imported **font file** ([Texts and fonts](#editor-assets-texts)).

[Function]{#glossary-function}
:   A container plugin that computes something every frame: counters, arrangers, data
    bindings, effects ([Built-in properties and plugins](#concepts-plugins)).

[Geometry]{#glossary-geometry}
:   What a container draws: a geometry plugin (Rectangle, Circle, a chart …), a text, or an
    imported 3D model stored as a geometry asset ([Geometries](#editor-assets-geometries)).

[Graphic Hub-compatible database]{#glossary-database}
:   OBC Database speaks the network protocol of the Graphic Hub family (ports 19396 and
    19397), so OBC Editor, OBC Renderer, OBC Control and the original programs of that
    family log in to it the same way ([OBC Database](#database)).

[Instance]{#glossary-instance}
:   One of several renderers on one computer, with its own number (`--instance <n>`),
    configuration file, log and ports ([Several renderers on one computer](#renderer-instances)).

[Key frame]{#glossary-key-frame}
:   The value of an animated property at a time; between key frames the renderer
    interpolates ([Channels and key frames](#editor-stage-keyframes)).

[Legacy (V3)]{#glossary-legacy}
:   The classic render pipeline of a scene: classic materials and textures on each
    container, lights in the Light panel, classic shaders. Older scenes are Legacy scenes
    ([Legacy (V3) and Modern (V4) scenes](#concepts-scene-versions)).

[Linked action]{#glossary-linked-action}
:   A copy of an OBC Control action that shares its data with the original, so a change to
    one reaches every copy ([Linked actions](#control-linked)).

[Live edit]{#glossary-live-edit}
:   A change made in OBC Control's Action editor that is shown on the Preview (or Program)
    renderer at once ([Live edits](#control-live-edits)).

[Modern (V4)]{#glossary-modern}
:   The physically based render pipeline of a scene: material definitions (Phong or PBR),
    lights as properties of containers, shadows, environment maps
    ([Legacy (V3) and Modern (V4) scenes](#concepts-scene-versions)).

[MUX ports]{#glossary-mux}
:   Ports of OBC Renderer (50007–50009) where control programs get sessions with scenes of
    their own or shared ones ([Communication](#editor-config-communication)).

[Naming service]{#glossary-naming-service}
:   The part of a database server that tells clients where the server is; the port clients
    log in with (19396 for OBC Database) ([Configuration file and ports](#database-config)).

[Output]{#glossary-output}
:   Where a renderer's picture goes: a window, a dedicated display, an SRT or RTMP stream
    ([Outputs](#renderer-outputs)).

[Pipeline]{#glossary-pipeline}
:   How a scene is drawn: [Legacy](#glossary-legacy) or [Modern](#glossary-modern), chosen
    per scene ([Legacy and Modern scenes](#renderer-pipelines)).

[Plugin]{#glossary-plugin}
:   A loadable module that adds a geometry, a container function, a scene function or a
    shader ([Working with plugins](#editor-plugins), [Plugin reference](#plugins)).

[Program and Preview]{#glossary-program-preview}
:   In OBC Control, the channel that goes on air and the one that shows an action before it
    is taken ([Program and Preview](#control-preview)).

[Project (OBC Control)]{#glossary-project}
:   The tabs and actions of OBC Control, saved as a `.obcctl` file or in OBC Database
    ([Projects](#control-projects)).

[Renderer]{#glossary-renderer}
:   OBC Renderer, or another renderer that answers the same commands: the program that draws
    scenes and sends the picture to outputs ([OBC Renderer](#renderer)).

[Revision]{#glossary-revision}
:   An older content of a database file, kept when the file is saved again; the file's
    **History** lists them and can restore one ([Browse](#database-web-browse)).

[Scene]{#glossary-scene}
:   One piece of graphics: a tree of containers with its cameras, lights, stage, scripts
    and settings, stored in the database as one asset ([Scenes](#concepts-scenes)).

[Script]{#glossary-script}
:   Code attached to a scene or a container, run by the renderer
    ([Scripts](#editor-scripts)).

[Shared memory]{#glossary-shared-memory}
:   Named values sent to a renderer over the network (TCP, UDP or multicast) that scenes and
    their scripts and plugins read ([Communication](#editor-config-communication)).

[Sharp text]{#glossary-sharp}
:   The default way of drawing texts: resolution-independent outlines instead of triangles
    ([Text](#editor-props-text)).

[Stage]{#glossary-stage}
:   A scene's animation: its directors with their actors, channels, key frames and events
    ([Stage and animation](#editor-stage)).

[Stop point, tag]{#glossary-stop-point}
:   Events of a director: a **stop point** halts it until it is continued, a **tag** names a
    time ([Stop points and actions](#editor-stage-stop-points)).

[Subscene]{#glossary-subscene}
:   A container that shows another scene of the database
    ([Subscene](#editor-props-subscene)).

[Template]{#glossary-template}
:   A scene with a [ControlObject](#glossary-controlobject) whose fields OBC Control fills
    ([Template](#control-action-template)).

[Tile]{#glossary-tile}
:   An action as it is shown on an OBC Control tab ([Tabs and the canvas](#control-canvas)).

[UUID]{#glossary-uuid}
:   The identifier of a file of the database; it stays when the file is renamed or moved
    ([Assets and the database](#concepts-assets)).

[Verb]{#glossary-verb}
:   What OBC Control does with an action: **Execute**, **Continue**, **Update**, **Out** or
    **Preview** ([Verbs](#control-verbs)).

[Workspace]{#glossary-workspace}
:   An arrangement of OBC Editor's panels, saved under a name
    ([Workspaces](#editor-workspaces)).
