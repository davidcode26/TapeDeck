#!/bin/sh
# AudioPrints' own tests, on a computer: sh test/run.sh [FOLDER for what it makes]. Needs a C compiler and python3.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
OUT=${1:-${TMPDIR:-/tmp}/audioprints-test}
mkdir -p "$OUT"
CC="${CC:-cc} -std=c11 -D_DEFAULT_SOURCE -D_DARWIN_C_SOURCE -O2 -g -fsanitize=address,undefined -Wall -Wextra -Werror -I$HERE/include"

echo "== prints: made-up songs found again in noise, from the middle, at other rates and in small pieces"
$CC "$HERE/src/print.c" "$HERE/src/tones.c" "$HERE/test/test_print.c" -o "$OUT/test_print" -lm
"$OUT/test_print"

echo "== the example: which of three songs a noisy clip is from"
python3 -I - "$OUT" <<'P'
import array, math, random, sys, wave
RATE = 8000
def song(seed, start, secs, noise):
    r = random.Random(seed)
    notes = [[220 * 2 ** (v + r.random()) for _ in range(400)] for v in range(3)]
    n = random.Random(seed * 31 + 7)
    out = array.array("h")
    for i in range(int(start * RATE), int((start + secs) * RATE)):
        t = i / RATE
        x = sum(math.sin(6.283185307 * notes[v][int(t / 0.3 / (v + 1)) % 400] * h * t) / h for v in range(3) for h in (1, 2, 3))
        out.append(int(x * 2500 + noise * (n.random() - 0.5) * 12000))
    return out
def save(name, pcm):
    with wave.open(f"{sys.argv[1]}/{name}.wav", "wb") as w:
        w.setnchannels(1); w.setsampwidth(2); w.setframerate(RATE); w.writeframes(pcm.tobytes())
for s in (1, 2, 3): save(f"song{s}", song(s, 0, 60, 0))
save("clip", song(2, 21.3, 25, 0.5))          # from the middle of the second, with noise
save("other", song(9, 5, 25, 0.5))            # a song that isn't among them
P
$CC "$HERE/src/print.c" "$HERE/src/tones.c" "$HERE/src/rough.c" "$HERE/examples/which_song.c" -o "$OUT/which_song" -lm
"$OUT/which_song" "$OUT/clip.wav" "$OUT/song1.wav" "$OUT/song2.wav" "$OUT/song3.wav" | tee "$OUT/which.txt"
grep -q "song2.wav, the clip begins 2[01]\.[0-9] s" "$OUT/which.txt"
if "$OUT/which_song" "$OUT/other.wav" "$OUT/song1.wav" "$OUT/song2.wav" "$OUT/song3.wav" > "$OUT/none.txt"; then echo "named a song that wasn't there" >&2; cat "$OUT/none.txt" >&2; exit 1; fi
tail -1 "$OUT/none.txt"
echo "AUDIOPRINTS OK"
