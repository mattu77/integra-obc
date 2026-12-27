#!/usr/bin/env python3
"""tools/manual/plugin-reference.py [<build-dir>] [--json <describe.json>] [--check]

Writes the generated part of docs/manual/plugin-reference.md: one section per plugin that
Integra OBC ships, grouped as the Plugins panel shows them (kind, then category), each with
its display name, class, category, pipelines, description and a table of the parameters
its editor page shows.

  * The facts (names, categories, pipelines, parameters, defaults, ranges, choices) come
    from the plugins themselves: `obc-plugin-check --describe` over the bundles of a build
    tree (<build-dir>/plugins/*.obcplugin, default build-own/), or from a JSON file it wrote
    (--json).
  * The words (what a plugin does, how complete it is in OBC, what a parameter means) are
    written by hand in docs/manual/plugin-descriptions.txt (format at its top). A parameter
    without a meaning there gets the common meaning of its label (COMMON below) or none.
  * Geometry thumbnails: docs/manual/images/plugins-geometry-<category>.png when present
    (tools/manual/plugin-thumbs.sh makes them).

Only the text between the BEGIN/END GENERATED markers of plugin-reference.md is replaced;
the rest of the chapter is written by hand. --check: exit status 1 when the file would
change or a plugin has no description (for the release checklist), nothing written.

Run it at every release, after a build: tools/manual/plugin-reference.py build-own
"""
import json
import os
import re
import struct
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
CHAPTER = os.path.join(ROOT, 'docs', 'manual', 'plugin-reference.md')
DESCRIPTIONS = os.path.join(ROOT, 'docs', 'manual', 'plugin-descriptions.txt')
IMAGES = os.path.join(ROOT, 'docs', 'manual', 'images')
BEGIN = '<!-- BEGIN GENERATED: tools/manual/plugin-reference.py -->'
END = '<!-- END GENERATED -->'

# The kinds in the order of the Plugins panel's kind filter, with the chapter's section ids.
KINDS = [
    ('GEOMETRY', 'Geometry plugins', 'plugins-geometry',
     'Geometry plugins give a container its shape. A container has at most one geometry; adding another '
     'replaces it. They are listed under *Geometry* in the Plugins panel.'),
    ('CONTAINER_FUNCTION', 'Container plugins', 'plugins-container',
     'Container plugins (functions) act on their container and its sub-containers: they move, scale, '
     'arrange, count, link data or animate text. A container can have several. They are listed under '
     '*Container* in the Plugins panel; the dot in their icon switches them on and off.'),
    ('SCENE_FUNCTION', 'Scene plugins', 'plugins-scene',
     'Scene plugins belong to the whole scene, not to one container (a background image, the scene\'s '
     'data fields, presets). They are listed under *Scene* in the Plugins panel; scenes that have them keep '
     'and run them.'),
    ('SHADER', 'Shader plugins', 'plugins-shader',
     'Shader plugins change how a container is drawn, pixel by pixel. They are classic shaders of the '
     'Legacy pipeline: the Plugins panel lists them in Legacy scenes only (Multi Texture in both). '
     'They are listed under *Shader* in the Plugins panel.'),
    ('RENDERER_SHADER', 'Material plugins', 'plugins-material',
     'Material plugins are the material of a container in the Modern pipeline: they draw the container '
     'in their own way, in place of its geometry. The Plugins panel lists them in Modern scenes only, '
     'under *Shader*; a container has at most one.'),
]

# Plugins the editor offers in Modern scenes as OBC extensions (src/model/PluginCatalog.cpp).
EXTENSIONS_MODERN = {'2DRibbon', '2DPatch'}

TYPE_NAMES = {
    'FLOAT': 'number', 'SLIDER_FLOAT': 'number (slider)', 'INT': 'integer', 'SLIDER_INT': 'integer (slider)',
    'BOOL': 'on/off', 'COLOR': 'color', 'RADIO': 'choice', 'DROPDOWN': 'choice (list)', 'LIST': 'list',
    'HLIST': 'list', 'STRING': 'text', 'TEXT': 'text (several lines)', 'PUSHBUTTON': 'button',
    'CONTAINER': 'container', 'IMAGE': 'image', 'FONT': 'font', 'FILE': 'file', 'DIRECTORY': 'folder',
}

