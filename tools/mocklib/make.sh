#!/bin/sh
# A made-up library like a large real one, ready for a deck: sh tools/mocklib/make.sh FOLDER [SONGS] [SEED]
# FOLDER/sdcard is laid out like a deck's card: TapeDeck/Library gets the files (make_library.py), TapeDeck what a deck would have after reading and
# hearing them (mock_sounds.c), with the paths a deck has, so make_card.sh can put it on a card as it is.
# Needs Python 3 and a C compiler. 39,000 songs take about 180 MB on a disk (the files are tiny, but each takes a block) and a minute.
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../.." && pwd)
[ $# -ge 1 ] || { echo "sh tools/mocklib/make.sh FOLDER [SONGS] [SEED]" >&2; exit 2; }
OUT=$1
mkdir -p "$OUT"
[ ! -e "$OUT/Music" ] && [ ! -e "$OUT/sdcard" ] || { echo "$OUT has a library already: give an empty folder" >&2; exit 2; }
python3 -I "$HERE/make_library.py" "$OUT" "${2:-39000}" "${3:-1}"
mkdir -p "$OUT/sdcard/TapeDeck"
mv "$OUT/Music" "$OUT/sdcard/TapeDeck/Library"
mv "$OUT/mock.txt" "$OUT/sdcard/mock.txt"
I=; for d in "$ROOT"/components/*/include; do I="$I -I$d"; done
P=$ROOT/components
CC="${CC:-cc} -std=gnu11 -D_DEFAULT_SOURCE -D_DARWIN_C_SOURCE -O2 -Wall -Wextra -Wno-unused-parameter -I$ROOT/src -I$ROOT/test/host/fake $I -include $HERE/card_paths.h"
$CC -DCARD_PATHS_OPEN -c "$P/audiofiles/src/bigfile.c" -o "$OUT/bigfile.o"
$CC \
  "$ROOT/src/lib/library.c" "$ROOT/src/lib/path_names.c" "$ROOT/src/lib/device.c" "$ROOT/src/lib/playlist.c" "$ROOT/src/rec/rec_files.c" "$ROOT/src/play/media_scape.c" "$ROOT/src/lib/fits.c" "$ROOT/src/lib/sounds.c" \
  "$P/streamdb/src/flow.c" "$P/songid/src/song_id.c" "$P"/soundscapes/src/*.c "$P"/soundcategories/src/*.c "$P/songparts/src/record.c" \
  "$P/audiofiles/src/media_read.c" "$P/audiofiles/src/asf_file.c" "$P/audiofiles/src/flac_file.c" "$P/audiofiles/src/mp3_file.c" "$P/audiofiles/src/wav_file.c" "$P/audiofiles/src/pcm_conv.c" "$P/audiofiles/src/chan_mix.c" \
  "$HERE/mock_sounds.c" "$HERE/card_paths.c" "$OUT/bigfile.o" -lm -lpthread -o "$OUT/mock_sounds"
"$OUT/mock_sounds" "$OUT" 2> "$OUT/mock_sounds.log" || { tail -5 "$OUT/mock_sounds.log" >&2; exit 1; }
rm -f "$OUT/mock_sounds" "$OUT/bigfile.o"
