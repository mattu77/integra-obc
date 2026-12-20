# The user manual: tools and release steps

The manual's chapters are Pandoc Markdown in `docs/manual/` (order in
`docs/manual/chapters.txt`, pictures in `docs/manual/images/`). The scripts here make the
generated parts, the pictures and the PDF. Everything runs offscreen with private settings
folders in a temporary directory; nothing outside it and `docs/manual/` is changed.

## At every release

Build both trees first (`cmake --build build -j16`, `cmake --build build-own -j16`). Then:

1. **Option tables** — `tools/manual/command-line.py build` remakes the option tables of
   `command-line.md` from every program's `--help` (`tests/tst_manual_cli` checks that the
   chapter names every option).
2. **Renderer configuration keys** — `tools/manual/renderer-config-keys.py build/obc-renderer`
   remakes the key tables of `renderer.md` from `obc-renderer --help-config`
   (`tests/tst_renderer_config` checks them).
3. **Plugin reference** — describe new plugins (and the meaning of each new parameter) in
   `docs/manual/plugin-descriptions.txt` first, then:
   * `tools/manual/plugin-thumbs.sh build-own` — the geometry pictures
     (`plugins-geometry-<category>.png`);
   * `tools/manual/plugin-reference.py build-own` — the generated part of
     `plugin-reference.md`. `--check` only reports (exit status 1) when the chapter is out of
     date or a plugin has no description. `tests/tst_manual` fails on a parameter row
     without a meaning.
4. **Pictures** — `tools/manual/shots.sh build` remakes the pictures of the four programs
   (OBC Editor `--doc-shots`, OBC Renderer's console, the database tray and web
   interface, OBC Control and its web panel; the web pictures need PyQt6 WebEngine).
   `OBC_SHOTS_ONLY=editor,renderer,database,control` limits it to some programs,
   `OBC_SHOTS_PORT` moves its private ports, `OBC_SHOTS_KEEP=1` keeps its logs. Check the
   diff of `docs/manual/images/` before committing.
5. **HTML** — the build makes it when pandoc is found (`-DOBC_BUILD_MANUAL=AUTO`, target
   `obc_manual`, output `<build>/manual/`); the packaging scripts pass
   `-DOBC_BUILD_MANUAL=ON` so that a missing pandoc stops the build.
6. **PDF** — `tools/manual/build-pdf.sh <out-dir>` makes
   `<out-dir>/integra-obc-manual-<version>.pdf` (pandoc, XeLaTeX, DejaVu or Noto fonts).
   Attach it to the GitHub release, and give it to the packages:
   `OBC_MANUAL_PDF=<file> packaging/build-linux.sh …` (CMake: `-DOBC_MANUAL_PDF=<file>`),
   installed as `share/obc/manual/integra-obc-manual.pdf`.
7. **Tests** — `ctest -R manual` in both trees: links, anchors, context-help ids, plugin
   anchors and meanings, command-line options.

## The scripts

| Script | Makes |
|---|---|
| `shots.sh` | The pictures of the programs (`docs/manual/images/*.png`). |
| `web-shots.py`, `control-web-shots.py` | The database web interface and OBC Control's web panel (called by `shots.sh`). |
| `plugin-thumbs.sh` | The geometry plugin grids. |
| `plugin-reference.py` | The plugin reference from the plugins' own parameter lists and `plugin-descriptions.txt`. |
| `command-line.py` | The option tables of the command-line reference. |
| `renderer-config-keys.py` | The renderer's configuration key tables. |
| `build-pdf.sh` | The PDF. |
| `manual.lua`, `template.html`, `manual.css` | The Pandoc filter (anchors, links between chapters, the PDF), the HTML page and its style. |