# Meanings of labels that mean the same in every plugin that has them (families of plugins
# share their first parameters). A plugin's own meaning (plugin-descriptions.txt) wins.
COMMON = {
    # The Data plugins (DataPool family).
    'Field Name': 'The DataPool field the plugin reads.',
    'Notify Only On Change': 'React only when the field\'s value changes, not on every assignment.',
    'Use Other Container': 'Act on another container instead of this one.',
    'Which': 'Which other container: the parent, a child, … (with Use Other Container).',
    'Remote Container': 'The other container (with Use Other Container).',
    'Use Conversion Table': 'Map the value through a conversion table first.',
    'Conversion Table Name': 'The conversion table (OBC does not read conversion table files).',
    'Data Min': 'The data value that maps to the minimum.',
    'Data Max': 'The data value that maps to the maximum.',
    'Value Min': 'The value written for Data Min.',
    'Value Max': 'The value written for Data Max.',
    'Clamp': 'Keep the result between the minimum and the maximum.',
    'Incremental Change': 'Add the value to the current one instead of replacing it.',
    'Prefix': 'Text put before the value.',
    'Suffix': 'Text put after the value.',
    'Format': 'How the value is read (one number, a vector, …).',
    'Type String (View Only)': 'The structure of the type, for reading only.',
    'Parameter Type': 'Where the parameter is: a built-in property, a geometry, a function plugin, …',
    'Function Name': 'The plugin that has the parameter.',
    'Parameter Name': 'The parameter to write.',
    'Keyframe Name': 'The name of the key frame to change.',
    'Time Format': 'How the time value is given (frames, seconds, …).',
    # Control plugins (templates).
    'Field Identifier': 'The id of the template field (the name OBC Control and templates use).',
    'Description': 'The label of the field in a template.',
    'Show Only in Expert Mode': 'Show the field only in the expert view of a template.',
    'Input value': 'The value the template writes; the plugin passes it on.',
    'Minimum input': 'The input that maps to the minimum value.',
    'Maximum input': 'The input that maps to the maximum value.',
    'Minimum value': 'The value written for the minimum input.',
    'Maximum value': 'The value written for the maximum input.',
    'Deny Browsing Upwards': 'Do not let the template pick assets above the given folder.',
    'Show advanced': 'Show the advanced parameters.',
    # Text and container effects (TFx, CFx).
    'Progress %': 'How far the effect has run (animate it from 0 to 100).',
    'Progress Type': 'Absolute: Progress runs over the effect range; Relative: over the whole text or set of children.',
    'Direction': 'The direction or order in which the effect runs.',
    'Interpolate': 'Linear or soft (eased) transition per element.',
    'Effect Range': 'How many elements change at the same time.',
    'Wave Center Size %': 'The width of the wave centre (Wave direction).',
    'Random Seed': 'Start value of the random order; another seed gives another order.',
    'Ignore Space': 'Spaces do not take part in the effect.',
    'Ignore Newline': 'Line breaks do not take part in the effect.',
    'Text Order': 'The order of the characters: as typed, by horizontal or by vertical position.',
    'Text Direction': 'Left to right or right to left (or top to bottom and back).',
    'Container Order': 'The order of the children: as in the tree or by position.',
    'Container Direction': 'The direction of the order of the children.',
    'Effect What': 'The text itself (FG), its background (BG) or both.',
    'Anchor Horizontal': 'The horizontal point each element turns or scales about.',
    'Anchor Vertical': 'The vertical point each element turns or scales about.',
    'Use Axis': 'The axes the effect uses.',
    'Lock Axis': 'Use the same value on every axis.',
    'Randomness': 'How much the values vary.',
    # VisualDataTools charts.
    'Shared Mem.': 'Which shared memory the data is read from (Scene, Global or Distributed); Inactive: the Data field.',
    'Key Data': 'The shared-memory key of the data.',
    'Transfer Mode': 'How the values come in shared memory: as one delimited string or as an array.',
    'Data Delim.': 'The character between the values of the data.',
    'Number Format': 'How numbers are written in the data.',
    'Decimal Symbol': 'The decimal separator of the data.',
    'Data': 'The data values, separated by Data Delim.',
    # Common to many.
    'Initialize': 'Reads the current state again and recomputes.',
    'Refresh': 'Reads the inputs again.',
    'Execute': 'Runs the plugin\'s action now.',
    'Tesselation': 'Number of subdivisions: more gives a smoother, heavier shape.',
    'Corners': 'Number of corners (segments) of the curved edges.',
    'Width': 'The width.',
    'Height': 'The height.',
    'Depth': 'The depth.',
    'Diameter': 'The diameter.',
    'Radius': 'The radius.',
    'Bevel': 'The size of the bevel on the edges.',
    'Inner Bevel': 'The size of the bevel on the inner edges.',
    'Center': 'Where the shape\'s origin is.',
    'Show Top': 'Draw the top face.',
    'Show Bottom': 'Draw the bottom face.',
    'Hole': 'The size of the hole in the middle (0: none).',
    'Horizontal Alignment': 'Where the shape is put horizontally relative to the container\'s origin.',
    'Vertical Alignment': 'Where the shape is put vertically relative to the container\'s origin.',
    'Mode': 'How the shape is drawn.',
    # Charts (VisualDataTools).
    'Duration[sec.]': 'How long the animation of a data change takes, in seconds.',
    'Animation Mode': 'How the chart animates to new data.',
    'Balance Speed': 'Animate all values in the same time instead of at the same speed.',
    'Data Nodes Animation': 'Animate the data points one after the other.',
    'Values Animation': 'Animate the values to their new size.',
    'Value Animation': 'Animate the values to their new size.',
    'Reposition Start': 'Where a new animation starts from.',
    'Center Container': 'A container placed at the centre of the chart.',
    'Container Offset': 'Offset of the placed containers.',
    'Pos. Container': 'A container placed at a data point.',
    'Selection': 'Which values the settings below apply to.',
    'Relative Length': 'Lengths in percent of the chart instead of absolute.',
    'Const. Speed': 'Animate at a constant speed.',
    'Bevel Steps': 'The subdivisions of the bevel.',
    'Chart Width': 'The width of the chart.',
    'Chart Depth': 'The depth of the chart.',
    'Bevel Size[%]': 'The size of the bevel, in percent.',
    'Initialize stacked chart': 'Reads the charts below again and stacks them.',
    'Stack Gap': 'The space between the stacked charts.',
    'Compare': 'Compare with the previous data (show the change).',
    'Pointers Shared Mem.': 'Read the pointers\' positions from shared memory.',
    # Effects, images, playback.
    'Begin': 'The value before the effect.',
    'End': 'The value after the effect.',
    'Image': 'The image.',
    'Invert': 'Invert the result.',
    'Blend': 'How strongly the result is mixed in.',
    'Wrap': 'How the image repeats outside its area.',
    'Quality': 'The number of samples: higher is smoother and slower.',
    'Play': 'Starts playing.',
    'Stop': 'Stops.',
    'Continue': 'Continues.',
    'Reverse': 'Run backwards.',
    'Reinitialize': 'Loads again.',
    'Tracking': 'Follow a container on the screen.',
    'Path Position': 'Where on the path, in percent.',
    'Position Wrap': 'Beyond the ends: interpolate, stop at the end or repeat.',
    'Positioning': 'How the elements are placed along the shape.',
    'Align': 'How the elements are aligned to the shape.',
    'Use Rotation': 'Turn the elements as they move.',
    'Starting Index': 'The first index.',
    'Decimal Places': 'The number of decimals.',
    'Action Type': 'What the action is: commands, a director, a script.',
    'Action': 'The commands run.',
    'Position Min': 'The position for Data Min.',
    'Position Max': 'The position for Data Max.',
    'Alpha': 'The transparency (100: opaque).',
    'Color': 'The colour.',
    'Angle': 'The angle, in degrees.',
    'Rotation': 'A rotation, in degrees.',
    'Scale': 'A scale factor.',
    'Offset': 'An offset.',
    'Threshold': 'The limit at which it acts.',
    'Shape': 'The shape the elements are placed on.',
    'Length': 'The length.',
    'X': 'The x coordinate.',
    'Y': 'The y coordinate.',
    'Z': 'The z coordinate.',
    'Z Offset': 'An offset in depth.',
    'West': 'The west edge (longitude).',
    'East': 'The east edge (longitude).',
    'South': 'The south edge (latitude).',
    'North': 'The north edge (latitude).',
    'Loop': 'Start again at the end.',
    'Show Bounds': 'Draw the outline of the area.',
    'Active': 'Switch it on.',
    'Clear': 'Clears it.',
    'Reset': 'Back to the defaults.',
}

