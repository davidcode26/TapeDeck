#!/bin/sh
# How long the search's questions take, with their memory and card use, over a made-up library: sh test/perf/run.sh [SONGS] [FOLDER]
# On a Mac or Linux, with Python 3 and a C compiler. The library is made once and kept in FOLDER (default: a folder for temporary files): about 180 MB
# for the 39,000 songs that are the default. The numbers are also left in FOLDER/perf.csv.
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../.." && pwd)
SONGS=${1:-39000}
OUT=${2:-${TMPDIR:-/tmp}/tapedeck-perf-$SONGS}
[ -f "$OUT/sdcard/TapeDeck/Tables/fits.grid" ] || { rm -rf "${OUT:?}/Music" "${OUT:?}/sdcard"; sh "$ROOT/tools/mocklib/make.sh" "$OUT" "$SONGS"; }
I=; for d in "$ROOT"/components/*/include; do I="$I -I$d"; done
P=$ROOT/components
B=$OUT/build; mkdir -p "$B"
CC="${CC:-cc} -std=gnu11 -D_DEFAULT_SOURCE -D_DARWIN_C_SOURCE -O2 -Wall -Wextra -Wno-unused-parameter -I$ROOT/src -I$ROOT/test/host/fake $I -include $ROOT/tools/mocklib/card_paths.h"
# the deck's code, with its memory and its reading and writing counted (perf_host.c)
COUNTED="-Dmalloc=perf_malloc -Dcalloc=perf_calloc -Drealloc=perf_realloc -Dstrdup=perf_strdup -Dfree=perf_free -Dfread=perf_fread -Dfwrite=perf_fwrite -Dbf_read=perf_bf_read -Dbf_write=perf_bf_write"
(cd "$B" && $CC $COUNTED -c "$HERE/perf.c" \
  "$ROOT/src/lib/library.c" "$ROOT/src/lib/path_names.c" "$ROOT/src/lib/device.c" "$ROOT/src/lib/playlist.c" "$ROOT/src/rec/rec_files.c" "$ROOT/src/play/media_scape.c" "$ROOT/src/lib/fits.c" "$ROOT/src/lib/sounds.c" \
  "$ROOT/src/lib/finder.c" "$ROOT/src/lib/kept.c" "$ROOT/src/lib/names.c" "$ROOT/src/lib/joint.c" "$ROOT/src/lib/credits.c" "$ROOT/src/lib/search.c" \
  "$P/streamdb/src/flow.c" "$P/songid/src/song_id.c" "$P"/soundscapes/src/*.c "$P"/soundcategories/src/*.c "$P/songparts/src/record.c" \
  "$P/audiofiles/src/media_read.c" "$P/audiofiles/src/asf_file.c" "$P/audiofiles/src/flac_file.c" "$P/audiofiles/src/mp3_file.c" "$P/audiofiles/src/wav_file.c" "$P/audiofiles/src/pcm_conv.c" "$P/audiofiles/src/chan_mix.c")
$CC -DCARD_PATHS_OPEN "$B"/*.o "$HERE/perf_host.c" "$P/audiofiles/src/bigfile.c" "$ROOT/tools/mocklib/card_paths.c" -lm -lpthread -o "$OUT/perf"
"$OUT/perf" "$OUT" "$OUT/perf.csv" 2> "$OUT/perf.log"
