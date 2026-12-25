#!/usr/bin/env python3
"""
Works the Mac app by a script, for pictures: python3 mac/click.py OUT [HOME] < script
The lines are in main.m, at script(). Pictures become OUT/NAME.png. With HOME the app keeps its card and settings there; that
only works for a build that isn't sandboxed (SAN=address).
"""
import base64
import os
import struct
import subprocess
import sys
import zlib

W, H = 800, 480


def png(bgra):
    def chunk(t, b):
        return struct.pack(">I", len(b)) + t + b + struct.pack(">I", zlib.crc32(t + b))

    rgb = bytearray(W * H * 3)
    rgb[0::3], rgb[1::3], rgb[2::3] = bgra[2::4], bgra[1::4], bgra[0::4]
    rows = b"".join(b"\0" + rgb[y * W * 3:(y + 1) * W * 3] for y in range(H))
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", W, H, 8, 2, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b"")


out, home = sys.argv[1], [os.path.abspath(p) for p in sys.argv[2:3]]
app = os.environ.get("APP") or os.path.expanduser("~/Library/Caches/tapedeck-mac/build/Tape Deck.app")
os.makedirs(out, exist_ok=True)
for h in home:
    os.makedirs(h, exist_ok=True)
p = subprocess.Popen([os.path.join(app, "Contents", "MacOS", "Tape Deck"), "--script", *home], stdin=sys.stdin, stdout=subprocess.PIPE, text=True,
                     env={**os.environ, "TD_QUIET": "1"})          # it plays without a sound: TD_LOUD=1 to hear it
for line in p.stdout:
    name, _, data = line.rstrip("\n").partition(" ")
    if data:
        with open(os.path.join(out, name + ".png"), "wb") as f:
            f.write(png(base64.b64decode(data)))
sys.exit(p.wait())
