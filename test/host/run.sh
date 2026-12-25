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
cc -std=c11 -D_DEFAULT_SOURCE -Wall -Wextra -Werror -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/soundkit/include" \
   "$ROOT/components/audiofiles/src/m4a_writer.c" "$HERE/test_m4a.c" -o "$OUT/test_m4a"
"$OUT/test_m4a" "$OUT/in.aus" "$OUT/cover.jpg" "$OUT"

echo "== build and run file-helper test"
cc -std=c11 -D_DEFAULT_SOURCE -Wall -Wextra -Werror -Dmkdir=card_mkdir -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/soundkit/include" \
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
cc -std=c11 -D_DEFAULT_SOURCE -Wall -Wextra -Werror -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/soundkit/include" \
   "$ROOT/components/audiofiles/src/ogg_opus_writer.c" "$ROOT/components/audiofiles/src/bigfile.c" "$HERE/test_ogg.c" -o "$OUT/test_ogg"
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

echo "== soundscapes"
cc -std=c11 -D_DEFAULT_SOURCE -O2 -Wall -Wextra -Werror -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/soundkit/include" \
   "$ROOT/components/audiofiles/src/media_read.c" "$ROOT/src/play/media_scape.c" "$ROOT/components/soundkit/src/scape.c" "$ROOT/components/soundkit/src/surf.c" "$ROOT/components/soundkit/src/rain.c" "$ROOT/components/soundkit/src/brook.c" "$ROOT/components/soundkit/src/synth.c" "$ROOT/components/soundkit/src/scape_cover.c" "$ROOT/components/audiofiles/src/flac_file.c" "$ROOT/components/audiofiles/src/bigfile.c" "$ROOT/components/audiofiles/src/mp3_file.c" "$ROOT/components/audiofiles/src/wav_file.c" "$ROOT/components/audiofiles/src/pcm_conv.c" "$ROOT/components/audiofiles/src/chan_mix.c" "$HERE/test_scape.c" -o "$OUT/test_scape" -lm
"$OUT/test_scape" "$OUT"

echo "== build and run media reader test (reads back what the writers made, and Apple's file)"
cc -std=c11 -D_DEFAULT_SOURCE -Wall -Wextra -Werror -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/soundkit/include" \
   "$ROOT/components/audiofiles/src/media_read.c" "$ROOT/src/play/media_scape.c" "$ROOT/components/soundkit/src/scape.c" "$ROOT/components/soundkit/src/surf.c" "$ROOT/components/soundkit/src/rain.c" "$ROOT/components/soundkit/src/brook.c" "$ROOT/components/soundkit/src/synth.c" "$ROOT/components/soundkit/src/scape_cover.c" "$ROOT/components/audiofiles/src/flac_file.c" "$ROOT/components/audiofiles/src/bigfile.c" "$ROOT/components/audiofiles/src/mp3_file.c" "$ROOT/components/audiofiles/src/wav_file.c" "$ROOT/components/audiofiles/src/pcm_conv.c" "$ROOT/components/audiofiles/src/chan_mix.c" "$HERE/test_media.c" -o "$OUT/test_media" -lm
"$OUT/test_media" "$OUT"

echo "== WAV, FLAC and channels: the audio files' own tests"
sh "$ROOT/components/audiofiles/test/run.sh" "$OUT/audiofiles" keep

echo "== names and places in finished files, and the power failing at any point of that"
cc -std=c11 -D_DEFAULT_SOURCE -D_DARWIN_C_SOURCE -O1 -g -fsanitize=address,undefined -Wall -Wextra -Werror -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/soundkit/include" \
   "$ROOT/components/audiofiles/src/media_read.c" "$ROOT/src/play/media_scape.c" "$ROOT/components/soundkit/src/scape.c" "$ROOT/components/soundkit/src/surf.c" "$ROOT/components/soundkit/src/rain.c" "$ROOT/components/soundkit/src/brook.c" "$ROOT/components/soundkit/src/synth.c" "$ROOT/components/soundkit/src/scape_cover.c" "$ROOT/components/audiofiles/src/flac_file.c" "$ROOT/components/audiofiles/src/bigfile.c" "$ROOT/components/audiofiles/src/mp3_file.c" "$ROOT/components/audiofiles/src/wav_file.c" "$ROOT/components/audiofiles/src/pcm_conv.c" "$ROOT/components/audiofiles/src/chan_mix.c" \
   "$ROOT/components/audiofiles/src/ogg_opus_writer.c" "$ROOT/components/audiofiles/src/m4a_writer.c" "$ROOT/components/audiofiles/src/mp3_writer.c" "$ROOT/src/rec/rec_files.c" "$ROOT/src/lib/labels.c" "$HERE/test_tags.c" -o "$OUT/test_tags" -lm
mkdir -p "$OUT/tags" && "$OUT/test_tags" "$OUT/tags" "$OUT/in.aus" "$OUT/cover.jpg" "$OUT/audiofiles/wav/big.wav"
rm -rf "$OUT/tags" "$OUT/audiofiles/wav/big.wav"

echo "== track IDs: always the same ones, and right by Python's uuid too"
sh "$ROOT/components/audioprints/test/run.sh" "$OUT/audioprints"

cc -std=c11 -D_DEFAULT_SOURCE -D_DARWIN_C_SOURCE -O1 -g -fsanitize=address,undefined -Wall -Wextra -Werror -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/soundkit/include" "$ROOT/src/lib/song_id.c" "$HERE/test_song_id.c" -o "$OUT/test_song_id"
"$OUT/test_song_id" > "$OUT/ids.txt"
python3 -I - > "$OUT/ids2.txt" <<'PY'
import uuid
n = uuid.UUID("7c1e520b-93d4-4f68-a537-0ec961f28d14")
x = "x" * 159
for t in ("bjork\nhoppipolla\nvetrarnott\n\n24", "Перо\n愛\naero oeuvre\n2026 12 22t10 30 05\n214748", "\n".join([x[:L]] * 4) + "\n0" if (L := 155) else ""): print(uuid.uuid5(n, t))
PY
cmp "$OUT/ids.txt" "$OUT/ids2.txt"
grep -qx 07f2fce4-7a22-56e1-ac57-e6d6a5565c63 "$OUT/ids.txt"

echo "== build and run library test"
cc -std=c11 -D_DEFAULT_SOURCE -Wall -Wextra -Werror -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/soundkit/include" \
   "$ROOT/src/lib/library.c" "$ROOT/components/streamdb/src/flow.c" "$ROOT/src/lib/device.c" "$ROOT/src/lib/song_id.c" "$ROOT/src/lib/playlist.c" "$ROOT/src/rec/rec_files.c" "$ROOT/components/audiofiles/src/media_read.c" "$ROOT/src/play/media_scape.c" "$ROOT/components/soundkit/src/scape.c" "$ROOT/components/soundkit/src/surf.c" "$ROOT/components/soundkit/src/rain.c" "$ROOT/components/soundkit/src/brook.c" "$ROOT/components/soundkit/src/synth.c" "$ROOT/components/soundkit/src/scape_cover.c" "$ROOT/components/audiofiles/src/flac_file.c" "$ROOT/components/audiofiles/src/bigfile.c" "$ROOT/components/audiofiles/src/mp3_file.c" "$ROOT/components/audiofiles/src/wav_file.c" "$ROOT/components/audiofiles/src/pcm_conv.c" "$ROOT/components/audiofiles/src/chan_mix.c" \
   "$HERE/test_library.c" -o "$OUT/test_library" -lm
