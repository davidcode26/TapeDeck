#!/bin/sh
# The apps' Opus: deep tones in, the same out, in their place: sh mac/opus_test/test.sh       (after a build of the Mac app)
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../.." && pwd)
OUT=$(mktemp -d)
B=
for d in "$HOME/Library/Caches/tapedeck-mac/build" "$HOME/Library/Caches/tapedeck-mac/build-store"; do [ -n "$B" ] || [ ! -f "$d/opus.a" ] || B=$d; done
[ -n "$B" ] || { echo "Build the Mac app first: sh mac/build.sh -n" >&2; exit 1; }
CODEC=$(ls -d "$HOME/Library/Caches/Espressif/ComponentManager"/*/espressif__esp_audio_codec_*/include | head -1)
OPUS=$(ls -d "$HOME/Library/Caches/Espressif/ComponentManager/tapedeck"/opus-*/include | tail -1)
clang -g -O1 -std=gnu11 -Wall -Wextra -Wno-unused-parameter -fsanitize=address,undefined -I"$B/chip" -I"$ROOT/mac" -isystem "$CODEC" -isystem "$CODEC/encoder" -isystem "$CODEC/decoder" -isystem "$OPUS" \
  "$HERE/test.c" "$ROOT/mac/codecs.c" "$B/opus.a" -framework AudioToolbox -o "$OUT/test"
"$OUT/test"
