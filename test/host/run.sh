#!/bin/sh
# Host tests for the recorder's .m4a and .opus writers and the resampler (macOS: uses afconvert/afinfo).
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../.." && pwd)
OUT=${TMPDIR:-/tmp}/tapedeck-host-test
rm -rf "$OUT" && mkdir -p "$OUT"

echo "== make 10 s stereo test tone and encode AAC-LC 256k with afconvert"
python3 -I - "$OUT/tone.wav" <<'EOF'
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
afconvert -f m4af -d aac -b 256000 "$OUT/tone.wav" "$OUT/ref.m4a"
python3 -I "$HERE/mp4dump.py" aus "$OUT/ref.m4a" "$OUT/in.aus" >/dev/null
sips -Z 200 /System/Library/CoreServices/DefaultBackground.jpg --out "$OUT/cover.jpg" >/dev/null

echo "== build and run writer test"
cc -std=c11 -D_DEFAULT_SOURCE -Wall -Wextra -Werror -I"$ROOT/src" \
   "$ROOT/src/rec/m4a_writer.c" "$HERE/test_m4a.c" -o "$OUT/test_m4a"
"$OUT/test_m4a" "$OUT/in.aus" "$OUT/cover.jpg" "$OUT"

echo "== build and run file-helper test"
cc -std=c11 -D_DEFAULT_SOURCE -Wall -Wextra -Werror -I"$ROOT/src" \
   "$ROOT/src/rec/rec_files.c" "$HERE/test_files.c" -o "$OUT/test_files"
"$OUT/test_files" "$OUT"

echo "== CoreAudio reads both files"
afinfo "$OUT/full.m4a" | grep -E "File type|Data format|estimated duration|audio packets"
afinfo "$OUT/crash.m4a" | grep -E "estimated duration"

echo "== decodes cleanly"
afconvert -f WAVE -d LEI16 "$OUT/full.m4a" "$OUT/full.wav"
afconvert -f WAVE -d LEI16 "$OUT/crash.m4a" "$OUT/crash.wav"

echo "== AAC payload is bit-identical to the input"
python3 -I "$HERE/mp4dump.py" aus "$OUT/full.m4a" "$OUT/out.aus" >/dev/null
cmp "$OUT/in.aus" "$OUT/out.aus" && echo "identical: $(wc -c < "$OUT/in.aus") bytes"

echo "== tags"
python3 -I "$HERE/mp4dump.py" tags "$OUT/full.m4a"
python3 -I "$HERE/mp4dump.py" tags "$OUT/crash.m4a"
echo "== Opus: real packets from CoreAudio's encoder (48 kHz stereo, 160k)"
afconvert -f WAVE -d LEI16@48000 "$OUT/tone.wav" "$OUT/tone48.wav"
afconvert -f caff -d opus -b 160000 "$OUT/tone48.wav" "$OUT/ref.caf"
INFO=$(python3 -I "$HERE/oggdump.py" caf2pkts "$OUT/ref.caf" "$OUT/in.pkts")
echo "$INFO"
PRIME=$(echo "$INFO" | python3 -I -c 'import json,sys; print(json.load(sys.stdin)["priming"])')
VALID=$(echo "$INFO" | python3 -I -c 'import json,sys; print(json.load(sys.stdin)["valid_frames"])')

echo "== build and run Ogg Opus writer test"
cc -std=c11 -D_DEFAULT_SOURCE -Wall -Wextra -Werror -I"$ROOT/src" \
   "$ROOT/src/rec/ogg_opus_writer.c" "$HERE/test_ogg.c" -o "$OUT/test_ogg"
"$OUT/test_ogg" "$OUT/in.pkts" "$OUT/cover.jpg" "$PRIME" "$VALID" "$OUT"

echo "== structure, CRCs, tags"
for f in full nofit synced crash; do
  echo "-- $f.opus"; python3 -I "$HERE/oggdump.py" check "$OUT/$f.opus" "$OUT/$f-cover.jpg"
done
cmp "$OUT/cover.jpg" "$OUT/full-cover.jpg" && echo "embedded cover is byte-identical"

echo "== Opus payload is bit-identical to the input"
python3 -I "$HERE/oggdump.py" pkts "$OUT/full.opus" "$OUT/out.pkts"
cmp "$OUT/in.pkts" "$OUT/out.pkts" && echo "identical: $(wc -c < "$OUT/in.pkts") bytes"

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

echo "== build and run media reader test (reads back what the writers made, and Apple's file)"
cc -std=c11 -D_DEFAULT_SOURCE -Wall -Wextra -Werror -I"$ROOT/src" \
   "$ROOT/src/play/media_read.c" "$ROOT/src/play/mp3_file.c" "$HERE/test_media.c" -o "$OUT/test_media"
"$OUT/test_media" "$OUT"

echo "== build and run library test"
cc -std=c11 -D_DEFAULT_SOURCE -Wall -Wextra -Werror -I"$ROOT/src" \
   "$ROOT/src/lib/library.c" "$ROOT/src/lib/playlist.c" "$ROOT/src/play/media_read.c" "$ROOT/src/play/mp3_file.c" \
   "$HERE/test_library.c" -o "$OUT/test_library"
"$OUT/test_library" "$OUT"