"$OUT/test_library" "$OUT"

echo "== where songs are from: radio, server, Bluetooth, imported, live"
cc -std=c11 -D_DEFAULT_SOURCE -D_DARWIN_C_SOURCE -O1 -g -fsanitize=address,undefined -Wall -Wextra -Werror -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/soundkit/include" \
   "$ROOT/src/lib/library.c" "$ROOT/components/streamdb/src/flow.c" "$ROOT/src/lib/device.c" "$ROOT/src/lib/song_id.c" "$ROOT/src/rec/rec_files.c" "$ROOT/components/audiofiles/src/media_read.c" "$ROOT/src/play/media_scape.c" "$ROOT/components/soundkit/src/scape.c" "$ROOT/components/soundkit/src/surf.c" "$ROOT/components/soundkit/src/rain.c" "$ROOT/components/soundkit/src/brook.c" "$ROOT/components/soundkit/src/synth.c" "$ROOT/components/soundkit/src/scape_cover.c" "$ROOT/components/audiofiles/src/flac_file.c" "$ROOT/components/audiofiles/src/bigfile.c" "$ROOT/components/audiofiles/src/mp3_file.c" "$ROOT/components/audiofiles/src/wav_file.c" "$ROOT/components/audiofiles/src/pcm_conv.c" "$ROOT/components/audiofiles/src/chan_mix.c" \
   "$HERE/test_source.c" -o "$OUT/test_source" -lm
rm -rf "$OUT/source"; mkdir -p "$OUT/source" && "$OUT/test_source" "$OUT/source"
rm -rf "$OUT/source"

echo "== where the songs are: only in the index, read while it changes, damaged; and 50,000 of them"
for x in thread address,undefined; do
  cc -std=gnu11 -O1 -g -fsanitize=$x -Wall -Wextra -Werror -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/soundkit/include" \
     "$ROOT/components/streamdb/src/flow.c" "$ROOT/src/lib/device.c" "$ROOT/src/lib/song_id.c" "$ROOT/src/rec/rec_files.c" "$ROOT/components/audiofiles/src/media_read.c" "$ROOT/src/play/media_scape.c" "$ROOT/components/soundkit/src/scape.c" "$ROOT/components/soundkit/src/surf.c" "$ROOT/components/soundkit/src/rain.c" "$ROOT/components/soundkit/src/brook.c" "$ROOT/components/soundkit/src/synth.c" "$ROOT/components/soundkit/src/scape_cover.c" "$ROOT/components/audiofiles/src/flac_file.c" "$ROOT/components/audiofiles/src/bigfile.c" "$ROOT/components/audiofiles/src/mp3_file.c" "$ROOT/components/audiofiles/src/wav_file.c" "$ROOT/components/audiofiles/src/pcm_conv.c" "$ROOT/components/audiofiles/src/chan_mix.c" \
     "$HERE/test_paths.c" -o "$OUT/test_paths" -lm
  rm -rf "$OUT/paths"; mkdir -p "$OUT/paths" && "$OUT/test_paths" "$OUT/paths" > "$OUT/paths.log" || { tail -3 "$OUT/paths.log"; exit 1; }
  tail -1 "$OUT/paths.log"
done
rm -rf "$OUT/paths"; mkdir -p "$OUT/paths" && "$OUT/test_paths" "$OUT/paths" 50000
rm -rf "$OUT/paths"

echo "== the file of prints: replaced songs, power cuts, damage; and how busy a card is"
cc -std=c11 -D_DEFAULT_SOURCE -D_DARWIN_C_SOURCE -O1 -g -fsanitize=address,undefined -Wall -Wextra -Werror -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/soundkit/include" \
   "$ROOT/src/lib/prints.c" "$ROOT/components/audioprints/src/print.c" "$ROOT/components/audiofiles/src/bigfile.c" "$ROOT/src/lib/disk_use.c" "$HERE/test_prints.c" -o "$OUT/test_prints" -lm
rm -rf "$OUT/prints"; mkdir -p "$OUT/prints" && "$OUT/test_prints" "$OUT/prints"
cc -std=c11 -D_DEFAULT_SOURCE -D_DARWIN_C_SOURCE -O1 -Wall -Wextra -Werror -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/soundkit/include" \
   "$ROOT/src/lib/prints.c" "$ROOT/components/audioprints/src/print.c" "$ROOT/components/audiofiles/src/bigfile.c" "$ROOT/src/lib/disk_use.c" "$HERE/test_prints.c" -o "$OUT/many_prints" -lm
rm -rf "$OUT/prints"; mkdir -p "$OUT/prints" && "$OUT/many_prints" "$OUT/prints" 50000
rm -rf "$OUT/prints"
cc -std=gnu11 -O1 -g -fsanitize=address,undefined -Wall -Wextra -Werror -I"$HERE/fake" -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/soundkit/include" \
   "$ROOT/src/lib/prints.c" "$ROOT/components/audioprints/src/print.c" "$ROOT/components/audioprints/src/rough.c" "$ROOT/src/lib/roughs.c" "$ROOT/components/audiofiles/src/bigfile.c" "$HERE/test_roughs.c" -o "$OUT/test_roughs" -lm
rm -rf "$OUT/roughs"; mkdir -p "$OUT/roughs" && "$OUT/test_roughs" "$OUT/roughs"
rm -rf "$OUT/roughs"

echo "== copies: found by their sound, one song from then on, and still on every album"
cc -std=gnu11 -O1 -g -fsanitize=address,undefined -Wall -Wextra -Werror -DTAPEDECK_BOARD_WS43C "-DTD_ROOT=\"$OUT/copies\"" -I"$HERE/fake" -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/soundkit/include" \
   "$ROOT/src/lib/library.c" "$ROOT/components/streamdb/src/flow.c" "$ROOT/src/lib/device.c" "$ROOT/src/lib/song_id.c" "$ROOT/src/rec/rec_files.c" "$ROOT/components/audiofiles/src/media_read.c" "$ROOT/src/play/media_scape.c" "$ROOT/components/soundkit/src/scape.c" "$ROOT/components/soundkit/src/surf.c" "$ROOT/components/soundkit/src/rain.c" "$ROOT/components/soundkit/src/brook.c" "$ROOT/components/soundkit/src/synth.c" "$ROOT/components/soundkit/src/scape_cover.c" "$ROOT/components/audiofiles/src/flac_file.c" "$ROOT/components/audiofiles/src/bigfile.c" "$ROOT/components/audiofiles/src/mp3_file.c" "$ROOT/components/audiofiles/src/wav_file.c" "$ROOT/components/audiofiles/src/pcm_conv.c" "$ROOT/components/audiofiles/src/chan_mix.c" "$ROOT/src/work/printer.c" "$ROOT/src/lib/prints.c" "$ROOT/components/audioprints/src/print.c" "$ROOT/components/audioprints/src/tones.c" \
   "$HERE/test_printer.c" -o "$OUT/test_printer" -lm
