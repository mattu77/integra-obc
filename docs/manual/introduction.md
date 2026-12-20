# Introduction {#introduction}

Integra OBC is a set of programs for real-time broadcast graphics: you build scenes in
**OBC Editor**, keep them in **OBC Database**, play them out with **OBC Renderer** and drive
them live from **OBC Control**. The programs open and save scenes in the formats of the Viz
Artist and Viz Engine family, speak the engine's command language and the Graphic Hub
network protocol, so they work together with existing scenes, control systems and asset
servers.

## The programs {#introduction-programs}

| Program | What it does |
|---|---|
| **OBC Editor** | The scene editor: scene tree, property editors, stage and animation, scripts, the database browser (Asset View), the On Air page. It starts a renderer of its own and shows its picture. |
| **OBC Renderer** | The real-time renderer for Legacy (V3) and Modern (V4) scenes. It is controlled over TCP (the command port, 6100 by default) and sends its picture to windows, dedicated displays and SRT or RTMP streams. |
| **OBC Database** | The asset server: scenes, images, fonts, materials and geometries in folders, with users and rights. It has a web interface and a tray icon, and other Graphic Hub clients can use it. |
| **OBC Control** | The operator's panel: tiles of actions (take a scene, start an animation, change a text …) fired at one or more renderers, with keyboard shortcuts and Program / Preview channels. |

Plugins — geometries, container and scene functions, shaders — are loadable modules. The
plugin SDK (a separate package) builds new ones.

## About this manual {#introduction-manual}

The manual comes with every program: press **F1** for the page of the panel or window you
are working in, or choose **OBC Manual** in the program's menu. It is also published as a
PDF with each release.

[Installation](#installation) explains how to install the programs on Linux, Windows and
macOS. [Concepts](#concepts) introduces the ideas the other chapters use. The chapters on
the programs follow; the [command-line reference](#command-line) and the
[plugin reference](#plugins) close the manual.

Integra OBC is under development: not every function of the programs it is compatible
with is available yet, and the release notes say what each version adds.

Integra OBC is free software, distributed under the GNU General Public License, version 3
(GPL-3.0-only), without any warranty. It contains no licence keys, dongles, activation or
watermarks.

::: note
Integra OBC is an independent project and is not affiliated with or endorsed by Vizrt.
Viz Artist, Viz Engine and Viz Graphic Hub are products of Vizrt.
:::
