#!/usr/bin/env python3
"""Draws two runs of test/perf/emu.sh beside each other, and writes their numbers down.

  python3 test/perf/chart.py BEFORE.txt NOW.txt FOLDER

BEFORE.txt and NOW.txt are what emu.sh printed (SCAN=1 for the card's part, too). FOLDER gets speed.svg and speed.csv. The bars are the column
"board ms", which is a guess at a real board's time: README.md says how it is made. Steps that take under a second in both runs are one bar. A bar of the first
run that is far longer than any of the second goes off the chart, and says how long it is."""
import csv, re, sys
from html import escape

ROW = re.compile(r'(.{58,75}?) (first|again|once)\s+(\d+)' + r'\s+(-?[\d.]+)' * 11)
COLS = ['results', 'board ms', 'clock ms', 'ms', 'Mcycles', 'peak KB', 'kept KB', 'in use KB', 'chip KB', 'read KB', 'wrote KB', 'commands']
CARD = {'look whether the card changed': 'Look through the card, the first time', 'once more, by what the last look': 'Every time after that'}
MORE = ('the folder with the most names', 'songs in it opened', 'the same, while a file')         # SCAN=1's other rows: no part of either
PATHS, HANDLES = 'songs in it opened by their paths', 'songs in it opened by their handles'                # one pair, both of the second run


def card_of(key):
    return next((v for k, v in CARD.items() if key[0].lower().startswith(k)), None)


def read(path, only=None):
    """only: the rows that begin so, and otherwise all that are a step of the search or a look through the card"""
    rows = {}
    for line in open(path, encoding='utf-8', errors='replace'):
        m = ROW.match(line)
        if m:
            name = m[1].strip().lower()
            if name.startswith(only) if only else not name.startswith(MORE):
                rows[(m[1].strip(), m[2])] = dict(zip(COLS, map(float, m.groups()[2:])))
    return rows


def label(key):
    name, turn = key
    name = name[0].upper() + name[1:]
    return name + (', again' if turn == 'again' else '')


def seconds(v):
    if v >= 300:
        return f'{v / 60:.0f} min'
    return f'{v:.0f} s' if v >= 9.95 else f'{v:.1f} s' if v >= 0.095 else f'{v:.2f} s'


def panel(out, y, title, bars, left, wide):
    """bars: [(label, before or None, now or None)] in seconds. Returns where the next thing goes"""
    out.append(f'<text class="head" x="24" y="{y}">{escape(title)}</text>')
    y += 16
    most = max(n or 0 for _, _, n in bars) * 1.15 or 1       # the longest of today's has room; of the start's, those that are longer go off the chart
    for name, before, now in bars:
        out.append(f'<text class="name" x="{left - 10}" y="{y + 18}" text-anchor="end">{escape(name)}</text>')
        for k, (v, kind) in enumerate(((before, 'was'), (now, 'now'))):
            top = y + 3 + k * 12
            if v is None:
                out.append(f'<text class="none" x="{left + 6}" y="{top + 9}">not there yet</text>')
                continue
            off = v > most
            w = wide if off else max(v / most * wide, 1.5)
            r = min(3, w / 2)
            out.append(f'<path class="{kind}" d="M{left} {top}h{w - r:.1f}q{r} 0 {r} {r}v{10 - 2 * r}q0 {r} -{r} {r}h-{w - r:.1f}z"/>')
            if off:                                          # broken off: two slanted cuts before its end
                out.extend(f'<path class="cut" d="M{left + w - x} {top + 12}l5 -14"/>' for x in (26, 20))
            out.append(f'<text class="value" x="{left + w + 6:.1f}" y="{top + 9}">{seconds(v)}</text>')
        y += 32
    out.append(f'<line class="base" x1="{left}" x2="{left}" y1="{y - 32 * len(bars)}" y2="{y - 4}"/>')
    return y + 26


