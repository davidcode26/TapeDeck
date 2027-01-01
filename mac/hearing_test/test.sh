#!/bin/sh
# What songs sound like, with the model: sh mac/hearing_test/test.sh [-j] [-o FOLDER] [SONG ...]      (after a build of the Mac app with a model in it; without
# songs: those that the app brings along). Plays nothing
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../.." && pwd)
OUT=$(mktemp -d)
B=$HOME/Library/Caches/tapedeck-mac/build
[ -d "$B/Ear8.mlmodelc" ] || { echo "Build the Mac app with a model first: sh mac/build.sh -n" >&2; exit 1; }
CODEC=$(ls -d "$HOME/Library/Caches/Espressif/ComponentManager"/*/espressif__esp_audio_codec_*/include | head -1)
find "$B/o/p" -name '*.o' -not -path '*/audiofiles/*' -not -path '*/wma/*' > "$OUT/objects"
ls "$B/o/src/work/render.o" "$B/o/src/play/decoder.o" "$B/o/src/play/media_scape.o" "$B/o/mac/codecs.c.o" "$B/o/mac/vocals.m.o" "$B/o/mac/hearing.m.o" "$B/o/mac/chip.c.o" >> "$OUT/objects"
I=; for d in "$ROOT"/components/*/include; do I="$I -I$d"; done
clang -g -O1 -std=gnu11 -Wall -Wextra -Wno-unused-parameter -DTD_HEARING -DBIGFILE_PLAIN -I"$B/chip" -I"$ROOT/mac" -I"$ROOT/src" $I -isystem "$CODEC" \
  "$HERE/test.c" "$ROOT"/components/audiofiles/src/*.c "$ROOT"/components/wma/src/*.c -Wl,-dead_strip -Wl,-filelist,"$OUT/objects" "$B/opus.a" "$B/vorbis.a" -framework AudioToolbox -framework Accelerate -framework Foundation -framework CoreML -framework IOKit -framework SystemConfiguration -framework CoreFoundation -framework Security -framework Network -o "$OUT/test"
cp -cR "$B/Ear8.mlmodelc" "$ROOT/components/songparts/model/ear.bin" "$OUT/"             # its bundle is the folder it is in
if [ $# -gt 0 ]; then "$OUT/test" "$@"; else find "$HOME/Library/Caches/tapedeck-mac/songs/Library" -type f \( -name '*.flac' -o -name '*.wav' -o -name '*.m4a' -o -name '*.mp3' -o -name '*.opus' \) -print0 | head -c 4000 | xargs -0 "$OUT/test"; fi
