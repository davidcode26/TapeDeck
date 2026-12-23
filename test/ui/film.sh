#!/bin/sh
# Makes the animated picture in the README (an APNG) with the deck's real screen code. After run.sh, whose
# compiled files it uses.   sh test/ui/film.sh [OUT.png]
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
TO=${1:-$HERE/../../docs/screens/tape-deck.png}
OUT=${TMPDIR:-/tmp}
OUT=${OUT%/}/tapedeck-ui-test
[ -x "$OUT/cc" ] || { echo "Run test/ui/run.sh first." >&2; exit 1; }
rm -rf "$OUT/film" && mkdir -p "$OUT/film"
"$OUT/cc" -Drecorder_elapsed_ms=not_this -Drecorder_track_ms=nor_this -c "$HERE/stubs_pages.c" -o "$OUT/film/stubs.o"
"$OUT/cc" "$HERE/film.c" "$OUT/film/stubs.o" "$OUT"/o/*.o "$(ls -t "$OUT"/lvgl-*.a | head -1)" -lm -o "$OUT/film/film"
(cd "$OUT/film" && COVERS="$HERE/covers" ./film > log) || { tail -5 "$OUT/film/log"; exit 1; }
python3 -I - "$OUT/film" "$TO" <<'EOF'
import glob, struct, sys, zlib
MS = 80
def read(f):
    with open(f, "rb") as i:
        w, h = map(int, i.readline().split()[1:3]); return w, h, i.read()
def part(k, b): return struct.pack(">I", len(b)) + k + b + struct.pack(">I", zlib.crc32(k + b))
files = sorted(glob.glob(sys.argv[1] + "/[0-9]*.ppm"))
w, h, was = read(files[0])
def packed(rows): return zlib.compress(b"".join(b"\0" + r for r in rows), 9)
out = [b"\x89PNG\r\n\x1a\n", part(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0)), b""]
frames = [(0, 0, w, h, packed(b"".join(was[i:i + 3] + b"\xff" for i in range(y * w * 3, (y + 1) * w * 3, 3)) for y in range(h)), MS)]
for f in files[1:]:
    now = read(f)[2]
    ys = [y for y in range(h) if now[y * w * 3:(y + 1) * w * 3] != was[y * w * 3:(y + 1) * w * 3]]
    if not ys: frames[-1] = frames[-1][:5] + (frames[-1][5] + MS,); continue
    y0, y1, x0, x1, diff = ys[0], ys[-1] + 1, w, 0, {}
    for y in ys:                                         # what stays is transparent: that takes hardly any room
        a, b = now[y * w * 3:(y + 1) * w * 3], was[y * w * 3:(y + 1) * w * 3]
        d = [x for x in range(w) if a[x * 3:x * 3 + 3] != b[x * 3:x * 3 + 3]]
        diff[y] = {x: a[x * 3:x * 3 + 3] + b"\xff" for x in d}; x0 = min(x0, d[0]); x1 = max(x1, d[-1] + 1)
    frames.append((x0, y0, x1 - x0, y1 - y0, packed(b"".join(diff.get(y, {}).get(x, b"\0\0\0\0") for x in range(x0, x1)) for y in range(y0, y1)), MS))
    was = now
out[2] = part(b"acTL", struct.pack(">II", len(frames), 0))
n = 0
for i, (x, y, fw, fh, d, ms) in enumerate(frames):
    out.append(part(b"fcTL", struct.pack(">IIIIIHHBB", n, fw, fh, x, y, ms, 1000, 0, 1 if i else 0))); n += 1
    if i: out.append(part(b"fdAT", struct.pack(">I", n) + d)); n += 1
    else: out.append(part(b"IDAT", d))
out.append(part(b"IEND", b""))
with open(sys.argv[2], "wb") as o: o.write(b"".join(out))
print("%s: %d pictures, %d KB" % (sys.argv[2], len(frames), sum(map(len, out)) // 1024))
EOF
rm -rf "$OUT/film"