"$OUT/test_printer"
rm -rf "$OUT/copies"

echo "== listening to the room: found, followed, written down"
for x in address,undefined thread; do
  cc -std=gnu11 -O1 -g -fsanitize=$x -Wall -Wextra -Werror -DTAPEDECK_BOARD_WS43C -DEAR_KEEPS_AWAKE -I"$HERE/fake" -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/soundkit/include" \
     "$ROOT/src/audio/ear.c" "$ROOT/src/app/disk.c" "$ROOT/src/lib/prints.c" "$ROOT/components/audioprints/src/print.c" "$ROOT/components/audioprints/src/rough.c" "$ROOT/src/lib/roughs.c" "$ROOT/components/audiofiles/src/bigfile.c" "$ROOT/components/audioprints/src/tones.c" \
     "$HERE/test_ear.c" -o "$OUT/test_ear" -lm
  rm -rf "$OUT/ear"; mkdir -p "$OUT/ear" && "$OUT/test_ear" "$OUT/ear"
done
rm -rf "$OUT/ear"

echo "== one song, several files: IDs, play counts, origins, history of several devices"
cc -std=c11 -D_DEFAULT_SOURCE -D_DARWIN_C_SOURCE -O1 -g -fsanitize=address,undefined -Wall -Wextra -Werror -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/soundkit/include" \
   "$ROOT/src/lib/library.c" "$ROOT/src/lib/device.c" "$ROOT/src/lib/song_id.c" "$ROOT/src/lib/history.c" "$ROOT/src/lib/plays.c" "$ROOT/components/streamdb/src/flow.c" "$ROOT/src/rec/rec_files.c" "$ROOT/components/audiofiles/src/media_read.c" "$ROOT/src/play/media_scape.c" "$ROOT/components/soundkit/src/scape.c" "$ROOT/components/soundkit/src/surf.c" "$ROOT/components/soundkit/src/rain.c" "$ROOT/components/soundkit/src/brook.c" "$ROOT/components/soundkit/src/synth.c" "$ROOT/components/soundkit/src/scape_cover.c" "$ROOT/components/audiofiles/src/flac_file.c" "$ROOT/components/audiofiles/src/bigfile.c" "$ROOT/components/audiofiles/src/mp3_file.c" "$ROOT/components/audiofiles/src/wav_file.c" "$ROOT/components/audiofiles/src/pcm_conv.c" "$ROOT/components/audiofiles/src/chan_mix.c" \
   "$HERE/test_twins.c" -o "$OUT/test_twins" -lm
rm -rf "$OUT/twins"; mkdir -p "$OUT/twins" && TZ=UTC "$OUT/test_twins" "$OUT/twins"
rm -rf "$OUT/twins"

echo "== searching the library"
cc -std=c11 -D_DEFAULT_SOURCE -D_DARWIN_C_SOURCE -O1 -g -fsanitize=address,undefined -Wall -Wextra -Werror -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/soundkit/include" \
   "$ROOT/src/lib/library.c" "$ROOT/components/streamdb/src/flow.c" "$ROOT/src/lib/device.c" "$ROOT/src/lib/song_id.c" "$ROOT/src/lib/search.c" "$ROOT/src/rec/rec_files.c" "$ROOT/components/audiofiles/src/media_read.c" "$ROOT/src/play/media_scape.c" "$ROOT/components/soundkit/src/scape.c" "$ROOT/components/soundkit/src/surf.c" "$ROOT/components/soundkit/src/rain.c" "$ROOT/components/soundkit/src/brook.c" "$ROOT/components/soundkit/src/synth.c" "$ROOT/components/soundkit/src/scape_cover.c" "$ROOT/components/audiofiles/src/flac_file.c" "$ROOT/components/audiofiles/src/bigfile.c" "$ROOT/components/audiofiles/src/mp3_file.c" "$ROOT/components/audiofiles/src/wav_file.c" "$ROOT/components/audiofiles/src/pcm_conv.c" "$ROOT/components/audiofiles/src/chan_mix.c" \
   "$HERE/test_search.c" -o "$OUT/test_search" -lm
rm -rf "$OUT/search"; mkdir -p "$OUT/search" && "$OUT/test_search" "$OUT/search"
rm -rf "$OUT/search"

echo "== a music server's songs among those of the card"
cc -std=c11 -D_DEFAULT_SOURCE -D_DARWIN_C_SOURCE -O1 -g -fsanitize=address,undefined -Wall -Wextra -Werror -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/soundkit/include" \
   "$ROOT/src/lib/library.c" "$ROOT/components/streamdb/src/flow.c" "$ROOT/src/lib/device.c" "$ROOT/src/lib/song_id.c" "$ROOT/src/lib/playlist.c" "$ROOT/src/rec/rec_files.c" "$ROOT/components/audiofiles/src/media_read.c" "$ROOT/src/play/media_scape.c" "$ROOT/components/soundkit/src/scape.c" "$ROOT/components/soundkit/src/surf.c" "$ROOT/components/soundkit/src/rain.c" "$ROOT/components/soundkit/src/brook.c" "$ROOT/components/soundkit/src/synth.c" "$ROOT/components/soundkit/src/scape_cover.c" "$ROOT/components/audiofiles/src/flac_file.c" "$ROOT/components/audiofiles/src/bigfile.c" "$ROOT/components/audiofiles/src/mp3_file.c" "$ROOT/components/audiofiles/src/wav_file.c" "$ROOT/components/audiofiles/src/pcm_conv.c" "$ROOT/components/audiofiles/src/chan_mix.c" \
   "$HERE/test_served.c" -o "$OUT/test_served" -lm
"$OUT/test_served" "$OUT"

echo "== what plays next, read while it changes"
for s in thread address,undefined; do
  cc -std=c11 -D_DEFAULT_SOURCE -O1 -g -fsanitize=$s -Wall -Wextra -Werror -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/soundkit/include" "$ROOT/src/play/play_queue.c" "$HERE/test_queue.c" -o "$OUT/test_queue"
  "$OUT/test_queue"
done

echo "== listening history: clock set late, power cuts, 80 years of entries"
cc -std=c11 -D_DEFAULT_SOURCE -D_DARWIN_C_SOURCE -O1 -g -fsanitize=address,undefined -Wall -Wextra -Werror -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/soundkit/include" \
   "$ROOT/src/lib/history.c" "$ROOT/src/lib/device.c" "$ROOT/src/lib/song_id.c" "$HERE/test_history.c" -o "$OUT/test_history"
