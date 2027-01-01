#!/bin/sh
# Core ML against songparts/net.h, on songs of your own: sh test/models/run.sh Ear8.mlpackage FOLDER [HOW MANY]
# It takes so many of the songs in the folder (40), spread out by chance but always the same ones, and hears them on as many processors as are quick.
# Needs a Mac with Apple silicon. About 3 s of a processor for each minute of music. Ends with an error if
# a stretch is under 0.999 alike. A few songs in a hundred get other parts: a small difference tips what was close (README.md, The model).
set -eu
HERE=$(cd "$(dirname "$0")/../.." && pwd)
[ $# -ge 2 ] || { sed -n '2,5s/^# //p' "$0"; exit 1; }
OUT=$(mktemp -d)
trap 'rm -rf "$OUT"' EXIT
xcrun coremlcompiler compile "$1" "$OUT" > /dev/null
python3 "$HERE/tools/make_net.py" "$1" "$OUT/model.net"
clang -O3 -std=gnu11 -Wall -Wextra -Wno-unused-parameter -fobjc-arc -I"$HERE/include" -I"$HERE/../audioprints/include" "$HERE/test/models/compare.m" "$HERE/apple/coreml.m" "$HERE"/src/*.c \
  "$HERE/../audioprints/src/tones.c" "$HERE/../audioprints/src/print.c" -framework Foundation -framework CoreML -framework AudioToolbox -o "$OUT/compare"
find "$2" -type f \( -iname '*.mp3' -o -iname '*.m4a' -o -iname '*.flac' -o -iname '*.wav' \) | sort | awk 'BEGIN { srand(7) } { print rand() "\t" $0 }' | sort -n | cut -f2- | head -"${3:-40}" > "$OUT/songs"
N=$(sysctl -n hw.perflevel0.physicalcpu)
awk -v n="$N" -v to="$OUT/part." '{ print > (to NR % n) }' "$OUT/songs"
for p in "$OUT"/part.*; do "$OUT/compare" "$OUT"/*.mlmodelc "$OUT/model.net" "$HERE/model/ear.bin" < "$p" > "$p.out" & done
wait
cat "$OUT"/*.out | grep '^heard' | cut -d' ' -f2 | sort -n | awk '{ a[NR] = $1 } END { if (NR) print NR " stretches: likeness " a[int((NR + 1) / 2)] " in the middle, " a[1] " at worst" }'
cat "$OUT"/*.out | awk '
  $1 == "song" { n++; same += $2; if ($2 && (!worst || $3 < worst)) worst = $3 }
  $1 == "heard" { if ($2 < .999) bad++ }
  $1 == "unreadable" { un++ }
  $1 == "ms" { a += $2; b += $3; done++ }
  END { print n + 0 " songs, " un + 0 " unreadable. The same parts and letters: " same + 0 ". Their sounds: likeness " worst " at worst. Core ML " int(a / 1000) " s, the processor " int(b / 1000) " s"
        if (!n || bad) { print "models: FAILED, " bad + 0 " stretches"; exit 1 } print "models: OK" }'