def main(before, now, folder):
    a, b = read(before), read(now)
    if not a or not b:
        sys.exit('no rows in one of the two')
    keys = list(b) + [k for k in a if k not in b]
    with open(f'{folder}/speed.csv', 'w', newline='', encoding='utf-8') as f:
        w = csv.writer(f, lineterminator='\n')
        w.writerow(['step', 'turn'] + [f'{c}, {t}' for c in COLS for t in ('start', 'now')])
        for k in keys:
            w.writerow([k[0], k[1]] + [f'{r[k][c]:g}' if k in r else '' for c in COLS for r in (a, b)])

    s = lambda r, k: r[k]['board ms'] / 1000 if k in r else None
    both = [k for k in keys if k in a and k in b and not card_of(k)]
    slow = sorted((k for k in both if max(s(a, k), s(b, k)) >= 1), key=lambda k: -s(a, k))
    rest = [k for k in both if k not in slow]
    bars = [(label(k), s(a, k), s(b, k)) for k in slow]
    bars.append((f'The other {len(rest)} steps together', sum(s(a, k) for k in rest), sum(s(b, k) for k in rest)))
    card = [(card_of(k), s(a, k), s(b, k)) for k in keys if card_of(k)]
    ta, tb = sum(s(a, k) for k in both), sum(s(b, k) for k in both)

    left, wide, width = 330, 400, 820
    out = []
    y = 126
    if card:
        if len(card) == 2 and card[1][1] is None:            # the start had no list to go by: each look was like the first
            card[1] = (card[1][0], card[0][1], card[1][2])
        y = panel(out, y, 'Is every song still there, and unchanged?', card, left, wide)
    pair = [next((r['board ms'] / 1000 for r in read(now, k).values()), None) for k in (PATHS, HANDLES)]
    if None not in pair:
        y = panel(out, y, 'What the change to the file system does by itself: by paths (gray), by handles (blue)', [('Open 200 songs of a large folder', *pair)], left, wide)
        print(f'by paths {pair[0]:.1f} s, by handles {pair[1]:.1f} s')
    y = panel(out, y, f"The search's {len(both)} steps: {ta:.0f} s at the start, {tb:.0f} s now", bars, left, wide)
    head = f'''<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {width} {y}" width="{width}" height="{y}" role="img" aria-label="How long Tape Deck's steps take, at the start and now">
<style>
text {{ font-family: -apple-system, "Segoe UI", Helvetica, Arial, sans-serif; fill: #1a1a19 }}
.title {{ font-size: 19px; font-weight: 600 }} .sub, .key {{ font-size: 13px; fill: #5c5b56 }} .head {{ font-size: 14px; font-weight: 600 }}
.name {{ font-size: 13px }} .value {{ font-size: 11px }} .none {{ font-size: 11px; fill: #5c5b56 }}
.was {{ fill: #a9a79f }} .now {{ fill: #2a78d6 }} .base {{ stroke: #c9c7bf; stroke-width: 1 }} .cut {{ stroke: #fcfcfb; stroke-width: 2.5 }}
</style>
<rect width="{width}" height="{y}" fill="#fcfcfb"/>
<text class="title" x="24" y="34">How long the search and the card check take</text>
<text class="sub" x="24" y="54">39,000 songs, in the ESP32-S31 emulator. What a real board might take: an estimate, not measured on one.</text>
<text class="sub" x="24" y="72">A bar with a cut through it is longer than the chart is wide. Each part of the chart has its own scale.</text>
<rect class="was" x="24" y="86" width="12" height="10" rx="2"/><text class="key" x="42" y="95">at the start</text>
<rect class="now" x="134" y="86" width="12" height="10" rx="2"/><text class="key" x="152" y="95">now</text>
'''
    with open(f'{folder}/speed.svg', 'w', encoding='utf-8') as f:
        f.write(head + '\n'.join(out) + '\n</svg>\n')
    for name, x, n in card + bars:
        print(f'{name:<60} {seconds(x) if x is not None else "-":>8} {seconds(n) if n is not None else "-":>8}')
    print(f'{"all of the search":<60} {ta:7.1f}s {tb:7.1f}s')
    for c in ('ms', 'read KB', 'commands'):
        print(f'  {c:<58} {sum(a[k][c] for k in both):8.0f} {sum(b[k][c] for k in both):8.0f}')
    print(f'  {"most KB held at once":<58} {max(a[k]["peak KB"] for k in both):8.0f} {max(b[k]["peak KB"] for k in both):8.0f}')
    for k in both:
        if a[k]['results'] != b[k]['results']:
            print('other results:', k, a[k]['results'], b[k]['results'])


if __name__ == '__main__':
    if len(sys.argv) != 4:
        sys.exit(__doc__)
    main(*sys.argv[1:])