rm -rf "$OUT/hist"; mkdir -p "$OUT/hist/History" && echo kitchen-3f2a > "$OUT/hist/device.txt"
TZ=UTC "$OUT/test_history" "$OUT"

echo "== the table of plays, against the whole history: torn lines, damaged tables, power cuts, ten years"
cc -std=c11 -D_DEFAULT_SOURCE -D_DARWIN_C_SOURCE -O1 -g -fsanitize=address,undefined -Wall -Wextra -Werror -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/soundkit/include" \
   "$ROOT/src/lib/plays.c" "$ROOT/components/streamdb/src/flow.c" "$ROOT/src/lib/history.c" "$ROOT/src/lib/device.c" "$ROOT/src/lib/song_id.c" "$HERE/test_plays.c" -o "$OUT/test_plays"
rm -rf "$OUT/plays"; mkdir -p "$OUT/plays/History" && echo kitchen-3f2a > "$OUT/plays/device.txt"
TZ=UTC "$OUT/test_plays" "$OUT"

echo "== a group's devices: its encryption against RFC 8439, and meetings that break off or are tampered with"
SHARE="-std=c11 -D_DEFAULT_SOURCE -D_DARWIN_C_SOURCE -O1 -g -fsanitize=address,undefined -Wall -Wextra -Werror -I$ROOT/src"
# shellcheck disable=SC2086
cc $SHARE "$HERE/test_seal.c" "$ROOT/src/net/seal.c" -o "$OUT/test_seal"
"$OUT/test_seal"
# shellcheck disable=SC2086
sed -e '/give_extra(s, f, n)/d' -e '/"time"/d' -e '/"knows"/d' "$ROOT/src/net/share.c" > "$OUT/old_share.c"          # one from before covers and lyrics
# shellcheck disable=SC2086
cc $SHARE -Wno-unused-function -Dshare_answer=old_answer -Dshare_ask=old_ask -Dshare_tag=old_tag -Dshare_code_read=old_read -Dshare_code_new=old_new -Dshare_wifi=old_wifi -Dshare_have=old_have -c "$OUT/old_share.c" -o "$OUT/old_share.o"
# shellcheck disable=SC2086
cc $SHARE "$HERE/test_share.c" "$ROOT/src/net/share.c" "$ROOT/src/net/seal.c" "$ROOT/src/net/knows.c" "$OUT/old_share.o" -lpthread -o "$OUT/test_share"
rm -rf "$OUT/share"; mkdir -p "$OUT/share"; "$OUT/test_share" "$OUT/share"

echo "== the tapes of three devices: changed on two at once, deleted, damaged, broken off, and in any order"
cc -std=c11 -D_DEFAULT_SOURCE -D_DARWIN_C_SOURCE -O1 -g -fsanitize=address,undefined -Wall -Wextra -Werror -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/soundkit/include" -Dtime=test_time \
   "$HERE/test_tapes.c" "$ROOT/src/lib/tapes.c" "$ROOT/src/lib/playlist.c" "$ROOT/src/lib/device.c" "$ROOT/src/lib/song_id.c" "$ROOT/src/rec/rec_files.c" -lpthread -o "$OUT/test_tapes"
rm -rf "$OUT/tapes"; mkdir -p "$OUT/tapes"; "$OUT/test_tapes" "$OUT/tapes"

echo "== tables: columns, changes, lists by number, search, joins; damage and power cuts; 1,000 and 50,000 songs"
sh "$ROOT/components/streamdb/test/run.sh" "$OUT/streamdb"

echo "== lyrics in the tags of MP3, M4A and Opus files, then 6,000 damaged ones"
mkdir -p "$OUT/lyrics" && python3 -I "$HERE/make_lyrics.py" "$OUT/ref.m4a" "$OUT/lyrics"
cc -std=c11 -D_DEFAULT_SOURCE -D_DARWIN_C_SOURCE -O1 -g -fsanitize=address,undefined -Wall -Wextra -Werror -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/soundkit/include" \
   "$ROOT/src/lib/lyrics.c" "$ROOT/components/audiofiles/src/media_read.c" "$ROOT/src/play/media_scape.c" "$ROOT/components/soundkit/src/scape.c" "$ROOT/components/soundkit/src/surf.c" "$ROOT/components/soundkit/src/rain.c" "$ROOT/components/soundkit/src/brook.c" "$ROOT/components/soundkit/src/synth.c" "$ROOT/components/soundkit/src/scape_cover.c" "$ROOT/components/audiofiles/src/flac_file.c" "$ROOT/components/audiofiles/src/bigfile.c" "$ROOT/components/audiofiles/src/mp3_file.c" "$ROOT/components/audiofiles/src/wav_file.c" "$ROOT/components/audiofiles/src/pcm_conv.c" "$ROOT/components/audiofiles/src/chan_mix.c" "$HERE/test_lyrics.c" -o "$OUT/test_lyrics" -lm
"$OUT/test_lyrics" "$OUT/lyrics"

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
  cc -std=c11 -D_DEFAULT_SOURCE -g -fsanitize=address,undefined -Wall -Wextra -Werror -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/soundkit/include" \
     "$ROOT/components/audiofiles/src/media_read.c" "$ROOT/src/play/media_scape.c" "$ROOT/components/soundkit/src/scape.c" "$ROOT/components/soundkit/src/surf.c" "$ROOT/components/soundkit/src/rain.c" "$ROOT/components/soundkit/src/brook.c" "$ROOT/components/soundkit/src/synth.c" "$ROOT/components/soundkit/src/scape_cover.c" "$ROOT/components/audiofiles/src/flac_file.c" "$ROOT/components/audiofiles/src/bigfile.c" "$ROOT/components/audiofiles/src/mp3_file.c" "$ROOT/components/audiofiles/src/wav_file.c" "$ROOT/components/audiofiles/src/pcm_conv.c" "$ROOT/components/audiofiles/src/chan_mix.c" "$HERE/test_mp3.c" -o "$OUT/test_mp3" -lm
  "$OUT/test_mp3" "$M"
  python3 -I -c 'import sys