# The same for families of labels (the chart axes DataX / DataY / Data …): (pattern, meaning
# with \\1 for the axis).
COMMON_RE = [
    (r'^Data([XYZ]?) ?Fit$', 'Fit the \\1 values into the chart (instead of Scale and Offset).'),
    (r'^Data([XYZ]?) ?Scale$', 'Multiplies the \\1 values.'),
    (r'^Data([XYZ]?) ?Offset$', 'Added to the \\1 values.'),
    (r'^Data([XYZ]?) ?Auto ?Scale$', 'Scale the \\1 values automatically to their range.'),
    (r'^Data([XYZ]?) ?Fit Size$', 'Fit the \\1 values to the total size or to the current, animated size; the same when the data does not animate.'),
    (r'^Data([XYZ]?) ?Detect Limits$', 'Take the limits of the \\1 values from the data.'),
    (r'^Data([XYZ]?) ?Threshold$', 'The \\1 value the chart starts from (the zero line).'),
    (r'^Data([XYZ]?) ?Start$', 'The first \\1 value of the range shown.'),
    (r'^Data([XYZ]?) ?Stop$', 'The last \\1 value of the range shown.'),
    (r'^Key Data([XYZ]?)$', 'The shared-memory key of the \\1 data.'),
    (r'^Data([XYZ])$', 'The \\1 values, separated by Data Delim.'),
    (r'^Randomness ([XYZ])$', 'How much the values vary on \\1.'),
    (r'^(Begin|Start) ([XYZ])$', 'The \\2 value before the effect.'),
    (r'^(End|Stop) ([XYZ])$', 'The \\2 value after the effect.'),
    (r'^Scale ([xyzXYZ]) curve$', 'The curve of the \\1 scale over the effect.'),
    (r'^reset_(\\w+)$', 'Resets the curve to its default.'),
    (r'^Center ([XYZ])$', 'The centre, \\1.'),
    (r'^Offset ([XYZ])$', 'An offset on \\1.'),
    (r'^Scale ([XYZ])$', 'A scale on \\1.'),
    (r'^Position ([XYZ])( %)?$', 'The position, \\1.'),
]

