#!/bin/sh
# The apps' Vorbis: tones in, the same out, as Xiph's own program has them: sh mac/vorbis_test/test.sh
# After a build of the Mac app. Needs oggenc and oggdec (brew install vorbis-tools) and is skipped without them. A file of your own: sh mac/vorbis_test/test.sh FILE
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../.." && pwd)
B=$HOME/Library/Caches/tapedeck-mac/build
[ -d "$B/chip" ] || { echo "Build the Mac app first: sh mac/build.sh -n" >&2; exit 1; }
command -v oggenc > /dev/null && command -v oggdec > /dev/null || { echo "Skipped: no oggenc and oggdec"; exit 0; }
OUT=$(mktemp -d)
CODEC=$(ls -d "$HOME/Library/Caches/Espressif/ComponentManager"/*/espressif__esp_audio_codec_*/include | head -1)
XIPH=$HOME/Library/Caches/Espressif/ComponentManager/tapedeck
I=; for d in "$ROOT"/components/*/include; do I="$I -I$d"; done
SAN="-g -O1 -fsanitize=address"
mkdir "$OUT/o"
(cd "$OUT/o" && clang $SAN -w -DHAVE_ALLOCA_H -I"$XIPH/vorbis-1.3.7/include" -I"$XIPH/vorbis-1.3.7/lib" -I"$XIPH/ogg-1.3.5/include" -c "$XIPH"/vorbis-1.3.7/lib/*.c "$XIPH/ogg-1.3.5/src/bitwise.c")
clang $SAN,undefined -std=gnu11 -Wall -Wextra -Wno-unused-parameter -DBIGFILE_PLAIN -I"$B/chip" -I"$ROOT/mac" -I"$ROOT/src" $I -isystem "$CODEC" -isystem "$CODEC/encoder" -isystem "$CODEC/decoder" \
  -isystem "$XIPH/opus-1.6.1/include" -isystem "$XIPH/vorbis-1.3.7/include" -isystem "$XIPH/ogg-1.3.5/include" \
  "$HERE/test.c" "$ROOT/mac/codecs.c" "$ROOT"/components/audiofiles/src/*.c "$ROOT"/components/wma/src/*.c "$OUT"/o/*.o "$B/opus.a" "$B/o/src/play/media_scape.o" "$B"/o/p/soundkit/src/*.o "$B"/o/p/soundscapes/src/*.o "$B"/o/p/webtext/src/*.o -framework AudioToolbox -o "$OUT/test"
one() { oggdec -Q -o "$OUT/xiph.wav" "$1"; "$OUT/test" "$1" "$OUT/xiph.wav"; }
if [ $# -gt 0 ]; then for f in "$@"; do one "$f"; done; exit; fi
for k in "44100 2 4" "48000 2 8" "44100 1 2" "22050 2 -1" "8000 1 3"; do
  set -- $k
  "$OUT/test" make "$OUT/in.wav" "$1" "$2"
  oggenc -Q -q "$3" -o "$OUT/t.ogg" "$OUT/in.wav"
  one "$OUT/t.ogg"
done