a, b = (open(p, "rb").read() for p in sys.argv[1:])
assert a.endswith(b) and len(b) > 0.99 * len(a), "frames differ from the file"
print("MP3 frames identical to the file:", len(b), "bytes")' "$OUT/cbr.mp3" "$M/cbr_frames.mp3"

  echo "== a library of 20,000 MP3s"
  python3 -I "$HERE/make_big.py" "$OUT/cbr.mp3" "$OUT/big"
  cc -std=c11 -D_DEFAULT_SOURCE -D_DARWIN_C_SOURCE -O2 -Wall -Wextra -Werror -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/soundkit/include" "$ROOT/src/lib/library.c" "$ROOT/components/streamdb/src/flow.c" "$ROOT/src/lib/device.c" "$ROOT/src/lib/song_id.c" \
     "$ROOT/components/audiofiles/src/media_read.c" "$ROOT/src/play/media_scape.c" "$ROOT/components/soundkit/src/scape.c" "$ROOT/components/soundkit/src/surf.c" "$ROOT/components/soundkit/src/rain.c" "$ROOT/components/soundkit/src/brook.c" "$ROOT/components/soundkit/src/synth.c" "$ROOT/components/soundkit/src/scape_cover.c" "$ROOT/components/audiofiles/src/flac_file.c" "$ROOT/components/audiofiles/src/bigfile.c" "$ROOT/components/audiofiles/src/mp3_file.c" "$ROOT/components/audiofiles/src/wav_file.c" "$ROOT/components/audiofiles/src/pcm_conv.c" "$ROOT/components/audiofiles/src/chan_mix.c" "$HERE/test_big.c" -o "$OUT/test_big" -lm
  "$OUT/test_big" "$OUT/big"
  rm -rf "$OUT/big"
else
  echo "== SKIPPED: MP3 and large-library tests (install lame to run them)"
fi

echo "== resampler, effects, noise reduction: the sound parts' own tests"
sh "$ROOT/components/soundkit/test/run.sh" "$OUT/soundkit"

echo "== build and run cover-art (BIP) XML test"
cc -std=c11 -D_DEFAULT_SOURCE -Wall -Wextra -Werror -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/soundkit/include" \
   "$ROOT/src/bt/bip_xml.c" "$HERE/test_bip.c" -o "$OUT/test_bip"
"$OUT/test_bip" "$OUT/cover.jpg"

echo "== microphones to .opus: the real recorder on fake hardware"
cc -std=gnu11 -g -fsanitize=address,undefined -Wall -Wextra -Werror -DTAPEDECK_BOARD_WS43C -DSPACE_LOOK_S=4 -DRADIO_SONG_MS=2000 "-DTD_ROOT=\"$OUT/card\"" \
   -I"$HERE/fake" -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/soundkit/include" "$ROOT/src/rec/recorder.c" "$ROOT/src/audio/mic.c" "$ROOT/components/soundkit/src/denoise.c" "$ROOT/src/rec/rec_files.c" \
   "$ROOT/components/audiofiles/src/m4a_writer.c" "$ROOT/components/audiofiles/src/mp3_writer.c" "$ROOT/components/audiofiles/src/media_read.c" "$ROOT/src/play/media_scape.c" "$ROOT/components/soundkit/src/scape.c" "$ROOT/components/soundkit/src/surf.c" "$ROOT/components/soundkit/src/rain.c" "$ROOT/components/soundkit/src/brook.c" "$ROOT/components/soundkit/src/synth.c" "$ROOT/components/soundkit/src/scape_cover.c" "$ROOT/components/audiofiles/src/mp3_file.c" "$ROOT/components/audiofiles/src/chan_mix.c" "$ROOT/components/audiofiles/src/wav_file.c" "$ROOT/components/audiofiles/src/flac_file.c" "$ROOT/components/audiofiles/src/pcm_conv.c" "$ROOT/components/audiofiles/src/ogg_opus_writer.c" "$ROOT/components/audiofiles/src/bigfile.c" "$ROOT/components/soundkit/src/resample.c" "$ROOT/src/bt/bip_xml.c" \
   "$HERE/test_mic.c" -o "$OUT/test_mic" -lm
mkdir -p "$OUT/card"
"$OUT/test_mic" > "$OUT/mic.txt"
while read -r f; do python3 -I "$HERE/oggdump.py" check "$f"; done < "$OUT/mic.txt"
# every microphone block is in the file once, in order; only the pause (40 blocks) is missing
python3 -I "$HERE/oggdump.py" pkts "$(head -1 "$OUT/mic.txt")" "$OUT/mic.pkts"
grep -aq "TAPEDECK_SOURCE=Zoom H4n" "$(head -1 "$OUT/mic.txt")" && grep -aq "Recorded by Tape Deck from Zoom H4n · Opus" "$(head -1 "$OUT/mic.txt")" && echo "it says which microphone"
python3 -I - "$OUT/mic.pkts" <<'PYEOF'
import re, sys
d = open(sys.argv[1], "rb").read()
n = [int.from_bytes(m[1:3], "little", signed=True) for m in re.findall(rb"(?s)\xfc.{4}", d)][:-1]
gaps = [b - a for a, b in zip(n, n[1:]) if b - a != 1]
assert 195 <= len(n) <= 205 and len(gaps) == 1 and 38 <= gaps[0] <= 44, (len(n), gaps)
print(f"{len(n)} blocks in order, one gap of {gaps[0]} at the pause")
PYEOF

echo "== a card that can't hold longer files: on to the next one without a gap"
cc -std=gnu11 -g -fsanitize=address,undefined -Wall -Wextra -DTAPEDECK_BOARD_WS43C -DSPACE_LOOK_S=4 -DRADIO_SONG_MS=2000 "-DTD_ROOT=\"$OUT/card2\"" \
   -DBIGFILE_MAX=4199000 -I"$HERE/fake" -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/soundkit/include" "$ROOT/src/rec/recorder.c" "$ROOT/src/audio/mic.c" "$ROOT/components/soundkit/src/denoise.c" \
   "$ROOT/src/rec/rec_files.c" "$ROOT/components/audiofiles/src/m4a_writer.c" "$ROOT/components/audiofiles/src/mp3_writer.c" "$ROOT/components/audiofiles/src/media_read.c" "$ROOT/src/play/media_scape.c" "$ROOT/components/soundkit/src/scape.c" "$ROOT/components/soundkit/src/surf.c" "$ROOT/components/soundkit/src/rain.c" "$ROOT/components/soundkit/src/brook.c" "$ROOT/components/soundkit/src/synth.c" "$ROOT/components/soundkit/src/scape_cover.c" "$ROOT/components/audiofiles/src/mp3_file.c" "$ROOT/components/audiofiles/src/chan_mix.c" "$ROOT/components/audiofiles/src/wav_file.c" "$ROOT/components/audiofiles/src/flac_file.c" "$ROOT/components/audiofiles/src/pcm_conv.c" "$ROOT/components/audiofiles/src/ogg_opus_writer.c" "$ROOT/components/audiofiles/src/bigfile.c" \
   "$ROOT/components/soundkit/src/resample.c" "$ROOT/src/bt/bip_xml.c" "$HERE/test_mic.c" -o "$OUT/test_mic2" -lm
mkdir -p "$OUT/card2"
"$OUT/test_mic2" > "$OUT/mic2.txt"
i=0; while read -r f; do python3 -I "$HERE/oggdump.py" pkts "$f" "$OUT/small$i.pkts"; i=$((i + 1)); done < "$OUT/mic2.txt"
python3 -I - "$OUT" "$i" <<'PYEOF'
import re, sys
n = []
for i in range(int(sys.argv[2])):
    d = open(f"{sys.argv[1]}/small{i}.pkts", "rb").read()
    k = [int.from_bytes(m[1:3], "little", signed=True) for m in re.findall(rb"(?s)\xfc.{4}", d)]
    while k[-1] == 0: k.pop()                    # the silent frame that flushes the encoder
    n += k
