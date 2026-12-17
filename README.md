<div align="center">
  <img src="packaging/icons/fun.integra.obc-editor.svg" alt="Integra OBC icon" width="160" />
  <h1 align="center">Integra OBC</h1>
  <h4 align="center">Scene editor, renderer and asset database for broadcast graphics.</h4>
</div>

<p align="center">
  <a href="https://github.com/mattu77/integra-obc/releases/latest"><img alt="Latest release" src="https://img.shields.io/github/v/release/mattu77/integra-obc?style=for-the-badge&color=70a5e0"></a>
  <a href="https://github.com/mattu77/integra-obc/releases"><img alt="Downloads" src="https://img.shields.io/github/downloads/mattu77/integra-obc/total?style=for-the-badge&color=3d6fb0"></a>
  <a href="LICENSE"><img alt="Licence: GPL-3.0" src="https://img.shields.io/github/license/mattu77/integra-obc?style=for-the-badge&color=555"></a>
</p>

<p align="center">
  <a href="https://github.com/mattu77/integra-obc/releases/latest"><img alt="Download for Linux" src="https://img.shields.io/badge/Download-Linux-c94f1c?style=for-the-badge"></a>
  <a href="https://github.com/mattu77/integra-obc/releases/latest"><img alt="Download for Windows" src="https://img.shields.io/badge/Download-Windows-0067b8?style=for-the-badge"></a>
  <a href="https://github.com/mattu77/integra-obc/releases/latest"><img alt="Download for macOS" src="https://img.shields.io/badge/Download-macOS-555555?style=for-the-badge"></a>
  <br>
  <sub>Fedora 44 and 45 · Ubuntu 26.04 and 24.04 · Arch Linux · AppImage · Windows installer · macOS disk images (Apple silicon, Intel) · 64-bit · free software, GPL v3</sub>
</p>

![OBC Editor with the simple_vs demo studio open](docs/images/obc-editor.png)

## About

Integra OBC is an independent, interoperable implementation of the functions of Vizrt's Viz Artist, Viz Engine
and Viz Graphic Hub. It opens and saves their scenes, speaks the engine's command language and the hub's network
protocol, and has four programs:

| Program | What it does |
|---|---|
| **OBC Editor** | Scene editor: scene tree, properties, stage and animation, scripts, asset browser, On Air page. |
| **OBC Renderer** | Real-time renderer for classic (V3) and V4 scenes, controlled on TCP 6100 with the engine's external commands. Outputs to windows, dedicated displays, SRT and RTMP. |
| **OBC Database** | Asset server compatible with Graphic Hub clients, with a web interface and a tray application. |
| **OBC Control** | Operator panel: tiles of actions (scene takes, directors, command lists, groups) fired at renderers or Viz Engines on their command port, with keyboard shortcuts and Program / Preview channels. |

Plugins (geometries, container and scene functions, shaders) are loadable modules; an SDK for writing your own is
included.

### OBC Control

OBC Control is the operator's program: a project of action tiles that drive one or more renderers (OBC Renderer or
Viz Engine) over their command port.

- **Actions:** scene load and take, directors and the stage, visibility, transformation, text, image, alpha, camera,
  scene out, renderer cleanup, free command lists, and groups that run several actions together.
- **Templates:** point a template action at a scene with a Control Object and OBC Control reads its fields and builds
  the form for you: text, numbers, images and more. Fields can also be shown and edited on the tile itself.
- **Builder and On Air modes:** lay tiles out on a free grid in tabs, resize them, group them, give them colours and
  keyboard shortcuts. On Air locks the layout so that only execution and field values remain.
- **Program and Preview channels:** Ctrl+click sends an action to Preview. In Builder mode, edits go to the
  Preview renderer at once, so you see a change before taking it.
- **Comfortable editing:** numeric fields change by dragging, as in the editor; scenes, images and containers are
  picked from the OBC Database and the scene tree.
- **Projects:** saved as local files or in the OBC Database. OBC Editor lists database projects and opens them in OBC
  Control. File → Open Recent lists both kinds, and the last project can reopen at start.
- **Remote control:** an optional REST API (for Bitfocus Companion and similar tools) and a web panel that shows the
  On Air tiles in a browser, both off by default, with an optional token or password.

