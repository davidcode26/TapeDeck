#!/bin/sh
# AudioFiles' own tests: sh test/run.sh [FOLDER for what it makes] [keep]. keep: its WAV files stay, for whoever tests more with them.
# The deck's tests (test/host in Tape Deck) go on from here: M4A, Opus and MP3 need encoded sound to write and read.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
OUT=${1:-${TMPDIR:-/tmp}/audiofiles-test}
mkdir -p "$OUT/wav" "$OUT/flac"
CC="${CC:-cc} -std=c11 -D_DEFAULT_SOURCE -D_DARWIN_C_SOURCE -g -fsanitize=address,undefined -Wall -Wextra -Werror -I$HERE/include"
S=$HERE/src
READ="$S/media_read.c $S/flac_file.c $S/bigfile.c $S/mp3_file.c $S/pcm_conv.c $S/chan_mix.c"

echo "== WAV: every depth, 32 channels, power cuts, over 4 GB, and high rates brought down"
$CC -O1 $READ "$HERE/test/test_wav.c" -o "$OUT/test_wav" -lm                # test_wav.c has wav_file.c in it
"$OUT/test_wav" "$OUT/wav"
if command -v afinfo >/dev/null; then for f in w0 w3 w4 cut3 big; do afinfo "$OUT/wav/$f.wav" | grep -E "Data format|estimated duration" | sed "s/^/$f: /"; done; fi

echo "== FLAC: bit for bit from any place, power cuts, damage"
$CC -O2 $READ "$S/wav_file.c" "$HERE/test/test_flac.c" -o "$OUT/test_flac" -lm
"$OUT/test_flac" "$OUT/flac"
if command -v flac >/dev/null; then sh "$HERE/test/flac_both.sh" "$OUT/test_flac" "$OUT/flac"; else echo "== SKIPPED: against the real flac (install it to run this)"; fi
rm -rf "$OUT/flac"

echo "== any number of channels to any other"
$CC -O2 "$S/chan_mix.c" "$HERE/test/test_chan_mix.c" -o "$OUT/test_chan_mix" -lm
"$OUT/test_chan_mix"

echo "== the example: a WAV into a FLAC with a title, and that one into another"
$CC -O1 $S/*.c "$HERE/examples/to_flac.c" -o "$OUT/to_flac" -lm
python3 - "$OUT" <<'PY'
import math, struct, sys, wave
n = 44100 * 3
pcm = b''.join(struct.pack('<hh', int(9000 * math.sin(i * 0.05) + (i * 7919 % 301) - 150), int(7000 * math.sin(i * 0.031))) for i in range(n))
with wave.open(sys.argv[1] + '/tone.wav', 'wb') as w:
    w.setnchannels(2); w.setsampwidth(2); w.setframerate(44100); w.writeframes(pcm)
open(sys.argv[1] + '/tone.raw', 'wb').write(pcm)
PY
"$OUT/to_flac" "$OUT/tone.wav" "$OUT/one.flac" "First title" > /dev/null
"$OUT/to_flac" "$OUT/one.flac" "$OUT/two.flac" "Second title"
[ "$("$OUT/to_flac" "$OUT/two.flac")" = 'FLAC, 44100 Hz, 2 channels, 3.000 s, "Second title" by ""' ]
"$OUT/test_flac" -d "$OUT/two.flac" "$OUT/two.raw" > /dev/null
cmp "$OUT/two.raw" "$OUT/tone.raw"                                      # the sound is the very same after both copies
[ "$(wc -c < "$OUT/two.flac")" -lt "$(wc -c < "$OUT/tone.wav")" ]
if "$OUT/to_flac" "$OUT/tone.raw" > /dev/null 2>&1; then echo "something that isn't a sound file was read" >&2; exit 1; fi
rm -f "$OUT/tone.wav" "$OUT/tone.raw" "$OUT/one.flac" "$OUT/two.flac" "$OUT/two.raw"
[ "${2:-}" = keep ] || rm -rf "$OUT/wav"
echo "AUDIOFILES OK"
