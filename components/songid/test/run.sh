#!/bin/sh
# SongID's own tests: sh test/run.sh [FOLDER for what it makes]
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
OUT=${1:-${TMPDIR:-/tmp}/songid-test}
mkdir -p "$OUT"
CC="${CC:-cc} -std=c11 -D_DEFAULT_SOURCE -D_DARWIN_C_SOURCE -Wall -Wextra -Werror -I$HERE/include"

echo "== song IDs: the same for the same song, and the same as Python's uuid makes them"
$CC -O1 -g -fsanitize=address,undefined "$HERE/src/song_id.c" "$HERE/test/test_song_id.c" -o "$OUT/test_song_id"
"$OUT/test_song_id" > "$OUT/ids.txt"
if command -v python3 > /dev/null; then
python3 -I - > "$OUT/ids2.txt" <<'PY'
import uuid
n = uuid.UUID("7c1e520b-93d4-4f68-a537-0ec961f28d14")
x = "x" * 159
for t in ("bjork\nhoppipolla\nvetrarnott\n\n24", "Перо\n愛\naero oeuvre\n2026 12 22t10 30 05\n214748", "\n".join([x[:L]] * 4) + "\n0" if (L := 155) else ""): print(uuid.uuid5(n, t))
PY
cmp "$OUT/ids.txt" "$OUT/ids2.txt"
else echo "   (no python3: not compared with another program)"; fi
grep -qx 07f2fce4-7a22-56e1-ac57-e6d6a5565c63 "$OUT/ids.txt"       # an ID that must stay: when it changes, all of a library's do

echo "== the example"
$CC "$HERE/src/song_id.c" "$HERE/examples/id.c" -o "$OUT/id"
[ "$("$OUT/id" "Hoppípolla" "Björk" "Vetrarnótt" 241)" = "$("$OUT/id" "HOPPIPOLLA " "bjork" "Vetrarnott" 239)" ]
[ "$("$OUT/id" "One" "A" "B" 200)" != "$("$OUT/id" "One" "A" "C" 200)" ]

echo "SONGID OK"