> **Not production ready.** The project is roughly 25–30% complete. A lot of features are missing or do not work
> as intended.

Integra OBC contains no licensing of any kind: no licence keys, dongles, activation or watermarks.

## Platforms

| | Linux | Windows | macOS |
|---|---|---|---|
| OBC Editor | ✅ | ✅ | ✅ |
| OBC Renderer | ✅ | ✅ | ✅ |
| OBC Database | ✅ | ✅ | ✅ |
| OBC Control | ✅ | ✅ | ✅ |
| Packages | `.rpm` (Fedora 44 and 45), `.deb` (Ubuntu 26.04 and 24.04), `.pkg.tar.zst` (Arch Linux), AppImage (other distributions as new as Ubuntu 24.04) | installer | `.dmg`: Apple silicon (macOS 27.2 or newer), Intel (macOS 15 or newer) |

All builds are 64-bit (x86-64; arm64 on Apple silicon Macs). The renderer needs a Vulkan driver or OpenGL 3.3 (Metal on macOS).

## Install

Packages are attached to the [releases](https://github.com/mattu77/integra-obc/releases). One package,
`integra-obc`, holds the editor, the renderer, the database, OBC Control and the plugins; `integra-obc-sdk` is the optional
plugin SDK. After installing, start **OBC Database** from the menu (it offers to create a database on a new
machine), then **OBC Editor**.

On Arch Linux, install the attached `.pkg.tar.zst` files with `sudo pacman -U`, or build them from the release tag
with `makepkg -si` in [`packaging/arch`](packaging/arch/PKGBUILD).

The Ubuntu 24.04 package and the AppImage carry their own Qt and FFmpeg (24.04's Qt is older than OBC needs).
The AppImage holds all five programs (`obc-control` is OBC Control). Make it executable and run it for the editor;
name another program first for the rest, for example `./IntegraOBC-<version>-x86_64.AppImage obc-db serve` or
`… obc-renderer`. It installs no menu entries and no service.

On macOS, open the `.dmg` for your Mac (`arm64` for Apple silicon, `x86_64` for Intel) and drag **OBC Editor** (and **OBC Control**, a separate app) to Applications. The editor's app holds the other programs: OBC Renderer, OBC
Database (`/Applications/OBC Editor.app/Contents/MacOS/obc-db serve`) and its tray (`obc-db-tray`) are in
`Contents/MacOS`. It is not notarised: the first start is blocked, allow it in System Settings → Privacy &
Security → Open Anyway.

## Build

Needs CMake ≥ 3.24, Ninja, a C++20 compiler, Qt ≥ 6.5 (with Shader Tools), libxcb and zlib; FFmpeg is optional.

```sh
cmake -B build -G Ninja
cmake --build build
ctest --test-dir build --output-on-failure
./build/obc-editor
```

## Documentation

- [Building, running and developing](docs/development.md): requirements in detail, Windows build, packages,
  command-line tools, environment variables, architecture.
- [Provenance](docs/provenance.md): what the implementation is based on and what this repository contains.
- [Milestone notes](docs/status.md): what each milestone delivered and how it was checked.
- Plugin SDK: [`sdk/`](sdk/).

## Provenance

Integra OBC is an independent project, not affiliated with or endorsed by Vizrt. Viz Artist, Viz Engine and Viz
Graphic Hub are products of Vizrt. This repository contains no Vizrt code, binaries, icons, images, fonts or
documentation text. The implementation is based on the vendor's public documentation, on observing a licensed
copy at work, and in a few places on a limited static reading for interoperability; see
[Provenance](docs/provenance.md).

## Contact

Mateusz Ryczko, <mateusz@integra.fun>

## License

GNU General Public License, version 3 (GPL-3.0-only); see [LICENSE](LICENSE).
Copyright (C) 2026 INTEGRA Mateusz Ryczko. No warranty. Third-party components keep their own licences:
Qt (LGPL-3.0), Qt Advanced Docking System (LGPL-2.1), HarfBuzz (MIT; OBC Renderer shapes text with it — the system's library on
Linux, a copy in the Windows installer and the macOS disk image) and, in the Windows installer and the macOS disk image, FFmpeg (GPL-3.0-or-later).
