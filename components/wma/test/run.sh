#!/bin/sh
# The WMA decoder's own test: sh test/run.sh [FOLDER for what it makes]
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
OUT=${1:-${TMPDIR:-/tmp}/wma-test}
mkdir -p "$OUT"
${CC:-cc} -std=c11 -D_DEFAULT_SOURCE -D_DARWIN_C_SOURCE -g -O2 -fsanitize=address,undefined -Wall -Wextra -Werror -I"$HERE/include" "$HERE/test/test_wma.c" -o "$OUT/test_wma" -lm
"$OUT/test_wma"
