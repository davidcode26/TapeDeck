#!/bin/sh
# AudioFiles' own tests: sh test/run.sh [FOLDER for what it makes] [keep]. keep: its WAV files stay, for whoever tests more with them.
# keep also leaves the tone, the cover and what the M4A and Opus writers made. The MP3 writer, the reader and the tag editor are tested by the
# deck's tests (test/host in Tape Deck), which go on from here.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
OUT=${1:-${TMPDIR:-/tmp}/audiofiles-test}
mkdir -p "$OUT/wav" "$OUT/flac"
CC="${CC:-cc} -std=c11 -D_DEFAULT_SOURCE -D_DARWIN_C_SOURCE -g -fsanitize=address,undefined -Wall -Wextra -Werror -I$HERE/include"
S=$HERE/src
READ="$S/media_read.c $S/asf_file.c $S/flac_file.c $S/bigfile.c $S/mp3_file.c $S/pcm_conv.c $S/chan_mix.c"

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

# AAC and Opus are made by macOS's encoders. Without them the same tone as they encoded it once is taken from test/fixtures, so that
# everything but what macOS itself checks runs on Linux too. The cover is one that Soundscapes painted.
MAC=; if command -v afconvert >/dev/null && command -v afinfo >/dev/null; then MAC=1; fi
echo "== a 10 s stereo test tone as AAC-LC 256k${MAC:+, encoded with afconvert}"
python3 - "$OUT/tone.wav" <<'EOF'
import math, struct, sys, wave
sr = 44100
with wave.open(sys.argv[1], "wb") as w:
    w.setnchannels(2); w.setsampwidth(2); w.setframerate(sr)
    frames = bytearray()
    for i in range(sr * 10):
        t = i / sr
        f = 220 + 660 * t / 10                       # slow sweep
        l = int(12000 * math.sin(2 * math.pi * f * t))
        r = int(12000 * math.sin(2 * math.pi * f * 1.5 * t))
        frames += struct.pack("<hh", l, r)
    w.writeframes(bytes(frames))
EOF
if [ -n "$MAC" ]; then afconvert -f m4af -d aac -b 256000 "$OUT/tone.wav" "$OUT/ref.m4a"; else cp "$HERE/test/fixtures/ref.m4a" "$OUT/ref.m4a"; fi
python3 -I "$HERE/test/mp4dump.py" aus "$OUT/ref.m4a" "$OUT/in.aus" >/dev/null
cp "$HERE/test/fixtures/cover.jpg" "$OUT/cover.jpg"

echo "== M4A writer: tags, cover, a power cut"
# a power cut is a writer that is never closed: what it held is no leak to look for, here and for Opus below
$CC "$S/m4a_writer.c" "$HERE/test/test_m4a.c" -o "$OUT/test_m4a"
ASAN_OPTIONS=detect_leaks=0 "$OUT/test_m4a" "$OUT/in.aus" "$OUT/cover.jpg" "$OUT"

if [ -n "$MAC" ]; then
echo "== CoreAudio reads both files"
afinfo "$OUT/full.m4a" | grep -E "File type|Data format|estimated duration|audio packets"
afinfo "$OUT/crash.m4a" | grep -E "estimated duration"

echo "== decodes cleanly"
afconvert -f WAVE -d LEI16 "$OUT/full.m4a" "$OUT/full.wav"
afconvert -f WAVE -d LEI16 "$OUT/crash.m4a" "$OUT/crash.wav"
fi

echo "== AAC payload is bit-identical to the input"
python3 -I "$HERE/test/mp4dump.py" aus "$OUT/full.m4a" "$OUT/out.aus" >/dev/null
cmp "$OUT/in.aus" "$OUT/out.aus" && echo "identical: $(wc -c < "$OUT/in.aus") bytes"

echo "== tags"
python3 -I "$HERE/test/mp4dump.py" tags "$OUT/full.m4a"
python3 -I "$HERE/test/mp4dump.py" tags "$OUT/crash.m4a"

echo "== Opus: real packets from CoreAudio's encoder (48 kHz stereo, 160k)"
if [ -n "$MAC" ]; then
  afconvert -f WAVE -d LEI16@48000 "$OUT/tone.wav" "$OUT/tone48.wav"
  afconvert -f caff -d opus -b 160000 "$OUT/tone48.wav" "$OUT/ref.caf"
else cp "$HERE/test/fixtures/ref.caf" "$OUT/ref.caf"; fi
INFO=$(python3 -I "$HERE/test/oggdump.py" caf2pkts "$OUT/ref.caf" "$OUT/in.pkts")
echo "$INFO"
PRIME=$(echo "$INFO" | python3 -I -c 'import json,sys; print(json.load(sys.stdin)["priming"])')
VALID=$(echo "$INFO" | python3 -I -c 'import json,sys; print(json.load(sys.stdin)["valid_frames"])')

echo "== Opus writer: tags, cover, a power cut"
$CC "$S/ogg_opus_writer.c" "$S/bigfile.c" "$HERE/test/test_ogg.c" -o "$OUT/test_ogg"
ASAN_OPTIONS=detect_leaks=0 "$OUT/test_ogg" "$OUT/in.pkts" "$OUT/cover.jpg" "$PRIME" "$VALID" "$OUT"

echo "== structure, CRCs, tags"
for f in full nofit synced crash; do
  echo "-- $f.opus"; python3 -I "$HERE/test/oggdump.py" check "$OUT/$f.opus" "$OUT/$f-cover.jpg"
done
cmp "$OUT/cover.jpg" "$OUT/full-cover.jpg" && echo "embedded cover is byte-identical"

echo "== Opus payload is bit-identical to the input"
python3 -I "$HERE/test/oggdump.py" pkts "$OUT/full.opus" "$OUT/out.pkts"
cmp "$OUT/in.pkts" "$OUT/out.pkts" && echo "identical: $(wc -c < "$OUT/in.pkts") bytes"

if [ -n "$MAC" ]; then
echo "== CoreAudio reads and decodes the .opus files"
for f in full nofit synced crash; do
  afinfo "$OUT/$f.opus" | grep -E "estimated duration" | sed "s/^/$f: /"
  afconvert -f WAVE -d LEI16 "$OUT/$f.opus" "$OUT/$f-opus.wav"
done
FRAMES=$(( $(afinfo "$OUT/full-opus.wav" | sed -n 's/^audio bytes: //p') / 4 ))
echo "decoded full.opus: $FRAMES frames (source $VALID, afinfo duration above is exact)"
# RFC 7845: samples out = last granule - pre-skip, which oggdump shows is exactly $VALID.
# CoreAudio's Ogg Opus decode drops the pre-skip a second time (its own CAF decodes fine),
# so allow exactly that much.
[ "$FRAMES" -eq "$VALID" ] || [ "$FRAMES" -eq $(( VALID - PRIME )) ] || { echo "FAIL: end trim / pre-skip"; exit 1; }
else echo "== SKIPPED: macOS reading the files back (no afconvert here)"; fi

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
[ "${2:-}" = keep ] || { rm -rf "$OUT/wav"; rm -f "$OUT"/*.m4a "$OUT"/*.opus "$OUT"/*.wav "$OUT"/*.caf "$OUT"/*.aus "$OUT"/*.pkts "$OUT"/*.jpg; }
echo "AUDIOFILES OK"
