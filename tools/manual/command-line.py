#!/usr/bin/env python3
# tools/manual/command-line.py [<build-tree>]: the option tables of the command-line reference
# (docs/manual/command-line.md), made again from the `--help` output of every installed
# program of the given build tree (default: build). Each program's part is the text between
# its two marker comments, `<!-- BEGIN command-line <program> … -->` and
# `<!-- END command-line <program> -->`; the rest of the chapter (the explanations and
# links written by hand) stays. Run it at every release, after a change to the options
# (`git diff <last tag> -- src/*/main.cpp src/db/tray/main.cpp tools/obcplugincheck`);
# tests/tst_manual_cli checks that the chapter names every option the programs print.
#
# The programs run offscreen, with private settings folders, and OBC Editor with
# OBC_ENGINE=spawn so that its --help asks no renderer for anything.
import os
import re
import subprocess
import sys
import tempfile

here = os.path.dirname(os.path.abspath(__file__))
root = os.path.dirname(os.path.dirname(here))
chapter = os.path.join(root, "docs", "manual", "command-line.md")
build = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else os.path.join(root, "build"))

# (marker name, program name shown, path in the build tree, extra arguments before --help)
PROGRAMS = [
    ("obc-editor", "obc-editor", "obc-editor", []),
    ("obc-renderer", "obc-renderer", "obc-renderer", []),
    ("obc-db", "obc-db", "src/db/obc-db", []),
    ("obc-db-import-hub", "obc-db", "src/db/obc-db", ["import-hub"]),
    ("obc-db-tray", "obc-db-tray", "src/db/obc-db-tray", []),
    ("obc-control", "obc-control", "obc-control", []),
    ("obc-plugin-check", "obc-plugin-check", "tools/obcplugincheck/obc-plugin-check", []),
]

# Option lines printed without a meaning of their own (OBC Renderer groups some): their
# meaning here, as Markdown. A new line without a meaning stops the script.
MEANINGS = {
    "--log-level debug|info|warning|error, --log-file <file>, --stats <seconds>":
        "the least important messages written; the log file (`off`: none); seconds between "
        "statistics lines ([Logs](#renderer-logs))",
    "--version, --help": "the version; this list",
    "--clock auto|internal|window:<id>|display:<id>":
        "what paces the program: `auto`, the internal clock, or the refresh of a window or a display "
        "output ([Video formats and clock](#renderer-formats))",
    "--bench --bench-scene <scene> [--bench-phase P1|P2] [--bench-seconds <n>] [--bench-warmup <s>] [--bench-out <dir>]":
        "measures the renderer with a scene and writes the frame timings as JSON "
        "([Benchmark](#renderer-options))",
}

CODE = re.compile(r"(`[^`]+`|(?<![\w-])--?[a-zA-Z][a-zA-Z0-9-]*(?:=<[^>]*>)?|\$?OBC_[A-Z_]+|\$XDG_[A-Z_]+[^\s,;)]*|~/[^\s,;)]*)")


def escape(text):
    # Help text as Markdown: options, variables and paths as code; nothing else of it may
    # become emphasis, a link, a table cell border or raw HTML.
    out = []
    for i, part in enumerate(CODE.split(text)):
        if i % 2:
            out.append(part if part.startswith("`") else "`%s`" % part)
            continue
        for c in "\\|*_[]<>`":
            part = part.replace(c, "\\" + c)
        out.append(part)
    return "".join(out)


def split_names(names):
    # "--console, --no-console, -C" → each as code; commas inside brackets stay.
    parts, depth, cur = [], 0, ""
    for c in names:
        if c in "[<(":
            depth += 1
        elif c in "]>)":
            depth -= 1
        if c == "," and depth == 0:
            parts.append(cur.strip())
            cur = ""
        else:
            cur += c
    parts.append(cur.strip())
    return ", ".join(code_words(p) for p in parts if p)


def code_words(text):
    # One option form as code that can wrap in a narrow table cell: words that start a new
    # option ("--bench-scene <scene>", "[--bench-phase P1|P2]") and the choices of "a|b|c"
    # are separate code spans (a pipe inside code would show its escape in the PDF).
    words, depth, cur = [], 0, ""
    for i, c in enumerate(text):
        if c in "[<(":
            depth += 1
        elif c in "]>)":
            depth -= 1
        if c == " " and depth == 0 and text[i + 1:i + 2] in ("-", "["):
            words.append(cur)
            cur = ""
        else:
            cur += c
    words.append(cur)
    return " ".join(" \\| ".join("`%s`" % choice for choice in w.split("|")) for w in words if w)


