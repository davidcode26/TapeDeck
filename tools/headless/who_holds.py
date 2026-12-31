#!/usr/bin/env python3
"""Who holds the memory inside the chip of a headless board, now and when least was free.

    who_holds.py <address of the board> [--again]     needs a firmware built with CONFIG_HEAP_USE_HOOKS
--again: the lowest point counts from now on. The callers are guessed from the stack: one now and then is a leftover."""
import collections, glob, os, re, subprocess, sys, urllib.request
ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..')
ELF = os.environ.get('ELF', os.path.join(ROOT, '.pio/build/coreboard1/firmware.elf'))
A2L = os.path.expanduser('~/.platformio/packages/toolchain-riscv32-esp/bin/riscv32-esp-elf-addr2line')
DULL = re.compile(r'^(heap_caps_|esp_heap_|_?malloc|_?calloc|_?realloc|_malloc_r|_calloc_r|_realloc_r|pvPort|\?\?|multi_heap|xQueueGeneric|xQueueCreate|xTaskCreate|prvCreate|xEventGroupCreate|xStreamBufferGeneric|lv_malloc|esp_intr_alloc|osi_|__)')

def main():
    host, again = sys.argv[1], '--again' in sys.argv
    text = urllib.request.urlopen('http://%s/who%s' % (host, '?again=1' if again else ''), timeout=15).read().decode()
    lines = text.strip().split('\n')
    print(lines[0])
    rows = []
    for l in lines[1:]:
        f = l.split(' ', 11)
        rows.append((int(f[0]), int(f[1]), int(f[2]), f[3:11], f[11]))
    addrs = sorted({a for r in rows for a in r[3] if a != '0'})
    out = subprocess.run([A2L, '-f', '-e', ELF], input='\n'.join('%x' % (int(a, 16) - 2) for a in addrs), text=True, capture_output=True).stdout.split('\n')
    name = {a: (out[2 * i], os.path.relpath(out[2 * i + 1].split(':')[0], ROOT) if out[2 * i + 1][:1] == '/' else '') for i, a in enumerate(addrs)}
    total = collections.defaultdict(lambda: [0, 0, 0])
    for now, n, then, calls, task in rows:
        chain = [name[a][0] for a in calls if a != '0' and not DULL.match(name[a][0])]
        t = total[(task, ' < '.join(chain[:4]) or '?')]
        t[0] += now; t[1] += n; t[2] += then
    print('%8s %8s %5s  %s' % ('now', 'at low', 'n', 'task: who asked < its callers'))
    small = [0, 0, 0]
    for (task, chain), (now, n, then) in sorted(total.items(), key=lambda x: -max(x[1][0], x[1][2])):
        if max(now, then) < 512: small[0] += now; small[1] += n; small[2] += then; continue
        print('%8d %8d %5d  %s: %s' % (now, then, n, task, chain))
    print('%8d %8d %5d  (all below 512 bytes)' % (small[0], small[2], small[1]))
main()
