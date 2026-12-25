#!/bin/sh
# NetKit's own tests: sh test/run.sh [FOLDER for what it makes]
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
OUT=${1:-${TMPDIR:-/tmp}/netkit-test}
mkdir -p "$OUT"
CC="${CC:-cc} -std=gnu11 -Wall -Wextra -Werror -I$HERE/include"
SAN="-g -O1 -fsanitize=address,undefined"

echo "== sealed messages: the values printed in RFC 8439, and tampering"
$CC $SAN "$HERE/src/seal.c" "$HERE/test/test_seal.c" -o "$OUT/test_seal"
"$OUT/test_seal"

echo "== waking a board: only by its group, and never twice with the same words"
$CC $SAN "$HERE/src/wake.c" "$HERE/src/seal.c" "$HERE/test/test_wake.c" -o "$OUT/test_wake"
"$OUT/test_wake"

echo "== Wi-Fi: which network and when, and who needs it"
$CC $SAN "$HERE/src/net_brain.c" "$HERE/src/net_hold.c" "$HERE/test/test_net.c" -o "$OUT/test_net" -lpthread
"$OUT/test_net"

echo "== the example"
$CC "$HERE/src/seal.c" "$HERE/examples/sealed.c" -o "$OUT/sealed"
"$OUT/sealed" "see you at eight" | grep -qx "opened: see you at eight"
"$OUT/sealed" "see you at eight" | grep -qx "changed on the way: refused"

echo "NETKIT OK"
