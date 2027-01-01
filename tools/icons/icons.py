#!/usr/bin/env python3
"""The icons of the search screen, drawn as lines on 24 by 24, made into src/ui/ui_icons.c: how much of each dot is covered.
   python3 tools/icons/icons.py > src/ui/ui_icons.c"""
import math, re

SIZE = 18
LINE = 2.0
ICON = {
    'album': '<path stroke-width="4" d="M3.3 6H20.7M3.3 9H20.7M3.3 12H20.7M3.3 15H20.7M3.3 18H20.7"/><path cut="1" stroke-width="6.4" d="M7.2 10.3H16.8"/><circle cx="7.3" cy="10.3" r="1.9" fill="1"/><circle cx="16.7" cy="10.3" r="1.9" fill="1"/><path cut="1" stroke-width="1.4" d="M8.5 18.7H15.5"/>',          # a cassette, solid as the one on the deck's key
    'artist': '<circle cx="12" cy="8" r="4.5"/><path d="M3.5 21c0-5 4-7 8.5-7s8.5 2 8.5 7"/>',
    'decade': '<rect x="3" y="5" width="18" height="16" rx="2"/><path d="M3 10h18M8 2v5M16 2v5"/>',
    'bits': '<rect x="10" y="2.333" width="4" height="7.333" rx="1.6" stroke-width="1.9"/><rect x="2" y="14.333" width="4" height="7.333" rx="1.6" stroke-width="1.9"/><rect x="18" y="14.333" width="4" height="7.333" rx="1.6" stroke-width="1.9"/><path stroke-width="1.9" d="M2.933 4.2L4.667 2.333V9.667M18.933 4.2L20.667 2.333V9.667M10.933 16.2L12.667 14.333V21.667"/>',          # 101 over 010: the kind of file
    'genre': '<path d="M3 3h9l9.5 9.5-9 9L3 12z"/><circle cx="7.8" cy="7.8" r="1.3"/>',
    'group': '<path stroke-width="1.3" d="M4 7L12 13L15 3.5M12 13L21 15M12 13L6 20.5M4 7L15 3.5"/><circle cx="4" cy="7" r="2.3" fill="1"/>'
             '<circle cx="15" cy="3.5" r="2.3" fill="1"/><circle cx="12" cy="13" r="2.3" fill="1"/><circle cx="21" cy="15" r="2.3" fill="1"/>'
             '<circle cx="6" cy="20.5" r="2.3" fill="1"/>',
    'instrument': '<rect x="2.5" y="4" width="19" height="16" rx="1.5"/><path d="M9 4v16M15 4v16M7.5 4v8h3V4M13.5 4v8h3V4"/>',
    'mood': '<circle cx="12" cy="12" r="9.5"/><path d="M8 14.5c2 3 6 3 8 0M8.5 9v.5M15.5 9v.5"/>',
    'plays': '<path d="M5 20V5M12 20v-9M19 20v-4"/>',
    'sound': '<path d="M6 3v6M6 14v7M12 3v10M12 18v3M18 3v3M18 11v10M3.5 11.5h5M9.5 15.5h5M15.5 8.5h5"/>',
    'style': '<path d="M4 16v-3a8 8 0 0 1 16 0v3"/><rect x="2.5" y="14" width="5" height="7" rx="2"/><rect x="16.5" y="14" width="5" height="7" rx="2"/>',
    'tempo': '<path d="M8 3h8l4 18H4zM12 16l6-11M6 16h12"/>',
    'track': '<path d="M9 18V5l11-2v13"/><circle cx="6" cy="18" r="3"/><circle cx="17" cy="16" r="3"/>',
    'voice': '<rect x="8.5" y="2" width="7" height="12" rx="3.5"/><path d="M5 11a7 7 0 0 0 14 0M12 18v4"/>',
    'like': '<circle cx="8.5" cy="12" r="6"/><circle cx="15.5" cy="12" r="6"/>',
    'path': '<path d="M3 20V4h6.5l2.5 3h9v13z"/>',
    'fan': '<circle cx="12" cy="9.5" r="8.3" stroke-width="1.6"/><path stroke-width="3.8" d="M12.0 6.3L14.2 5.7"/><path stroke-width="3.8" d="M14.8 11.1L14.2 13.3"/><path stroke-width="3.8" d="M9.2 11.1L7.6 9.5"/><circle cx="12" cy="9.5" r="1.3" fill="1"/><path stroke-width="2.4" d="M12 18l-4.5 4h9z"/>',
    'ear': '<path d="M3 21C4 13 6 7 9 2C14 5 19 11 21 21"/><path stroke-width="3" d="M10 10L9 19M10 10L14.5 19M10.5 12L11.8 19"/>',
    'words': '<path d="M3 4h18v12.5h-9L7 21v-4.5H3z"/><path d="M7 8.3h10M7 12.2h6"/>',
    'undo': '<path d="M8 4L3 9l5 5M3 9h11a6 6 0 0 1 0 12H9"/>',
    'radio': '<rect x="2" y="8.5" width="20" height="13" rx="2"/><path d="M6 8.5L17 2.5"/><circle cx="8" cy="15" r="2.6"/><path stroke-width="1.8" d="M14.5 13h4M14.5 17h4"/>',          # a set with its aerial, dial and loudspeaker
    'world': '<circle cx="12" cy="12" r="9.5"/><path stroke-width="1.7" d="M2.5 12h19M12 2.5C6.5 7.5 6.5 16.5 12 21.5C17.5 16.5 17.5 7.5 12 2.5"/>',
    'name': '<path d="M2.5 19L8 5L13.5 19M4.6 14.2h6.8"/><path d="M18.5 3.5v17M16 3.5h5M16 20.5h5"/>',          # a letter and the cursor beside it: typed
    'heart': '<path d="M12 20.5C5 15 2.5 11.8 2.5 8.4C2.5 5.5 4.7 3.5 7.2 3.5C9.2 3.5 11 4.6 12 6.8C13 4.6 14.8 3.5 16.8 3.5C19.3 3.5 21.5 5.5 21.5 8.4C21.5 11.8 19 15 12 20.5"/>',
}
# the heart filled in: smaller ones inside it
ICON['loved'] = ICON['heart'] + ''.join(re.sub(r'[\d.]+ [\d.]+(?=[C ]|")', lambda m: '%.2f %.2f' % tuple(c + (float(v) - c) * k for v, c in zip(m[0].split(), (12, 11))), ICON['heart']).replace('<path', '<path stroke-width="3.6"') for k in (.82, .64, .46, .28, .1))


