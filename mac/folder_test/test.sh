#!/bin/sh
# The Mac app's folder mode, on a folder and a card made for it: sh mac/folder_test/test.sh       (after a build of the app)
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../.." && pwd)
CHIP=$(ls -d "$HOME"/Library/Caches/tapedeck-mac/build*/chip | head -1)
FF=$ROOT/components/fatfs/src
OUT=$(mktemp -d)
for x in "" "-DMOVE -Drenamex_np=elsewhere"; do
  D=$(mktemp -d "$OUT/XXXXXX")
  clang -g -O1 -std=gnu11 -w -include sys/param.h -I"$CHIP" -c "$FF/ff.c" -o "$D/ff.o"
  clang -g -O1 -std=gnu11 -w -include sys/param.h -I"$CHIP" -c "$FF/ffunicode.c" -o "$D/uni.o"
  # shellcheck disable=SC2086
  clang -g -O1 -std=gnu11 -Wall -Wextra -fsanitize=address,undefined $x -I"$CHIP" -isystem "$FF" -c "$HERE/../folder.c" -o "$D/folder.o"
  clang -g -O1 -std=gnu11 -Wall -Wextra -fsanitize=address,undefined ${x:+-DMOVE} -I"$CHIP" -isystem "$FF" "$HERE/test.c" "$D"/*.o -framework CoreFoundation -o "$D/test"
  mkdir "$D/run"
  "$D/test" "$D/run"
done
