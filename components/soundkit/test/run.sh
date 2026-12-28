#!/bin/sh
# SoundKit's own tests: sh test/run.sh [FOLDER for what it makes]
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
OUT=${1:-${TMPDIR:-/tmp}/soundkit-test}
mkdir -p "$OUT"
CC="${CC:-cc} -std=c11 -D_DEFAULT_SOURCE -Wall -Wextra -Werror -I$HERE/include"
SAN="-O1 -g -fsanitize=address,undefined"
S=$HERE/src

echo "== resampler: any rate to any other"
$CC -O2 "$S/resample.c" "$HERE/test/test_resample.c" -o "$OUT/test_resample" -lm
"$OUT/test_resample"

echo "== effects: equalizer, compressor, reverb, limiter"
$CC $SAN "$S/effects.c" "$HERE/test/test_effects.c" -o "$OUT/test_effects" -lm
"$OUT/test_effects"

if command -v say >/dev/null && command -v afconvert >/dev/null; then
  echo "== noise reduction: macOS's voice plus hiss, fan and hum"
  say -o "$OUT/say.aiff" "[[slnc 2000]] The quick brown fox jumps over the lazy dog. [[slnc 900]] She sells sea shells by the sea shore, and the shells she sells are surely sea shells. [[slnc 700]] Please bring the paper, five fresh figs, and a small cup of coffee. [[slnc 2000]]"
  afconvert -f WAVE -d LEI16@48000 -c 1 "$OUT/say.aiff" "$OUT/say.wav"
  python3 -I "$HERE/test/make_babble.py" "$OUT/babble.wav" 40
  $CC $SAN "$S/denoise.c" "$HERE/test/test_denoise.c" -o "$OUT/test_denoise" -lm
  "$OUT/test_denoise" "$OUT/say.wav" "$OUT/babble.wav" "$OUT"
else
  echo "== SKIPPED: noise reduction (it is tested with macOS's voice)"
fi

rm -f "$OUT"/*.wav "$OUT"/*.aiff "$OUT"/*.txt
echo "SOUNDKIT OK"
