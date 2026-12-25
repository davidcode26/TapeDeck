#!/bin/sh
# SoundKit's own tests: sh test/run.sh [FOLDER for what it makes]
# The soundscapes are also tested as songs of a library, by the deck's tests (test/host in Tape Deck).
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

echo "== the example: a scene's text into a WAV at 44.1 kHz"
$CC $SAN $S/*.c "$HERE/examples/scene.c" -o "$OUT/scene" -lm -lpthread
for s in surf rain brook; do
  printf 'scene = %s\ntitle = Six seconds of %s\nlength = 6 s\nseed = 7\n' $s $s > "$OUT/$s.txt"
  "$OUT/scene" "$OUT/$s.txt" "$OUT/$s.wav"
  "$OUT/scene" "$OUT/$s.txt" "$OUT/again.wav" > /dev/null
  cmp "$OUT/$s.wav" "$OUT/again.wav"                    # with a seed it is the same sound every time
done
python3 - "$OUT" <<'PY'
import math, struct, sys, wave
for s in ('surf', 'rain', 'brook'):
    w = wave.open(sys.argv[1] + '/' + s + '.wav')
    assert (w.getframerate(), w.getnchannels(), w.getsampwidth()) == (44100, 2, 2), s
    n = w.getnframes(); assert abs(n - 6 * 44100) < 200, (s, n)
    v = struct.unpack('<%dh' % (2 * n), w.readframes(n))
    db = 10 * math.log10(sum(x * x for x in v) / len(v) / 32768 ** 2 + 1e-12)
    assert -60 < db < -6 and max(map(abs, v)) < 32767, (s, db)      # there is sound, and it doesn't clip
    print('  %s: %.1f dB' % (s, db))
PY
printf 'scene = desert\n' > "$OUT/no.txt"
if "$OUT/scene" "$OUT/no.txt" "$OUT/no.wav" > /dev/null 2>&1; then echo "a scene that doesn't exist was made" >&2; exit 1; fi
rm -f "$OUT"/*.wav "$OUT"/*.aiff "$OUT"/*.txt
echo "SOUNDKIT OK"