NUMERIC = {'FLOAT', 'SLIDER_FLOAT', 'INT', 'SLIDER_INT'}
INT_TYPES = {'INT', 'SLIDER_INT'}
UNBOUNDED = 1e30


def die(msg):
    sys.stderr.write('plugin-reference: %s\n' % msg)
    sys.exit(2)


def describe(build):
    check = os.path.join(build, 'tools', 'obcplugincheck', 'obc-plugin-check')
    plugdir = os.path.join(build, 'plugins')
    if not os.access(check, os.X_OK):
        die('%s is missing (build the tree first)' % check)
    bundles = sorted(os.path.join(plugdir, b) for b in os.listdir(plugdir) if b.endswith('.obcplugin'))
    if not bundles:
        die('no bundles in %s' % plugdir)
    env = dict(os.environ, QT_QPA_PLATFORM='offscreen')
    with tempfile.TemporaryDirectory() as tmp:
        # Private XDG folders: the plugin host keeps its state (quarantine records) there.
        for k in ('XDG_CONFIG_HOME', 'XDG_STATE_HOME', 'XDG_DATA_HOME', 'XDG_CACHE_HOME'):
            env[k] = os.path.join(tmp, k.lower())
        r = subprocess.run([check, '--describe'] + bundles, env=env, capture_output=True, text=True)
    if r.returncode != 0:
        die('obc-plugin-check failed:\n' + r.stderr)
    return json.loads(r.stdout)