assert len(n) >= 395 and n == list(range(n[0], n[0] + len(n))), n
print(f"{len(n)} blocks across {sys.argv[2]} files, none lost or repeated")
PYEOF

echo "== USB microphones: Audio Class 1.0 and 2.0 on a pretend USB host"
cc -std=gnu11 -g -fsanitize=address,undefined -Wall -Wextra -Werror -DTAPEDECK_BOARD_WS43C -I"$HERE/fake" -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/soundkit/include" \
   "$ROOT/src/audio/usb_audio.c" "$ROOT/src/audio/usb_client.c" "$ROOT/src/audio/usb_pcm.c" "$ROOT/src/audio/usb_mic.c" "$ROOT/src/dsp/in_strip.c" "$ROOT/components/soundkit/src/resample.c" \
   "$HERE/test_usb_mic.c" -o "$OUT/test_usb_mic" -lm
"$OUT/test_usb_mic"

echo "== USB speakers: stereo to 7.1, with and without a clock of their own"
cc -std=gnu11 -g -fsanitize=address,undefined -Wall -Wextra -Werror -DTAPEDECK_BOARD_WS43C -I"$HERE/fake" -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/soundkit/include" \
   "$ROOT/src/audio/usb_audio.c" "$ROOT/src/audio/usb_client.c" "$ROOT/src/audio/usb_spk.c" "$ROOT/components/audiofiles/src/chan_mix.c" \
   "$HERE/test_usb_spk.c" -o "$OUT/test_usb_spk" -lm
"$OUT/test_usb_spk"

echo "== a volume for each speaker"
cc -std=gnu11 -g -fsanitize=address,undefined -Wall -Wextra -Werror -I"$HERE/fake" -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/soundkit/include" "$ROOT/src/app/volume.c" "$HERE/test_volume.c" -o "$OUT/test_volume"
"$OUT/test_volume"

echo "== the stripes of a label, in the colours of the cover"
cc -std=c11 -D_DEFAULT_SOURCE -g -fsanitize=address,undefined -Wall -Wextra -Werror -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/soundkit/include" "$ROOT/src/lib/stripes.c" "$HERE/test_stripes.c" -o "$OUT/test_stripes" -lm
"$OUT/test_stripes"

echo "== when it may sleep, and the power log"
cc -std=c11 -D_DEFAULT_SOURCE -DPL_HOST -g -fsanitize=address,undefined -Wall -Wextra -Werror -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/soundkit/include" "$ROOT/src/app/awake.c" "$ROOT/src/app/power_rule.c" "$ROOT/src/app/power_log.c" "$HERE/test_power.c" -o "$OUT/test_power"
"$OUT/test_power"

echo "== Wi-Fi: which network and when, who needs it, and the time zone"
cc -std=gnu11 -g -O1 -fsanitize=address,undefined -Wall -Wextra -Werror -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/soundkit/include" "$ROOT/src/net/net_brain.c" "$ROOT/src/net/net_hold.c" "$HERE/test_net.c" -o "$OUT/test_net"
"$OUT/test_net"

echo "== how a board is found on the network: what it answers, and damaged questions"
cc -std=gnu11 -g -O1 -fsanitize=address,undefined -Wall -Wextra -Werror -DMD_NO_NET -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/soundkit/include" "$ROOT/src/net/mdns_say.c" "$ROOT/src/net/mdns_ask.c" "$HERE/test_mdns.c" -o "$OUT/test_mdns"
"$OUT/test_mdns"

echo "== waking a board: only by its group, and never twice with the same words"
cc -std=c11 -g -O1 -fsanitize=address,undefined -Wall -Wextra -Werror -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/soundkit/include" "$ROOT/src/net/wake.c" "$ROOT/src/net/seal.c" "$HERE/test_wake.c" -o "$OUT/test_wake"
"$OUT/test_wake"

echo "== who of a group has what"
cc -std=c11 -g -O1 -fsanitize=address,undefined -Wall -Wextra -Werror -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/soundkit/include" "$ROOT/src/net/knows.c" "$HERE/test_knows.c" -o "$OUT/test_knows"
"$OUT/test_knows"

echo "== news for the group's others: when a device goes after them, and who holds on to them"
cc -std=c11 -g -O1 -fsanitize=address,undefined -Wall -Wextra -Werror -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/soundkit/include" "$ROOT/src/net/unsent.c" "$ROOT/src/net/reach.c" "$HERE/test_unsent.c" -o "$OUT/test_unsent"
"$OUT/test_unsent"

echo "== the clock: time zones and summer time"
cc -std=gnu11 -g -O1 -fsanitize=address,undefined -Wall -Wextra -Werror -DTAPEDECK_BOARD_WS43C -DCLOCK_TEST -Dtime=fake_time -Dsettimeofday=fake_settimeofday -include sys/time.h -include time.h -I"$HERE/fake" -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/soundkit/include" "$ROOT/src/app/clock.c" "$ROOT/src/app/zones.c" "$HERE/test_clock.c" -o "$OUT/test_clock"
"$OUT/test_clock"

echo "== radio: what stations and their directory send, whole and damaged, and MP3 files made of it"
cc -std=c11 -D_DEFAULT_SOURCE -D_DARWIN_C_SOURCE -O1 -g -fsanitize=address,undefined -Wall -Wextra -Werror -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/soundkit/include" \
   "$ROOT/src/radio/air.c" "$ROOT/src/radio/stations.c" "$ROOT/components/audiofiles/src/mp3_writer.c" "$ROOT/components/audiofiles/src/media_read.c" "$ROOT/src/play/media_scape.c" "$ROOT/components/soundkit/src/scape.c" "$ROOT/components/soundkit/src/surf.c" "$ROOT/components/soundkit/src/rain.c" "$ROOT/components/soundkit/src/brook.c" "$ROOT/components/soundkit/src/synth.c" "$ROOT/components/soundkit/src/scape_cover.c" "$ROOT/components/audiofiles/src/flac_file.c" "$ROOT/components/audiofiles/src/bigfile.c" "$ROOT/components/audiofiles/src/mp3_file.c" "$ROOT/components/audiofiles/src/wav_file.c" "$ROOT/components/audiofiles/src/pcm_conv.c" "$ROOT/components/audiofiles/src/chan_mix.c" \
   "$HERE/test_radio.c" -o "$OUT/test_radio" -lm
mkdir -p "$OUT/radio" && "$OUT/test_radio" "$OUT/radio"