def run_help(path, extra, name):
    with tempfile.TemporaryDirectory(prefix="obc-cli-") as tmp:
        env = dict(os.environ)
        env.update({
            "QT_QPA_PLATFORM": "offscreen",
            "XDG_CONFIG_HOME": os.path.join(tmp, "config"),
            "XDG_DATA_HOME": os.path.join(tmp, "data"),
            "XDG_STATE_HOME": os.path.join(tmp, "state"),
            "XDG_CACHE_HOME": os.path.join(tmp, "cache"),
            "OBC_DB_DATA": os.path.join(tmp, "db"),
            "OBC_ENGINE": "spawn",
            "OBC_NO_UPDATE_CHECK": "1",
        })
        r = subprocess.run([path] + extra + ["--help"], env=env, capture_output=True, text=True, timeout=60)
    if r.returncode != 0:
        sys.exit("command-line: %s --help failed (%d): %s" % (path, r.returncode, r.stderr.strip()))
    text = r.stdout
    # The usage line names the program as it was called: use its plain name.
    text = re.sub(r"^(Usage|usage): \S+", lambda m: "%s: %s" % (m.group(1), name), text, count=1, flags=re.M)
    return text


def render(text, name):
    lines = text.rstrip("\n").split("\n")
    out = []
    usage = lines.pop(0)
    out.append("**Usage:** `%s`" % usage.split(":", 1)[1].strip())
    out.append("")
    rows = []          # (names, meaning) of the current group
    group_kind = None  # "Option" or "Argument"
    para = []

    def flush_para():
        if para:
            out.append(escape(" ".join(para)))
            out.append("")
            para.clear()

    def flush_rows():
        if rows:
            out.append("| %s | Meaning |" % group_kind)
            out.append("|--------------------------------|--------------------------------------------------|")
            for names, meaning in rows:
                out.append("| %s | %s |" % (split_names(names), meaning))
            out.append("")
            rows.clear()

    for line in lines:
        if not line.strip():
            flush_para()
            continue
        indented = line.startswith(" ")
        stripped = line.strip()
        if not indented and stripped.endswith(":") and len(stripped) < 70:
            # A group heading: "Options:", "Arguments:", "Outputs:", "Configuration (…):".
            flush_para()
            flush_rows()
            title = stripped[:-1]
            group_kind = "Argument" if title == "Arguments" else "Option"
            if title not in ("Options", "Arguments"):
                m = re.match(r"^(.*?)\s*\((.*)\)$", title)
                out.append("**%s** (%s)" % (m.group(1), escape(m.group(2))) if m else "**%s**" % title)
                out.append("")
            continue
        if indented and group_kind:
            m = re.match(r"^\s{1,4}(\S.*?)(?:\s{2,}(\S.*))?$", line)
            if stripped.startswith("-") or (group_kind == "Argument" and len(line) - len(line.lstrip()) <= 4):
                names, meaning = m.group(1).strip(), (m.group(2) or "").strip()
                if not meaning:
                    if names not in MEANINGS:
                        sys.exit("command-line: %s: no meaning for %r (add it to MEANINGS)" % (name, names))
                    rows.append([names, MEANINGS[names]])
                else:
                    rows.append([names, escape(meaning)])
                continue
            # The next line of the last option's meaning.
            if rows:
                rows[-1][1] += " " + escape(stripped)
                continue
        flush_rows()
        para.append(stripped)
    flush_para()
    flush_rows()
    while out and not out[-1]:
        out.pop()
    return out


def main():
    with open(chapter, encoding="utf-8") as f:
        text = f.read()
    for marker, name, rel, extra in PROGRAMS:
        path = os.path.join(build, rel)
        if not os.access(path, os.X_OK):
            sys.exit("command-line: %s is missing (build the tree first)" % path)
        body = render(run_help(path, extra, name), name)
        begin = "<!-- BEGIN command-line %s: made by tools/manual/command-line.py -->" % marker
        end = "<!-- END command-line %s -->" % marker
        i, j = text.find(begin), text.find(end)
        if i < 0 or j < i:
            sys.exit("command-line: the markers of %s are missing in %s" % (marker, chapter))
        text = text[:i + len(begin)] + "\n" + "\n".join(body) + "\n" + text[j:]
    with open(chapter, "w", encoding="utf-8") as f:
        f.write(text)
    print("command-line: %s updated from %s" % (os.path.relpath(chapter, root), build))


if __name__ == "__main__":
    main()
