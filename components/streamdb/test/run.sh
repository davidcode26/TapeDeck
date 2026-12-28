#!/bin/sh
# StreamDB's own tests: sh test/run.sh [FOLDER for what it makes]. On a Mac or on Linux: the test measures memory with malloc_size or malloc_usable_size.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
OUT=${1:-${TMPDIR:-/tmp}/streamdb-test}
mkdir -p "$OUT"
CC="${CC:-cc} -std=c11 -D_DEFAULT_SOURCE -D_DARWIN_C_SOURCE -Wall -Wextra -Werror -I$HERE/include"

# with every check the compiler has, then as many rows as a large library has
for v in "1000 -O1 -g -fsanitize=address,undefined" "50000 -O2"; do
  n=${v%% *}; rm -rf "$OUT/flow"; mkdir -p "$OUT/flow"
  echo "== tables with $n songs: columns, changes, lists by number, search, joins, logs; damage and power cuts"
  # flow.c is built with counted memory and files, so the test can say how much it took
  $CC ${v#* } -include "$HERE/test/flow_counted.h" -c "$HERE/src/flow.c" -o "$OUT/flow.o"
  $CC ${v#* } "$HERE/test/test_flow.c" "$OUT/flow.o" -o "$OUT/test_flow"
  "$OUT/test_flow" "$OUT/flow" "$n"
done

echo "== the example: counting lines, and going on where it left off"
$CC -O1 -g -fsanitize=address,undefined "$HERE/src/flow.c" "$HERE/examples/count.c" -o "$OUT/count"
rm -f "$OUT/count.tbl"
printf 'rain\nsurf\nrain\n\nbrook\nrain\n' | "$OUT/count" "$OUT/count.tbl" | sort > "$OUT/count1.txt"
printf 'surf\nthunder\n' | "$OUT/count" "$OUT/count.tbl" | sort > "$OUT/count2.txt"
cat "$OUT/count2.txt"
[ "$(tr '\t\n' ' ,' < "$OUT/count1.txt")" = "1 brook,1 surf,3 rain," ]
[ "$(tr '\t\n' ' ,' < "$OUT/count2.txt")" = "1 brook,1 thunder,2 surf,3 rain," ]
# a damaged table is noticed, and stays as it was
printf 'x' | dd of="$OUT/count.tbl" bs=1 seek=20 conv=notrunc 2>/dev/null
cp "$OUT/count.tbl" "$OUT/damaged.tbl"
if printf 'surf\n' | "$OUT/count" "$OUT/count.tbl" > /dev/null 2>&1; then echo "a damaged table went unnoticed" >&2; exit 1; fi
cmp -s "$OUT/count.tbl" "$OUT/damaged.tbl"
[ ! -e "$OUT/count.tbl.tmp" ]
echo "STREAMDB OK"
