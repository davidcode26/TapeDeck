#!/bin/sh
# The locks of the iPhone, Mac and Android apps: sh mac/test/run.sh
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../.." && pwd)
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
C="cc -std=gnu11 -O2 -g -Wall -Wextra -Wno-unused-parameter -I$ROOT/mac -I$ROOT/src $HERE/test_locks.c $ROOT/mac/chip.c"
$C -fsanitize=thread -o "$T/races" &
$C -o "$T/locks"
wait
"$T/races" short
"$T/locks"
