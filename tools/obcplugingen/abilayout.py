#!/usr/bin/env python3
"""obcplugingen abi-layout: the golden ABI layout table of the plugin SDK
(specs/plugins/sdk/testing.md SKT A1). Parses obc/plugin.h and obc/plugin_gpu.h,
compiles a probe that prints every struct's size and alignment, every
field's offset and size, every enum value and constant, and the function
order of every interface table, and writes sdk/abi-layout.json.

    abilayout.py <sdk/include> <out.json> [--cc gcc]

A layout change is an ABI change: the table is regenerated only together with
a version change (minor: appended fields / functions / values only).
"""
import json
import os
import re
import subprocess
import sys
import tempfile


def strip_comments(s):
    s = re.sub(r'/\*.*?\*/', '', s, flags=re.S)
    return re.sub(r'//[^\n]*', '', s)


def split_top(body, sep):
    out, depth, cur = [], 0, ''
    for ch in body:
        if ch in '({[':
            depth += 1
        elif ch in ')}]':
            depth -= 1
        if ch == sep and depth == 0:
            out.append(cur)
            cur = ''
        else:
            cur += ch
    if cur.strip():
        out.append(cur)
    return out


def parse(text):
    text = strip_comments(text)
    structs, enums, defines = [], [], []
    for m in re.finditer(r'typedef\s+(struct|union)\s+(\w+)\s*\{', text):
        start = m.end()
        depth, i = 1, start
        while depth:
            if text[i] == '{':
                depth += 1
            elif text[i] == '}':
                depth -= 1
            i += 1
        body = text[start:i - 1]
        fields = []
        for decl in split_top(body, ';'):
            decl = ' '.join(decl.split())
            if not decl:
                continue
            fp = re.search(r'\(\*\s*(\w+)\s*\)', decl)
            if fp:
                fields.append(fp.group(1))
                continue
            if decl.startswith('struct {'):
                name = decl[decl.rindex('}') + 1:].strip()
                fields.append(name)
                continue
            # type declarator[, declarator]
            parts = split_top(decl, ',')
            first = parts[0]
            mm = re.match(r'(.*?)(\w+)\s*(\[[^\]]*\])?\s*$', first)
            fields.append(mm.group(2))
            for p in parts[1:]:
                mm = re.match(r'\s*\**\s*(\w+)', p)
                fields.append(mm.group(1))
        structs.append((m.group(2), fields))
    for m in re.finditer(r'enum\s+(\w+)\s*\{([^}]*)\}', text):
        names = [re.match(r'\s*(\w+)', e).group(1) for e in m.group(2).split(',') if e.strip()]
        enums.append((m.group(1), names))
    for m in re.finditer(r'#define\s+(OBC_(?:IFACE|ERR|OK|PLUGIN_ABI|STAGE_TEMPLATE)\w*)\b', text):
        if '(' not in text[m.end():m.end() + 1]:
            defines.append(m.group(1))
    return structs, enums, defines


def main():
    inc, out = sys.argv[1], sys.argv[2]
    cc = 'gcc'
    if '--cc' in sys.argv:
        cc = sys.argv[sys.argv.index('--cc') + 1]
    text = open(os.path.join(inc, 'obc', 'plugin.h')).read() + open(os.path.join(inc, 'obc', 'plugin_gpu.h')).read()
    structs, enums, defines = parse(text)
    lines = ['#include <obc/plugin_gpu.h>', '#include <stdio.h>', '#include <stddef.h>', 'int main(void) {', 'printf("{\\n");']
    lines.append('printf("\\"structs\\": {\\n");')
    for si, (name, fields) in enumerate(structs):
        lines.append('printf("  \\"%s\\": {\\"size\\": %%zu, \\"align\\": %%zu, \\"fields\\": [\\n", sizeof(%s), _Alignof(%s));' % (name, name, name))
        for fi, f in enumerate(fields):
            comma = ',' if fi + 1 < len(fields) else ''
            lines.append('printf("    [\\"%s\\", %%zu, %%zu]%s\\n", offsetof(%s, %s), sizeof(((%s *)0)->%s));' % (f, comma, name, f, name, f))
        comma = ',' if si + 1 < len(structs) else ''
        lines.append('printf("  ]}%s\\n");' % comma)
    lines.append('printf("},\\n\\"enums\\": {\\n");')
    for ei, (name, names) in enumerate(enums):
        vals = ', '.join('[\\"%s\\", %%lld]' % n for n in names)
        args = ', '.join('(long long)%s' % n for n in names)
        comma = ',' if ei + 1 < len(enums) else ''
        lines.append('printf("  \\"%s\\": [%s]%s\\n", %s);' % (name, vals, comma, args))
    lines.append('printf("},\\n\\"constants\\": [\\n");')
    for di, d in enumerate(defines):
        comma = ',' if di + 1 < len(defines) else ''
        lines.append('printf("  [\\"%s\\", %%lld]%s\\n", (long long)(%s));' % (d, comma, d))
    lines.append('printf("]}\\n"); return 0; }')
    with tempfile.TemporaryDirectory() as tmp:
        src = os.path.join(tmp, 'probe.c')
        exe = os.path.join(tmp, 'probe')
        open(src, 'w').write('\n'.join(lines) + '\n')
        subprocess.check_call([cc, '-std=c11', '-I', inc, src, '-o', exe])
        raw = subprocess.check_output([exe]).decode()
    data = json.loads(raw)
    consts = dict((k, v) for k, v in data['constants'])
    version = '%d.%d' % (consts['OBC_PLUGIN_ABI_MAJOR'], consts['OBC_PLUGIN_ABI_MINOR'])
    data = {'about': 'The golden layout of the OBC plugin ABI %s (SKT A1): sizes, alignments, field offsets and sizes in declaration '
                     'order (the function order of the interface tables), enum values and constants; 64-bit targets. Generated '
                     'by tools/obcplugingen/abilayout.py; tst_pluginabi checks every value at compile time. A minor version only appends.' % version,
            'abi': version, **data}
    with open(out, 'w') as f:
        json.dump(data, f, indent=1)
        f.write('\n')
    print('%d structs, %d enums, %d constants' % (len(data['structs']), len(data['enums']), len(data['constants'])))


if __name__ == '__main__':
    main()