def curve(p, a, b, c):
    return [tuple((1 - t) ** 3 * p[k] + 3 * (1 - t) ** 2 * t * a[k] + 3 * (1 - t) * t * t * b[k] + t ** 3 * c[k] for k in (0, 1)) for t in (i / 16 for i in range(1, 17))]


def arc(p, r, large, sweep, e):                   # a part of a circle
    dx, dy = e[0] - p[0], e[1] - p[1]
    d = math.hypot(dx, dy)
    r = max(r, d / 2)
    h = math.sqrt(max(r * r - d * d / 4, 0)) * (1 if large != sweep else -1)
    cx, cy = (p[0] + e[0]) / 2 - h * dy / d, (p[1] + e[1]) / 2 + h * dx / d
    a, b = math.atan2(p[1] - cy, p[0] - cx), math.atan2(e[1] - cy, e[0] - cx)
    if sweep and b < a: b += 2 * math.pi
    if not sweep and b > a: b -= 2 * math.pi
    return [(cx + r * math.cos(a + (b - a) * i / 24), cy + r * math.sin(a + (b - a) * i / 24)) for i in range(1, 25)]


def path(d):
    lines, line, p, last = [], [], (0, 0), None
    for c, rest in re.findall(r'([a-zA-Z])([^a-zA-Z]*)', d):
        n = [float(x) for x in re.findall(r'-?(?:\d+\.\d+|\.\d+|\d+)', rest)]
        rel, C = c.islower(), c.upper()
        if C == 'Z':
            line.append(line[0])
            p = line[0]
            continue
        k = {'M': 2, 'L': 2, 'H': 1, 'V': 1, 'C': 6, 'S': 4, 'A': 7}[C]
        for i in range(0, len(n), k):
            v = n[i:i + k]
            at = (lambda x, y: (x + p[0], y + p[1])) if rel else (lambda x, y: (x, y))
            if C == 'M':
                p = at(*v)
                line = [p]
                lines.append(line)
                C = 'L'
                continue
            if C == 'L': new = [at(*v)]
            elif C == 'H': new = [(v[0] + p[0] if rel else v[0], p[1])]
            elif C == 'V': new = [(p[0], v[0] + p[1] if rel else v[0])]
            elif C == 'A': new = arc(p, v[0], v[3], v[4], at(v[5], v[6]))
            else:
                a = at(v[0], v[1]) if C == 'C' else (2 * p[0] - last[0], 2 * p[1] - last[1])
                last = at(v[-4], v[-3])
                new = curve(p, a, last, at(v[-2], v[-1]))
            line += new
            p = new[-1]
    return lines


