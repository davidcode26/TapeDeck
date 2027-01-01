#!/bin/sh
# A karaoke copy, made with Apple's isolation and Opus: sh mac/vocals_test/test.sh       (after a build of the Mac app). Plays nothing
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../.." && pwd)
OUT=$(mktemp -d)
B=
for d in "$HOME/Library/Caches/tapedeck-mac/build" "$HOME/Library/Caches/tapedeck-mac/build-store"; do [ -n "$B" ] || [ ! -f "$d/opus.a" ] || B=$d; done
[ -n "$B" ] || { echo "Build the Mac app first: sh mac/build.sh -n" >&2; exit 1; }
CODEC=$(ls -d "$HOME/Library/Caches/Espressif/ComponentManager"/*/espressif__esp_audio_codec_*/include | head -1)
say -o "$OUT/voice.wav" --data-format=LEI16@44100 "Once upon a time there was a small tape deck, and it could sing all day, and all night, and nobody ever turned it down. It knew the songs of the sea, and of the mountains, and one about a lamp. In winter it played for the snow, slowly. In summer the windows were open, and the whole street listened. One evening a cat sat down in front of it, and stayed until the tape was over. Then somebody pressed rewind, and all of it began again, a little louder than before."
find "$B/o/p/soundkit" "$B/o/p/soundscapes" "$B/o/p/audioprints" -name '*.o' > "$OUT/objects"
ls "$B/o/src/work/render.o" "$B/o/src/play/decoder.o" "$B/o/src/play/media_scape.o" "$B/o/mac/codecs.c.o" "$B/o/mac/vocals.m.o" "$B/o/mac/chip.c.o" >> "$OUT/objects"
clang -g -O1 -std=gnu11 -Wall -Wextra -Wno-unused-parameter -DTD_VOCALS -DBIGFILE_PLAIN -I"$B/chip" -I"$ROOT/mac" -I"$ROOT/src" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/wma/include" -I"$ROOT/components/soundkit/include" -I"$ROOT/components/soundscapes/include" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/songparts/include" \
  -isystem "$CODEC" -isystem "$CODEC/encoder" -isystem "$CODEC/decoder" \
  "$HERE/test.c" "$ROOT"/components/audiofiles/src/*.c "$ROOT"/components/wma/src/*.c -Wl,-dead_strip -Wl,-filelist,"$OUT/objects" "$B/opus.a" "$B/vorbis.a" -framework AudioToolbox -framework Accelerate -framework Foundation -o "$OUT/test"
"$OUT/test" "$OUT"