echo "== servers that mean no good: endless answers, the way into the house"
cc -std=gnu11 -g -O1 -fsanitize=address,undefined -Wall -Wextra -Werror -Dselect=fake_select -Dgetpeername=fake_getpeername -I"$HERE/fake" -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/soundkit/include" "$ROOT/src/radio/fetch.c" "$ROOT/src/radio/air.c" "$ROOT/components/audiofiles/src/mp3_file.c" "$ROOT/components/audiofiles/src/bigfile.c" "$HERE/test_fetch.c" -o "$OUT/test_fetch"
"$OUT/test_fetch"

echo "== timed lyrics from the internet: which are this song's, damaged answers, and the file"
for s in thread address,undefined; do
  cc -std=gnu11 -g -O1 -fsanitize=$s -Wall -Wextra -Werror -DTAPEDECK_BOARD_WS43C -I"$HERE/fake" -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/soundkit/include" "$ROOT/src/radio/words.c" "$ROOT/src/lib/lyrics_find.c" "$ROOT/src/lib/lyrics.c" "$ROOT/src/radio/stations.c" "$ROOT/src/radio/air.c" "$ROOT/src/rec/rec_files.c" \
     "$ROOT/components/audiofiles/src/media_read.c" "$ROOT/src/play/media_scape.c" "$ROOT/components/soundkit/src/scape.c" "$ROOT/components/soundkit/src/surf.c" "$ROOT/components/soundkit/src/rain.c" "$ROOT/components/soundkit/src/brook.c" "$ROOT/components/soundkit/src/synth.c" "$ROOT/components/soundkit/src/scape_cover.c" "$ROOT/components/audiofiles/src/mp3_file.c" "$ROOT/components/audiofiles/src/bigfile.c" "$ROOT/components/audiofiles/src/flac_file.c" "$ROOT/components/audiofiles/src/wav_file.c" "$ROOT/components/audiofiles/src/pcm_conv.c" "$ROOT/components/audiofiles/src/chan_mix.c" "$HERE/test_words.c" -o "$OUT/test_words" -lm
  mkdir -p "$OUT/words" && "$OUT/test_words" "$OUT/words"
done

echo "== covers from the internet: which albums, damaged answers, busy servers, and the file"
for s in thread address,undefined; do
  cc -std=gnu11 -g -O1 -fsanitize=$s -Wall -Wextra -Werror -DBUSY_MS=100 -DTAPEDECK_BOARD_WS43C -I"$HERE/fake" -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/soundkit/include" "$ROOT/src/radio/art.c" "$ROOT/src/lib/art_find.c" "$ROOT/src/lib/lyrics_find.c" "$ROOT/src/lib/lyrics.c" "$ROOT/src/radio/stations.c" "$ROOT/src/radio/air.c" "$ROOT/src/rec/rec_files.c" \
     "$ROOT/components/audiofiles/src/media_read.c" "$ROOT/src/play/media_scape.c" "$ROOT/components/soundkit/src/scape.c" "$ROOT/components/soundkit/src/surf.c" "$ROOT/components/soundkit/src/rain.c" "$ROOT/components/soundkit/src/brook.c" "$ROOT/components/soundkit/src/synth.c" "$ROOT/components/soundkit/src/scape_cover.c" "$ROOT/components/audiofiles/src/mp3_file.c" "$ROOT/components/audiofiles/src/bigfile.c" "$ROOT/components/audiofiles/src/flac_file.c" "$ROOT/components/audiofiles/src/wav_file.c" "$ROOT/components/audiofiles/src/pcm_conv.c" "$ROOT/components/audiofiles/src/chan_mix.c" "$HERE/test_art.c" -o "$OUT/test_art" -lm
  mkdir -p "$OUT/art" && "$OUT/test_art" "$OUT/art"
done

echo "== the tuner: stations that break off, refuse and come back, and a dial turned 3,000 times"
for s in thread address,undefined; do
  cc -std=gnu11 -g -O1 -fsanitize=$s -Wall -Wextra -Werror -DTAPEDECK_BOARD_WS43C -I"$HERE/fake" -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/soundkit/include" "$ROOT/src/radio/radio.c" "$ROOT/src/radio/air.c" "$ROOT/src/radio/stations.c" "$ROOT/components/audiofiles/src/mp3_file.c" "$ROOT/components/audiofiles/src/bigfile.c" "$ROOT/src/net/net_hold.c" "$ROOT/src/app/awake.c" "$HERE/test_tuner.c" -o "$OUT/test_tuner"
  "$OUT/test_tuner"
done

echo "== a music server: what it says, finding one, and copying from one that refuses, breaks off and lies"
for s in address,undefined thread; do
  mkdir -p "$OUT/server_$s"
  cc -std=gnu11 -g -O1 -fsanitize=$s -Wall -Wextra -Werror -DTAPEDECK_BOARD_WS43C -DCALM_US=100000 -DAGAIN_MS=50 -DTD_ROOT="\"$OUT/server_$s\"" -I"$HERE/fake" -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/soundkit/include" \
     "$ROOT/src/server/server.c" "$ROOT/src/server/subsonic.c" "$ROOT/src/server/dlna.c" "$ROOT/src/net/mdns_ask.c" "$ROOT/src/net/net_hold.c" "$ROOT/src/radio/fetch.c" "$ROOT/src/radio/air.c" "$ROOT/src/lib/library.c" "$ROOT/components/streamdb/src/flow.c" "$ROOT/src/lib/device.c" "$ROOT/src/lib/song_id.c" "$ROOT/components/audiofiles/src/bigfile.c" "$ROOT/src/lib/playlist.c" \
     "$ROOT/src/rec/rec_files.c" "$ROOT/components/audiofiles/src/flac_file.c" "$ROOT/components/audiofiles/src/wav_file.c" "$ROOT/components/audiofiles/src/media_read.c" "$ROOT/src/play/media_scape.c" "$ROOT/components/soundkit/src/scape.c" "$ROOT/components/soundkit/src/surf.c" "$ROOT/components/soundkit/src/rain.c" "$ROOT/components/soundkit/src/brook.c" "$ROOT/components/soundkit/src/synth.c" "$ROOT/components/soundkit/src/scape_cover.c" "$ROOT/components/audiofiles/src/mp3_file.c" "$ROOT/components/audiofiles/src/pcm_conv.c" "$ROOT/components/audiofiles/src/chan_mix.c" "$HERE/test_server.c" -o "$OUT/test_server_$s" -lm
  "$OUT/test_server_$s"
done

