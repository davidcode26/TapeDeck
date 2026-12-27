#!/bin/sh
# SongParts' own tests, on a computer: sh test/run.sh [FOLDER for what it makes]. Needs a C compiler, python3 and AudioPrints beside this folder.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
PRINTS=${AUDIOPRINTS:-$HERE/../audioprints}
OUT=${1:-${TMPDIR:-/tmp}/songparts-test}
mkdir -p "$OUT"
CC="${CC:-cc} -std=c11 -D_DEFAULT_SOURCE -D_DARWIN_C_SOURCE -O2 -g -fsanitize=address,undefined -Wall -Wextra -Werror -I$HERE/include -I$PRINTS/include"
SRC="$HERE/src/songparts.c $HERE/src/cuts.c $HERE/src/letters.c $HERE/src/spectrum.c $HERE/src/record.c $PRINTS/src/tones.c $PRINTS/src/print.c"

echo "== the parts of made-up songs: where they change, which ones come back, silences, hidden tracks, two hours"
$CC $SRC "$HERE/test/test_songparts.c" -o "$OUT/test_songparts" -lm
"$OUT/test_songparts"

echo "== the example, without a model"
$CC $SRC "$HERE/examples/parts.c" -o "$OUT/parts" -lm
python3 -I - "$OUT" <<'P'
import array, math, sys, wave
RATE = 16000
chords = {"A": [(220, 277, 330), (294, 370, 440)], "B": [(247, 311, 392), (262, 349, 415)]}
out = array.array("h")
for k, secs in (("A", 30), ("B", 30), ("A", 30)):
    for i in range(secs * RATE):
        t = i / RATE
        out.append(int(3000 * sum(math.sin(2 * math.pi * f * t) for f in chords[k][int(t) % 2])))
with wave.open(sys.argv[1] + "/song.wav", "wb") as w:
    w.setnchannels(1); w.setsampwidth(2); w.setframerate(RATE); w.writeframes(out.tobytes())
P
"$OUT/parts" "$OUT/song.wav" | tee "$OUT/parts.txt"
[ "$(awk '{ printf "%s", $NF }' "$OUT/parts.txt")" = ABA ]
rm -f "$OUT/song.wav"
echo "SONGPARTS OK"
