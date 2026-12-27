#!/usr/bin/env python3
"""obcplugingen descriptors: the parameter declarations of a converted plugin
class as C++ source, from the recorded catalogue (specs/plugins/sdk/migration.md
SKM§3.2). A developer tool, not a build step: the output is reviewed and
committed into each module (plugins/<kind>/<Name>/<Name>Params.h).

    descriptors.py <catalog-5.3.json> <KIND> <Name> [--extra-points N] > <Name>Params.h

KIND: GEOM, FUNCTION, SHADER or RENDERER_SHADER (the catalogue's). Names, labels, kinds, defaults,
ranges, items with their exact spacing, string widths, display name, folder and
engine tags are copied; every number is printed so that it parses to the
recorded value exactly.
"""
import json
import re
import sys


def entries(reply):
    """Top-level brace groups of a PARAMETER reply, tokenised (P§11.3)."""
    out = []
    i = 0
    while i < len(reply):
        if reply[i] != '{':
            i += 1
            continue
        j, depth, quoted = i + 1, 1, False
        while j < len(reply) and depth:
            ch = reply[j]
            if ch == '\\':
                j += 2
                continue
            if ch == '"':
                quoted = not quoted
            elif not quoted and ch == '{':
                depth += 1
            elif not quoted and ch == '}':
                depth -= 1
            j += 1
        inner = reply[i + 1:j - 1]
        i = j
        toks, k = [], 0
        while k < len(inner):
            if inner[k].isspace():
                k += 1
                continue
            if inner[k] == '"':
                v, k = '', k + 1
                while k < len(inner) and inner[k] != '"':
                    if inner[k] == '\\':
                        k += 1
                    v += inner[k]
                    k += 1
                toks.append(('s', v))
                k += 1
            else:
                e = k
                while e < len(inner) and not inner[e].isspace():
                    e += 1
                toks.append(('w', inner[k:e]))
                k = e
        out.append((inner, toks))
    return out


def cstr(s):
    return '"' + s.replace('\\', '\\\\').replace('"', '\\"').replace('\n', '\\n').replace('\t', '\\t') + '"'


def num(text):
    v = float(text)
    r = repr(v)
    if 'e' in r or 'inf' in r:
        return r.replace('inf', 'HUGE_VAL')
    return r if '.' in r else r + '.0'


def groups(cat, kind, name):
    key = {'GEOM': 'GEOM GET_BUILT_IN_GROUPS NO_VIP_NAME INCLUDE_DISPLAY_NAME',
           'FUNCTION': 'FUNCTION GET_BUILT_IN_GROUPS PLUGINTYPE_CONTAINER NO_VIP_NAME INCLUDE_DISPLAY_NAME',
           'SHADER': 'SHADER GET_BUILT_IN_GROUPS PLUGINTYPE_SHADER NO_VIP_NAME INCLUDE_DISPLAY_NAME',
           'RENDERER_SHADER': 'RENDERER_SHADER_PLUGIN GET_BUILT_IN_GROUPS PLUGINTYPE_SHADER NO_VIP_NAME INCLUDE_DISPLAY_NAME'}[kind]
    keys = [key]
    if kind == 'FUNCTION':  # scene plugins are listed in the scene-plugin group
        keys.append('FUNCTION GET_BUILT_IN_GROUPS PLUGINTYPE_SCENE NO_VIP_NAME INCLUDE_DISPLAY_NAME')
    for k in keys:
        reply = cat['groups'].get(k, '')
        m = re.search(r'\{ ?BUILT_IN\*%s\*%s \{([^}]*)\} \{([^}]*)\} \{([^}]*)\}\}' % (kind, re.escape(name)), reply)
        if m:
            return m.group(1), m.group(2), m.group(3)
    return None, None, ''