def away(x, y, a, b):
    dx, dy = b[0] - a[0], b[1] - a[1]
    n = dx * dx + dy * dy
    t = max(0, min(1, ((x - a[0]) * dx + (y - a[1]) * dy) / n)) if n else 0
    return math.hypot(x - a[0] - t * dx, y - a[1] - t * dy)


def draw(svg):
    marks = []                                    # lines, half their width, and if they are cut out of what was drawn before
    for kind, at in re.findall(r'<(\w+)([^>]*)/>', svg):
        a = dict(re.findall(r'([\w-]+)="([^"]*)"', at))
        w = float(a.get('stroke-width', LINE)) / 2
        g = lambda k: float(a[k])
        had = len(marks)
        if kind == 'path': marks += [(l, w) for l in path(a['d'])]
        elif kind == 'circle' and 'fill' in a: marks.append(([(g('cx'), g('cy'))] * 2, g('r')))
        elif kind == 'circle': marks.append(([(g('cx') + g('r') * math.cos(i * math.pi / 24), g('cy') + g('r') * math.sin(i * math.pi / 24)) for i in range(49)], w))
        else:
            x, y, W, H, r = g('x'), g('y'), g('width'), g('height'), g('rx')
            marks += [(l, w) for l in path(f'M{x + r} {y}H{x + W - r}A{r} {r} 0 0 1 {x + W} {y + r}V{y + H - r}A{r} {r} 0 0 1 {x + W - r} {y + H}'
                                           f'H{x + r}A{r} {r} 0 0 1 {x} {y + H - r}V{y + r}A{r} {r} 0 0 1 {x + r} {y}')]
        marks[had:] = [(l, w, 'cut' in a) for l, w in marks[had:]]
    z = SIZE / 24
    px = []
    for j in range(SIZE):
        for i in range(SIZE):
            x, y = (i + .5) / z, (j + .5) / z
            v = 0
            for l, w, cut in marks:
                c = max(max(0, min(1, (w - away(x, y, a, b)) * z + .5)) for a, b in zip(l, l[1:]))
                v = min(v, 1 - c) if cut else max(v, c)
            px.append(round(255 * v))
    return px


print('/* Made by tools/icons/icons.py: not to be changed by hand */')
print('#include "ui/ui_icons.h"\n')
print(f'#define PIC(...) {{ .header = {{ .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_A8, .w = {SIZE}, .h = {SIZE}, .stride = {SIZE} }}, .data_size = {SIZE * SIZE}, \\')
print(f'    .data = (const uint8_t[{SIZE * SIZE}]){{ __VA_ARGS__ }} }}\n')
print('const lv_image_dsc_t ui_icons[UI_ICONS] = {')
for name, svg in ICON.items():
    px = draw(svg)
    print(f'    [UI_ICON_{name.upper()}] = PIC(')
    for j in range(SIZE): print('        ' + ', '.join(str(v) for v in px[j * SIZE:(j + 1) * SIZE]) + (',' if j < SIZE - 1 else '),'))
print('};')