def read_descriptions(path):
    """== <class name> starts a plugin; text lines are its description (a blank line starts a
    new paragraph); '! <text>' is its status note; '- <label or name>: <meaning>' a
    parameter's meaning (by the label as shown, or by the parameter's stored name)."""
    out = {}
    cur = None
    last_status = False
    with open(path, encoding='utf-8') as f:
        for raw in f:
            line = raw.rstrip('\n')
            if not line.startswith('! '):
                last_status = False
            if line.startswith('#'):
                continue
            if line.startswith('== '):
                cur = {'text': [], 'status': [], 'params': {}}
                name = line[3:].strip()
                if name in out:
                    die('%s: %s twice' % (path, name))
                out[name] = cur
                continue
            if cur is None:
                if line.strip():
                    die('%s: text before the first "== <name>": %s' % (path, line))
                continue
            if line.startswith('! '):
                # Consecutive '!' lines are one note.
                if cur['status'] and last_status:
                    cur['status'][-1] += ' ' + line[2:].strip()
                else:
                    cur['status'].append(line[2:].strip())
                last_status = True
                continue
            elif line.startswith('- '):
                key, sep, meaning = line[2:].partition(': ')
                if not sep:
                    die('%s: "- <label>: <meaning>" expected: %s' % (path, line))
                cur['params'][key.strip()] = meaning.strip()
            elif not line.strip():
                if cur['text'] and cur['text'][-1] != '':
                    cur['text'].append('')
            else:
                cur['text'].append(line.strip())
    return out


def esc(s):
    """Markdown-safe inline text."""
    s = s.replace('\\', '\\\\')
    for ch in '`*_[]<>#|~^$@':
        s = s.replace(ch, '\\' + ch)
    return s


def clean_label(label):
    label = re.sub(r'\s*\.{3,}\s*$', '', label)  # "X0 ......" (dot leaders)
    return label.strip()


def indent_of(label):
    n = len(label) - len(label.lstrip(' '))
    return (n + 1) // 3 if n else 0


def num(v, integer=False):
    if integer:
        return '%d' % round(v)
    if v == int(v) and abs(v) < 1e15:
        return '%d' % v
    return ('%.6g' % v).replace('e+', 'e')


def value_range(p):
    t = p['type']
    if t in NUMERIC and 'min' in p:
        lo, hi = p['min'], p['max']
        integer = t in INT_TYPES
        big = 2147483647 if integer else UNBOUNDED
        lo_open, hi_open = lo <= -big, hi >= big
        if lo_open and hi_open:
            return ''
        if hi_open:
            return '≥ ' + num(lo, integer)
        if lo_open:
            return '≤ ' + num(hi, integer)
        return '%s … %s' % (num(lo, integer), num(hi, integer))
    if t in ('RADIO', 'DROPDOWN', 'LIST', 'HLIST') and p.get('items'):
        items = [i.strip() for i in p['items']]
        if len(items) > 12:
            return esc(', '.join(items[:12])) + ', … (%d)' % len(items)
        return esc(', '.join(items))
    return ''


def default_of(p):
    t = p['type']
    if t == 'BOOL':
        return 'on' if p.get('default') else 'off'
    if t in NUMERIC:
        return num(p.get('default', 0), t in INT_TYPES)
    if t in ('RADIO', 'DROPDOWN', 'LIST', 'HLIST'):
        items = p.get('items') or []
        i = int(p.get('default', 0))
        return esc(items[i].strip()) if 0 <= i < len(items) else str(i)
    if t == 'COLOR':
        c = p.get('default') or [1, 1, 1, 1]
        rgb = '#%02X%02X%02X' % tuple(max(0, min(255, round(x * 255))) for x in c[:3])
        return rgb if c[3] >= 1 else '%s, alpha %s' % (rgb, num(round(c[3], 3)))
    if t in ('STRING', 'TEXT', 'IMAGE', 'CONTAINER', 'FONT', 'FILE', 'DIRECTORY'):
        s = (p.get('defaultText') or '').strip()
        if not s or re.match(r'^[A-Za-z]:\\', s) or 'vizrt' in s.lower():
            return ''  # none, or a folder of the original's Windows installation
        if len(s) > 40:
            s = s[:37] + '…'
        return '"%s"' % esc(s.replace('\n', ' '))
    return ''


