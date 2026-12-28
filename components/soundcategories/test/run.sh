#!/bin/sh
# SoundCategories' own tests, on a computer: sh test/run.sh [FOLDER for what it makes]. Needs a C compiler, and SongParts and SongID beside this folder.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
PARTS=${SONGPARTS:-$HERE/../songparts}
ID=${SONGID:-$HERE/../songid}
OUT=${1:-${TMPDIR:-/tmp}/soundcategories-test}
mkdir -p "$OUT"
${CC:-cc} -std=c11 -D_DEFAULT_SOURCE -D_DARWIN_C_SOURCE -O2 -g -fsanitize=address,undefined -Wall -Wextra -Werror -I"$HERE/include" -I"$PARTS/include" -I"$ID/include" \
  "$HERE/src/tags.c" "$HERE/src/tags_data.c" "$HERE/src/says.c" "$HERE/src/clusters.c" "$PARTS/src/record.c" "$ID/src/song_id.c" "$HERE/test/test_categories.c" -o "$OUT/test_categories" -lm
"$OUT/test_categories"
echo "SOUNDCATEGORIES OK"