echo "== another Tape Deck's songs: what it says, its songs in the library, one fetched to play; broken off, slow, wrong and gone"
for s in address,undefined thread; do
  cc -std=gnu11 -g -O1 -fsanitize=$s -Wall -Wextra -Werror -DTAPEDECK_BOARD_WS43C -DFRESH_MS=2000 -DTD_ROOT="\"deck\"" -I"$HERE/fake" -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/soundkit/include" \
     "$ROOT/src/server/own.c" "$ROOT/src/server/decks.c" "$ROOT/src/lib/prints.c" "$ROOT/components/audioprints/src/print.c" "$ROOT/src/server/subsonic.c" "$ROOT/src/net/net_hold.c" "$ROOT/src/radio/fetch.c" "$ROOT/src/radio/air.c" "$ROOT/src/lib/library.c" "$ROOT/components/streamdb/src/flow.c" "$ROOT/src/lib/device.c" "$ROOT/src/lib/song_id.c" "$ROOT/components/audiofiles/src/bigfile.c" "$ROOT/src/lib/playlist.c" "$ROOT/src/lib/cover.c" "$ROOT/src/lib/lyrics_find.c" "$ROOT/src/lib/lyrics.c" "$ROOT/src/radio/stations.c" \
     "$ROOT/src/rec/rec_files.c" "$ROOT/components/audiofiles/src/flac_file.c" "$ROOT/components/audiofiles/src/wav_file.c" "$ROOT/components/audiofiles/src/media_read.c" "$ROOT/src/play/media_scape.c" "$ROOT/components/soundkit/src/scape.c" "$ROOT/components/soundkit/src/surf.c" "$ROOT/components/soundkit/src/rain.c" "$ROOT/components/soundkit/src/brook.c" "$ROOT/components/soundkit/src/synth.c" "$ROOT/components/soundkit/src/scape_cover.c" "$ROOT/components/audiofiles/src/mp3_file.c" "$ROOT/components/audiofiles/src/pcm_conv.c" "$ROOT/components/audiofiles/src/chan_mix.c" "$HERE/test_decks.c" -o "$OUT/test_decks_$s" -lm
  rm -rf "$OUT/decks_$s"; mkdir -p "$OUT/decks_$s"
  "$OUT/test_decks_$s" "$OUT/decks_$s"
done

echo "== hearing the recording, on speakers with a clock of their own"
cc -std=gnu11 -g -O1 -fsanitize=address,undefined -Wall -Wextra -Werror -DTAPEDECK_BOARD_WS43C -I"$HERE/fake" -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/soundkit/include" \
   "$ROOT/src/audio/monitor.c" "$ROOT/components/soundkit/src/drift.c" "$ROOT/components/audiofiles/src/chan_mix.c" "$ROOT/components/audiofiles/src/pcm_conv.c" "$ROOT/components/soundkit/src/resample.c" \
   "$HERE/test_monitor.c" -o "$OUT/test_monitor" -lm
"$OUT/test_monitor"

echo "== who gets in over Bluetooth: phones and speakers, asked for and not"
for SAN in address,undefined thread; do
  cc -std=gnu11 -g -O1 -fsanitize=$SAN -Wall -Wextra -Werror -DTAPEDECK_BOARD_WS43C -I"$HERE/fake" -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/soundkit/include" -I"$ROOT/tools/bt_patch/files" \
     "$ROOT/src/bt/bt_sink.c" "$ROOT/src/bt/bt_source.c" "$ROOT/src/bt/bt_known.c" "$ROOT/src/bt/bip_xml.c" "$HERE/test_bt_link.c" -o "$OUT/test_bt_link_$SAN"
  "$OUT/test_bt_link_$SAN"
done

echo "== the microphone of a Bluetooth headset, on a pretend headset"
cc -std=gnu11 -g -fsanitize=address,undefined -Wall -Wextra -Werror -DTAPEDECK_BOARD_WS43C -I"$HERE/fake" -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/soundkit/include" \
   "$ROOT/src/bt/bt_mic.c" "$ROOT/src/audio/hfp_pcm.c" "$ROOT/src/audio/usb_pcm.c" "$ROOT/components/soundkit/src/resample.c" \
   "$HERE/test_bt_mic.c" -o "$OUT/test_bt_mic" -lm
"$OUT/test_bt_mic"

echo "== winding, both ways, in every kind of file, with the sound that comes out"
mkdir -p "$OUT/wind"
for SAN in address,undefined thread; do
cc -std=gnu11 -g -O1 -fsanitize=$SAN -Wall -Wextra -Werror -DTAPEDECK_BOARD_WS43C -I"$HERE/fake" -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/soundkit/include" \
   "$ROOT/src/play/player.c" "$ROOT/src/play/wind.c" "$ROOT/src/play/play_queue.c" "$ROOT/src/play/decoder.c" "$ROOT/components/audiofiles/src/media_read.c" "$ROOT/src/play/media_scape.c" "$ROOT/components/soundkit/src/scape.c" "$ROOT/components/soundkit/src/surf.c" "$ROOT/components/soundkit/src/rain.c" "$ROOT/components/soundkit/src/brook.c" "$ROOT/components/soundkit/src/synth.c" "$ROOT/components/soundkit/src/scape_cover.c" "$ROOT/components/audiofiles/src/mp3_file.c" \
   "$ROOT/components/audiofiles/src/bigfile.c" "$ROOT/src/rec/rec_files.c" "$ROOT/components/audiofiles/src/wav_file.c" "$ROOT/components/audiofiles/src/flac_file.c" "$ROOT/components/audiofiles/src/m4a_writer.c" "$ROOT/components/audiofiles/src/ogg_opus_writer.c" "$ROOT/components/soundkit/src/resample.c" \
   "$ROOT/components/audiofiles/src/pcm_conv.c" "$ROOT/components/audiofiles/src/chan_mix.c" "$ROOT/components/soundkit/src/effects.c" "$HERE/test_player.c" -o "$OUT/test_player_$SAN" -lm
"$OUT/test_player_$SAN" "$OUT/wind"
done

echo "== new firmware from GitHub: only a whole, newer one for this board is ever started"
for s in thread address,undefined; do
  cc -std=gnu11 -g -O1 -fsanitize=$s -Wall -Wextra -Werror -DTAPEDECK_BOARD_WS43C -DUP_HOST -DTD_VERSION='"2026-12-22 20:15 aaaaaaa"' -I"$HERE/fake" -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/soundkit/include" "$ROOT/src/app/update.c" "$HERE/test_update.c" -o "$OUT/test_update"
  "$OUT/test_update"
done

echo "== the controller: what each key does in each state, and when a server's song is kept"
for SAN in address,undefined thread; do
  cc -std=gnu11 -g -O1 -fsanitize=$SAN -Wall -Wextra -Werror -DTAPEDECK_BOARD_WS43C "-DTD_ROOT=\"$OUT/deck\"" -I"$HERE/fake" -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/soundkit/include" \
     "$ROOT/src/app/app_controller.c" "$ROOT/src/app/app_state.c" "$ROOT/src/app/awake.c" "$ROOT/src/rec/rec_files.c" "$ROOT/components/soundkit/src/scape.c" "$ROOT/components/soundkit/src/surf.c" "$ROOT/components/soundkit/src/rain.c" "$ROOT/components/soundkit/src/brook.c" "$ROOT/components/soundkit/src/synth.c" "$HERE/test_controller.c" "$HERE/stubs_controller.c" -o "$OUT/test_controller_$SAN" -lm
  "$OUT/test_controller_$SAN"
done

sh "$HERE/soak.sh"

echo "ALL HOST TESTS PASSED  (artifacts in $OUT)"
