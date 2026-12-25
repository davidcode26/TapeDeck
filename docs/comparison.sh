#!/bin/sh
# Makes docs/comparison.png from comparison.html, with Chrome.   sh docs/comparison.sh [OUT.png]
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
TO=${1:-$HERE/comparison.png}
CHROME=${CHROME:-/Applications/Google Chrome.app/Contents/MacOS/Google Chrome}
OUT=$(mktemp -d)
trap 'rm -rf "$OUT"' EXIT
"$CHROME" --headless --disable-gpu --hide-scrollbars --force-device-scale-factor=2 --user-data-dir="$OUT/profile" --no-first-run \
  --virtual-time-budget=8000 --window-size=1320,1942 --screenshot="$OUT/out.png" "file://$HERE/comparison.html" 2> "$OUT/log" || { cat "$OUT/log" >&2; exit 1; }
cp "$OUT/out.png" "$TO"