def shown(p):
    if p.get('hidden') or p['type'] == 'INFO':
        return False
    if p['type'] not in TYPE_NAMES:
        return False  # kinds the editor has no row for
    if not clean_label(p['label']) and p['type'] != 'TEXT':
        return False  # unlabelled fillers
    return True


def norm(label):
    return re.sub(r'\d+', '#', clean_label(label))


def collapse(params):
    """Runs of numbered parameters ("Range 0" … "Range 99", "X0"/"Y0" … "X49"/"Y49") become
    one row per member of the repeated block: (params of the block, first label, last label,
    count) entries; single parameters: (p, None, None, 1)."""
    out = []
    i = 0
    n = len(params)
    while i < n:
        best = None
        for k in (1, 2, 3, 4, 5, 6):
            if i + 3 * k > n:
                break
            block = params[i:i + k]
            if not any(re.search(r'\d', clean_label(p['label'])) for p in block):
                continue
            sig = [(norm(p['label']), p['type']) for p in block]
            reps = 1
            while i + (reps + 1) * k <= n and [(norm(p['label']), p['type'])
                                               for p in params[i + reps * k:i + (reps + 1) * k]] == sig:
                reps += 1
            if reps >= 3 and (best is None or reps * k > best[0] * best[1]):
                best = (reps, k)
        if best:
            reps, k = best
            for j in range(k):
                first = params[i + j]
                last = params[i + (reps - 1) * k + j]
                out.append((first, clean_label(first['label']), clean_label(last['label']), reps))
            i += reps * k
        else:
            out.append((params[i], None, None, 1))
            i += 1
    return out


def meaning_for(p, own, label):
    for key in (p['name'], label, clean_label(p['label'])):
        if key in own:
            return own[key]
    if label in COMMON:
        return COMMON[label]
    for pattern, meaning in COMMON_RE:
        m = re.match(pattern, label)
        if m:
            return re.sub(r'\s+', ' ', m.expand(meaning)).replace(' values', ' values').strip()
    return ''


def pipelines(c):
    listed = c['engines']
    eff = c['enginesEffective']
    if not listed or set(listed) == {'V3', 'V4'}:
        text = 'Legacy and Modern'
    elif listed == ['V3']:
        text = 'Legacy'
    else:
        text = 'Modern'
    if c['name'] in EXTENSIONS_MODERN:
        text = 'Legacy; Modern as an OBC extension'
    if eff and set(eff) != {'V3', 'V4'} and text == 'Legacy and Modern':
        text += ' (acts in %s scenes only)' % ('Legacy' if eff == ['V3'] else 'Modern')
    return text


def display_name(c):
    if c['displayName']:
        return c['displayName']
    n = c['name']
    if n.upper() == n:
        return ' '.join(w.capitalize() for w in n.split('_'))
    return n


def anchor(name):
    return 'plugin-' + re.sub(r'[^a-z0-9]+', '-', name.lower()).strip('-')


def slug(s):
    return re.sub(r'[^a-z0-9]+', '-', s.lower()).strip('-')


def plugin_section(c, desc, out):
    name = c['name']
    title = display_name(c)
    out.append('#### %s {#%s}' % (esc(title), anchor(name)))
    out.append('')
    out.append('Class `%s` · category %s · %s.' % (name, esc(c['folder']), pipelines(c)))
    out.append('')
    d = desc.get(name)
    if d:
        para = []
        for line in d['text'] + ['']:
            if line == '':
                if para:
                    out.append(' '.join(para))
                    out.append('')
                    para = []
            else:
                para.append(line)
        for s in d['status']:
            out.append('*In OBC:* ' + s)
            out.append('')
    own = d['params'] if d else {}
    params = [p for p in c['parameters'] if shown(p)]
    if not params:
        out.append('No parameters.')
        out.append('')
        return
    rows = []
    for p, first, last, count in collapse(params):
        label = clean_label(p['label'])
        if count > 1:
            label_md = '%s … %s' % (esc(first), esc(last))
        else:
            label_md = esc(label) if label else '(text box)'
        level = indent_of(p['label'])
        if level:
            label_md = '\u00a0\u00a0' * level + '↳ ' + label_md
        meaning = meaning_for(p, own, label if count == 1 else norm(p['label']).replace('#', '').strip())
        if count > 1 and not meaning:
            meaning = 'One for each of %d entries.' % count
        rows.append('| %s | %s | %s | %s | %s |' % (label_md, TYPE_NAMES[p['type']], value_range(p),
                                                    default_of(p), esc(meaning) if meaning else ''))
    out.append('| Parameter | Type | Range / values | Default | Meaning |')
    out.append('|------------------|---------|--------------|------------|-------------------------|')
    out.extend(rows)
    out.append('')


