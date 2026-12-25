#!/bin/sh
# WebText's own tests: sh test/run.sh [FOLDER for what it makes]
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
OUT=${1:-${TMPDIR:-/tmp}/webtext-test}
mkdir -p "$OUT"
CC="${CC:-cc} -std=c11 -D_DEFAULT_SOURCE -Wall -Wextra -Werror -I$HERE/include"

echo "== JSON as it comes in, addresses, text"
$CC -O1 -g -fsanitize=address,undefined "$HERE/src/webtext.c" "$HERE/test/test_webtext.c" -o "$OUT/test_webtext"
"$OUT/test_webtext"

echo "== the example"
$CC "$HERE/src/webtext.c" "$HERE/examples/stations.c" -o "$OUT/stations"
[ "$(printf '[{"name":"Radio One","bitrate":128},{"name":"Zwei"}]' | "$OUT/stations" | tr '\n' ';')" = "  name: Radio One;  bitrate: 128;-- that was number 1;  name: Zwei;-- that was number 2;" ]
! printf '<html>' | "$OUT/stations" 2>/dev/null

echo "WEBTEXT OK"
