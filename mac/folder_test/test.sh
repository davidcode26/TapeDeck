#!/bin/sh
# The Mac app's folder mode, on a folder made for it: sh mac/folder_test/test.sh       (after a build of the app)
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../.." && pwd)
CHIP=$(ls -d "$HOME"/Library/Caches/tapedeck-mac/build*/chip | head -1)
FF=$ROOT/components/fatfs/src
OUT=$(mktemp -d)
for x in "" "-DMOVE -Drenamex_np=elsewhere"; do
  D=$(mktemp -d "$OUT/XXXXXX")
  # shellcheck disable=SC2086
  clang -g -O1 -std=gnu11 -Wall -Wextra -fsanitize=address,undefined $x -I"$CHIP" -isystem "$FF" -c "$HERE/../folder.c" -o "$D/folder.o"
  clang -g -O1 -std=gnu11 -Wall -Wextra -fsanitize=address,undefined ${x:+-DMOVE} -I"$CHIP" -isystem "$FF" "$HERE/test.c" "$D"/*.o -framework CoreFoundation -o "$D/test"
  mkdir "$D/run"
  "$D/test" "$D/run"
done
