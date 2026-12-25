#!/bin/sh
# MiniMDNS's own tests: sh test/run.sh [FOLDER for what it makes]
# They make and read packets; nothing is sent. The example is only built, since a test shouldn't depend on the network it runs in.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
OUT=${1:-${TMPDIR:-/tmp}/minimdns-test}
mkdir -p "$OUT"
CC="${CC:-cc} -std=gnu11 -Wall -Wextra -Werror -I$HERE/include"

echo "== how a device is found on the network: what it answers, and damaged questions"
$CC -g -O1 -fsanitize=address,undefined -DMD_NO_NET "$HERE/src/mdns_say.c" "$HERE/src/mdns_ask.c" "$HERE/test/test_mdns.c" -o "$OUT/test_mdns"
"$OUT/test_mdns"

echo "== the example, and the part that uses the network: built"
$CC "$HERE/src/mdns_ask.c" "$HERE/src/mdns_say.c" "$HERE/examples/browse.c" -o "$OUT/browse"

echo "MINIMDNS OK"
