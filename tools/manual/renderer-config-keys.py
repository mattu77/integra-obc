#!/usr/bin/env python3
# tools/manual/renderer-config-keys.py [<obc-renderer>]: the tables of every key of OBC
# Renderer's configuration file in docs/manual/renderer.md, made again from
# `obc-renderer --help-config` (default program: build/obc-renderer). The tables are the
# text between the two marker comments of renderer.md; the rest of the chapter stays.
# Run it at release time after a change to the keys (src/renderer/RendererConfig.cpp);
# tests/tst_renderer_config checks that the chapter lists every key.
import os
import re
import subprocess
import sys

here = os.path.dirname(os.path.abspath(__file__))
root = os.path.dirname(os.path.dirname(here))
chapter = os.path.join(root, "docs", "manual", "renderer.md")
program = sys.argv[1] if len(sys.argv) > 1 else os.path.join(root, "build", "obc-renderer")
BEGIN = "<!-- BEGIN renderer-config-keys: made by tools/manual/renderer-config-keys.py -->"
END = "<!-- END renderer-config-keys -->"

# The sections of the file, in the order of --help-config, with a line about each.
SECTIONS = {
    "program": "The program: its format, its clock, the scenes loaded at start, quality.",
    "hub": "The database (asset server) the renderer loads scenes and assets from.",
    "assets": "Scenes from a local folder instead of a database.",
    "snapshot": "Pictures saved by the RENDERER SNAPSHOT command.",
    "log": "The log file and the terminal output.",
    "render": "The graphics card and the graphics API.",
    "process": "The process: its start mode and its life with an editor.",
    "gui": "The editor ports: how OBC Editor connects.",
    "view": "The view channel: the picture of the editors' Scene Editor and program monitor.",
    "console": "The console window.",
    "communication": "The command port and the other command ports.",
    "shm": "Shared-memory values: data sent to the scenes over the network.",
    "feedback": "Command feedback: events sent to control programs over UDP.",
    "mux": "MUX sessions: control programs with their own or shared scenes.",
    "preview": "Still previews of scenes.",
    "livein": "Live, Clip and GFX channels without a picture.",
    "clipin": "The clip players of the Clip channels.",
}
SUBSECTIONS = [
    ("[output.<id>] type = window", "**\\[output.*name*\\]** with `type = window`: a window output."),
    ("[output.<id>] type = srt | rtmp", "**\\[output.*name*\\]** with `type = srt` or `type = rtmp`: a stream output; `type` and `enabled` as for a window, and:"),
    ("[output.<id>] type = display", "**\\[output.*name*\\]** with `type = display`: a display output (a connector taken from the desktop); `type` and `enabled` as for a window, and:"),
    ("[livein.<n>]", "**\\[livein.*n*\\]**, *n* = 1 … 32: the source of Live channel *n*."),
]


CODE = re.compile(r"(--[a-z][a-z-]*|\$XDG_[A-Z_]+[^\s,;)]*)")


def escape(text):
    # Markdown in a table cell: options and paths as code; no pipes, emphasis, links or raw
    # HTML from the rest of the help text.
    out = []
    for i, part in enumerate(CODE.split(text)):
        if i % 2:
            out.append("`%s`" % part)
            continue
        for c in "\\|*[]<>`":
            part = part.replace(c, "\\" + c)
        out.append(part)
    return "".join(out)


def default_cell(value):
    return "`%s`" % value if value else "*(empty)*"


def table(rows):
    out = ["| Key | Default | Meaning |", "|-----------------------------|-------------------------|----------------------------------------------|"]
    for key, value, meaning in rows:
        if not meaning:
            sys.exit("renderer-config-keys: %s has no meaning in --help-config" % key)
        out.append("| `%s` | %s | %s |" % (key, default_cell(value), escape(meaning)))
    return out


def main():
    text = subprocess.run([program, "--help-config"], check=True, capture_output=True, text=True).stdout
    top = {}      # section -> rows
    subs = {}     # subsection header -> rows
    current = None
    for line in text.splitlines():
        m = re.match(r"^  (\[[^\]]+\][^,:]*)", line)
        if m:
            current = next((h for h, _ in SUBSECTIONS if line.strip().startswith(h)), None)
            if current is None:
                sys.exit("renderer-config-keys: unknown section line: " + line)
            subs[current] = []
            continue
        m = re.match(r"^( {2,4})(\S+) = (.*?)(?: {4}; (.*))?$", line)
        if not m:
            continue
        indent, key, value, meaning = m.group(1), m.group(2), m.group(3).strip(), (m.group(4) or "").strip()
        if len(indent) == 2:
            section, name = key.split(".", 1)
            if section not in SECTIONS:
                sys.exit("renderer-config-keys: no description of the section [%s]" % section)
            top.setdefault(section, []).append((name, value, meaning))
        else:
            subs[current].append((key, value, meaning))
    out = [BEGIN, ""]
    for section, rows in top.items():
        out += ["**\\[%s\\]** %s" % (section, SECTIONS[section]), ""] + table(rows) + [""]
    for header, line in SUBSECTIONS:
        out += [line, ""] + table(subs.get(header, [])) + [""]
    out.append(END)
    with open(chapter, encoding="utf-8") as f:
        doc = f.read()
    if BEGIN not in doc or END not in doc:
        sys.exit("renderer-config-keys: the markers are missing in " + chapter)
    head, rest = doc.split(BEGIN, 1)
    _, tail = rest.split(END, 1)
    with open(chapter, "w", encoding="utf-8") as f:
        f.write(head + "\n".join(out) + tail)
    print("renderer-config-keys: %d keys in %s" % (sum(len(r) for r in top.values()) + sum(len(r) for r in subs.values()), chapter))


if __name__ == "__main__":
    main()
