#!/bin/sh
# Copies whole cards and uses them, exFAT and FAT32, with plain files as the drives. Needs the app built once.
set -eu
HERE=$(cd "$(dirname "$0")" && pwd); ROOT=$(cd "$HERE/../.." && pwd)
OUT=$HOME/Library/Caches/tapedeck-mac/build
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
FF=$ROOT/components/fatfs/src
SANF="-g -O1 -fsanitize=address,undefined -arch arm64"
for f in ff ffunicode; do clang -g -O1 -arch arm64 -w -std=gnu11 -include sys/param.h -I"$OUT/chip" -c "$FF/$f.c" -o "$T/$f.o" & done; wait
clang $SANF -std=gnu11 -Wall -Wextra -Wno-unused-parameter -Wno-sign-compare -DTAPEDECK_BOARD_WS43C -I"$OUT/chip" -I"$ROOT/mac" -I"$ROOT/src" -isystem "$FF" "$HERE/test_card.c" "$ROOT/mac/card.c" "$ROOT/mac/folder.c" "$ROOT/mac/chip.c" -framework CoreFoundation "$T"/*.o -o "$T/t"
bad=0
for gb in 64 8; do
  mkdir "$T/$gb"
  for i in 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16; do (cd "$T/$gb" && ../t $i $gb 2>>log) || { echo "$gb GB, step $i"; tail -3 "$T/$gb/log"; bad=1; }; done
done
[ $bad = 0 ] && echo "cards: ok"