echo "== listening history: clock set late, power cuts, 80 years of entries"
cc -std=c11 -D_DEFAULT_SOURCE -D_DARWIN_C_SOURCE -O1 -g -fsanitize=address,undefined -Wall -Wextra -Werror -I"$ROOT/src" \
   "$ROOT/src/lib/history.c" "$HERE/test_history.c" -o "$OUT/test_history"
TZ=UTC "$OUT/test_history" "$OUT"

if command -v lame >/dev/null; then
  echo "== MP3: tags of every kind, damaged files, seeking (encoded with lame)"
  M="$OUT/mp3" && mkdir -p "$M"
  python3 -I "$HERE/make_tone.py" "$OUT/tone60.wav" 60
  lame --quiet -b 192 --id3v2-only "$OUT/tone60.wav" "$OUT/cbr.mp3"
  lame --quiet -V2 "$OUT/tone60.wav" "$OUT/vbr.mp3"
  lame --quiet -t -b 128 "$OUT/tone60.wav" "$M/abr.mp3"
  python3 -I "$HERE/make_tone.py" "$OUT/tone10.wav" 10 22050 1
  lame --quiet -m m -b 48 "$OUT/tone10.wav" "$M/low.mp3"
  python3 -I "$HERE/make_mp3s.py" "$OUT/cbr.mp3" "$OUT/vbr.mp3" "$OUT/cover.jpg" "$M"
  cc -std=c11 -D_DEFAULT_SOURCE -g -fsanitize=address,undefined -Wall -Wextra -Werror -I"$ROOT/src" \
     "$ROOT/src/play/media_read.c" "$ROOT/src/play/mp3_file.c" "$HERE/test_mp3.c" -o "$OUT/test_mp3"
  "$OUT/test_mp3" "$M"
  python3 -I -c 'import sys
a, b = (open(p, "rb").read() for p in sys.argv[1:])
assert a.endswith(b) and len(b) > 0.99 * len(a), "frames differ from the file"
print("MP3 frames identical to the file:", len(b), "bytes")' "$OUT/cbr.mp3" "$M/cbr_frames.mp3"

  echo "== a library of 20,000 MP3s"
  python3 -I "$HERE/make_big.py" "$OUT/cbr.mp3" "$OUT/big"
  cc -std=c11 -D_DEFAULT_SOURCE -D_DARWIN_C_SOURCE -O2 -Wall -Wextra -Werror -I"$ROOT/src" "$ROOT/src/lib/library.c" \
     "$ROOT/src/play/media_read.c" "$ROOT/src/play/mp3_file.c" "$HERE/test_big.c" -o "$OUT/test_big"
  "$OUT/test_big" "$OUT/big"
  rm -rf "$OUT/big"
else
  echo "== SKIPPED: MP3 and large-library tests (install lame to run them)"
fi

echo "== build and run resampler test"
cc -std=c11 -D_DEFAULT_SOURCE -O2 -Wall -Wextra -Werror -I"$ROOT/src" \
   "$ROOT/src/rec/resample.c" "$HERE/test_resample.c" -o "$OUT/test_resample" -lm
"$OUT/test_resample"

echo "== build and run cover-art (BIP) XML test"
cc -std=c11 -D_DEFAULT_SOURCE -Wall -Wextra -Werror -I"$ROOT/src" \
   "$ROOT/src/bt/bip_xml.c" "$HERE/test_bip.c" -o "$OUT/test_bip"
"$OUT/test_bip" "$OUT/cover.jpg"

echo "== microphones to .opus: the real recorder on fake hardware"
cc -std=gnu11 -g -fsanitize=address,undefined -Wall -Wextra -Werror -DTAPEDECK_BOARD_WS43C "-DTD_ROOT=\"$OUT/card\"" \
   -I"$HERE/fake" -I"$ROOT/src" "$ROOT/src/rec/recorder.c" "$ROOT/src/audio/mic.c" "$ROOT/src/rec/rec_files.c" \
   "$ROOT/src/rec/m4a_writer.c" "$ROOT/src/rec/ogg_opus_writer.c" "$ROOT/src/rec/resample.c" "$ROOT/src/bt/bip_xml.c" \
   "$HERE/test_mic.c" -o "$OUT/test_mic" -lm
mkdir -p "$OUT/card"
"$OUT/test_mic" > "$OUT/mic.txt"
while read -r f; do python3 -I "$HERE/oggdump.py" check "$f"; done < "$OUT/mic.txt"
# every microphone block is in the file once, in order; only the pause (40 blocks) is missing
python3 -I "$HERE/oggdump.py" pkts "$(head -1 "$OUT/mic.txt")" "$OUT/mic.pkts"
python3 -I - "$OUT/mic.pkts" <<'PYEOF'
import re, sys
d = open(sys.argv[1], "rb").read()
n = [int.from_bytes(m[1:3], "little", signed=True) for m in re.findall(rb"(?s)\xfc.{4}", d)][:-1]
gaps = [b - a for a, b in zip(n, n[1:]) if b - a != 1]
assert 195 <= len(n) <= 205 and len(gaps) == 1 and 38 <= gaps[0] <= 44, (len(n), gaps)
print(f"{len(n)} blocks in order, one gap of {gaps[0]} at the pause")
PYEOF

echo "ALL HOST TESTS PASSED  (artifacts in $OUT)"