def main():
    args = sys.argv[1:]
    extra = 0
    if '--extra-points' in args:
        i = args.index('--extra-points')
        extra = int(args[i + 1])
        del args[i:i + 2]
    cat = json.load(open(args[0]))
    kind, name = args[1], args[2]
    cid = 'BUILT_IN*%s*%s' % (kind, name)
    c = cat['classes'][cid]
    folder, display, engines = groups(cat, kind, name)
    lines = []
    enum = []
    for inner, toks in entries(c['parameter']):
        pname, label, ptype = toks[0][1], toks[1][1], toks[2][1]
        rest = toks[3:]
        enum.append('P_' + pname)
        a = '%s, %s' % (cstr(pname), cstr(label))
        if ptype in ('FLOAT', 'INT'):
            fn = 'floatParam' if ptype == 'FLOAT' else 'intParam'
            lines.append('obc::%s(%s, %s, %s, %s)' % (fn, a, num(rest[0][1]), num(rest[1][1]), num(rest[2][1])))
        elif ptype == 'BOOL':
            lines.append('obc::boolParam(%s, %s)' % (a, 'true' if rest[0][1] == '1' else 'false'))
        elif ptype == 'RADIO':
            items = ', '.join(cstr(t[1]) for t in rest[1:])
            lines.append('obc::radioParam(%s, %s, {%s})' % (a, rest[0][1], items))
        elif ptype == 'COLOR':
            v = int(rest[0][1])
            rgba = [((v >> s) & 0xff) for s in (0, 8, 16, 24)]
            lines.append('obc::colorParam(%s, %s)' % (a, ', '.join('%sf' % repr(x / 255.0) for x in rgba)))
        elif ptype == 'STRING':
            lines.append('obc::stringParam(%s, %s, %s, %s, %s)' % (a, cstr(rest[0][1]), rest[1][1], rest[2][1], cstr(rest[3][1])))
        elif ptype == 'TEXT':
            lines.append('obc::textParam(%s, %s, %s, %s)' % (a, cstr(rest[0][1]), rest[1][1], rest[2][1]))
        elif ptype == 'CONTAINER':
            lines.append('obc::containerParam(%s)' % a)
        elif ptype == 'IMAGE':
            lines.append('obc::imageParam(%s)' % a)
        elif ptype == 'PUSHBUTTON':
            lines.append('obc::buttonParam(%s)' % a)
        elif ptype == 'LIST':
            # The items follow default, width, height (P§11.3); the exact entry as the descriptor.
            items = ', '.join(cstr(t[1]) for t in rest[3:])
            lines.append('obc::Param(OBC_PARAM_LIST, %s).range(%s, 0, 0).options({%s}).descriptor(%s)' % (a, rest[0][1], items, cstr(inner.strip())))
        elif ptype == 'FILE':
            # ABI 1.7 (PB4H§0): the stored FILE kind 7; "" "<default directory>" "<filter>".
            lines.append('obc::fileParam(%s, %s, %s)' % (a, cstr(rest[1][1]), cstr(rest[2][1])))
        elif ptype == 'DROPDOWN':
            # ABI 1.7: the stored DROPDOWN kind 31; default, width, height, items.
            items = ', '.join(cstr(t[1]) for t in rest[3:])
            lines.append('obc::dropdownParam(%s, %s, %s, %s, {%s})' % (a, rest[0][1], rest[1][1], rest[2][1], items))
        elif ptype == 'SLIDER_FLOAT':
            lines.append('obc::sliderParam(%s, %s, %s, %s, %s)' % (a, num(rest[0][1]), num(rest[1][1]), num(rest[2][1]), rest[3][1]))
        else:
            lines.append('obc::Param(OBC_PARAM_%s, %s).descriptor(%s)' % (ptype, a, cstr(inner.strip())))
    ns = name if re.match(r'^[A-Za-z_]', name) else 'P' + name
    out = []
    out.append('// Generated by tools/obcplugingen/descriptors.py from the recorded catalogue')
    out.append('// (specs/native/vectors/catalog/catalog-5.3.json, %s); reviewed (SKM§3.2).' % cid)
    out.append('#pragma once')
    out.append('')
    out.append('#include <obc/plugin.hpp>')
    out.append('')
    out.append('#include <cmath>')
    out.append('')
    out.append('namespace obc::plugins::%s {' % ns)
    out.append('')
    out.append('constexpr const char *Name = %s;' % cstr(name))
    out.append('constexpr const char *DisplayName = %s;' % cstr(display if display is not None else c.get('display_name', '')))
    out.append('constexpr const char *Folder = %s;' % cstr(folder or ''))
    bits = [('OBC_ENGINE_V3' if e == 'V3' else 'OBC_ENGINE_V4') for e in engines.split()]
    out.append('constexpr uint32_t EnginesListed = %s;' % (' | '.join(bits) if bits else '0'))
    out.append('')
    if enum:
        out.append('enum Param : uint32_t {')
        for e in enum:
            out.append('    %s,' % e)
        if extra:
            out.append('    P_ExtraPoints, // the hidden control points beyond the descriptor (SKM§3.4)')
        out.append('    ParamCount = %s' % (('P_ExtraPoints + %d' % (3 * extra)) if extra else str(len(enum))))
        out.append('};')
        out.append('')
    out.append('inline const obc::ParamList &params()')
    out.append('{')
    out.append('    static const obc::ParamList list = [] {')
    out.append('        obc::ParamList l{')
    for ln in lines:
        out.append('            %s,' % ln)
    out.append('        };')
    if extra:
        out.append('        return l;')
    else:
        out.append('        return l;')
    out.append('    }();')
    out.append('    return list;')
    out.append('}')
    out.append('')
    out.append('} // namespace obc::plugins::%s' % ns)
    print('\n'.join(out))


if __name__ == '__main__':
    main()