def generate(classes, desc):
    out = [BEGIN, '']
    for kind, title, kid, intro in KINDS:
        mine = [c for c in classes if c['kind'] == kind and not c.get('hiddenClass')]
        if not mine:
            continue
        if kind == 'GEOMETRY':
            # PDF: the section starts on a new page, so that its first picture grid (which
            # cannot float) stays with the section's heading and intro instead of leaving
            # half a page empty after the chapter's introduction.
            out.append('```{=latex}\n\\clearpage\n```')
            out.append('')
        out.append('## %s {#%s}' % (title, kid))
        out.append('')
        out.append(intro)
        out.append('')
        folders = sorted({c['folder'] for c in mine}, key=str.lower)
        out.append('Categories: ' + ', '.join('[%s](#%s-%s) (%d)' % (esc(f), kid, slug(f),
                                                                       sum(1 for c in mine if c['folder'] == f))
                                              for f in folders) + '.')
        out.append('')
        for f in folders:
            out.append('### %s {#%s-%s}' % (esc(f), kid, slug(f)))
            out.append('')
            group = sorted((c for c in mine if c['folder'] == f), key=lambda c: display_name(c).lower())
            thumb = 'plugins-%s-%s.png' % (kid.split('-')[1], slug(f))
            if kind == 'GEOMETRY' and os.path.exists(os.path.join(IMAGES, thumb)):
                # A grid of six cells is the full width; smaller grids in proportion.
                with open(os.path.join(IMAGES, thumb), 'rb') as img:
                    width = struct.unpack('>I', img.read(24)[16:20])[0]
                out.append('![The geometry plugins of the category %s with their default parameters]'
                           '(images/%s){width=%d%%}' % (esc(f), thumb, min(100, round(width * 100 / 822))))
                out.append('')
            for c in group:
                plugin_section(c, desc, out)
    out.append(END)
    return '\n'.join(out)


def main():
    args = sys.argv[1:]
    check = '--check' in args
    if check:
        args.remove('--check')
    if '--json' in args:
        i = args.index('--json')
        with open(args[i + 1], encoding='utf-8') as f:
            classes = json.load(f)
        del args[i:i + 2]
    else:
        build = args[0] if args else os.path.join(ROOT, 'build-own')
        classes = describe(os.path.abspath(build))
    desc = read_descriptions(DESCRIPTIONS)
    names = {c['name'] for c in classes}
    missing = sorted(n for n in names if n not in desc)
    unknown = sorted(n for n in desc if n not in names)
    for n in unknown:
        sys.stderr.write('plugin-reference: described but not shipped: %s\n' % n)
    for n in missing:
        sys.stderr.write('plugin-reference: no description: %s\n' % n)
    ids = [anchor(n) for n in names]
    if len(set(ids)) != len(ids):
        die('two plugins with the same anchor')
    with open(CHAPTER, encoding='utf-8') as f:
        text = f.read()
    if BEGIN not in text or END not in text:
        die('%s has no %s … %s markers' % (CHAPTER, BEGIN, END))
    head, rest = text.split(BEGIN, 1)
    _, tail = rest.split(END, 1)
    new = head + generate(classes, desc) + tail
    if check:
        changed = new != text
        if changed:
            sys.stderr.write('plugin-reference: %s is not up to date\n' % CHAPTER)
        sys.exit(1 if changed or missing else 0)
    with open(CHAPTER, 'w', encoding='utf-8') as f:
        f.write(new)
    print('plugin-reference: %d plugins (%d without a description) into %s' % (len(names), len(missing), CHAPTER))


if __name__ == '__main__':
    main()
