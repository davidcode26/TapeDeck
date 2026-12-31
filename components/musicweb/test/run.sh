#!/bin/sh
# MusicWeb's own tests: sh test/run.sh [FOLDER for what it makes]
# It needs its two neighbours, WebText and AudioFiles: beside it, or where WEBTEXT and AUDIOFILES say.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
OUT=${1:-${TMPDIR:-/tmp}/musicweb-test}
WT=${WEBTEXT:-$HERE/../webtext}
AF=${AUDIOFILES:-$HERE/../audiofiles}
mkdir -p "$OUT/radio"
CC="${CC:-cc} -std=c11 -D_DEFAULT_SOURCE -D_DARWIN_C_SOURCE -Wall -Wextra -Werror -I$HERE/include -I$WT/include -I$AF/include"
OWN="$HERE/src/air.c $HERE/src/hls.c $HERE/src/stations.c $HERE/src/lyrics_find.c $HERE/src/art_find.c $WT/src/webtext.c $AF/src/mp3_file.c $AF/src/bigfile.c"

echo "== radio: what stations and their directory send, whole and damaged, and MP3 files made of it"
$CC -O1 -g -fsanitize=address,undefined $OWN "$AF/src/mp3_writer.c" "$AF/src/media_read.c" "$AF/src/asf_file.c" "$AF/src/flac_file.c" "$AF/src/wav_file.c" "$AF/src/pcm_conv.c" "$AF/src/chan_mix.c" \
    "$HERE/test/test_radio.c" -o "$OUT/test_radio" -lm
"$OUT/test_radio" "$OUT/radio"

echo "== lyrics and covers: what is asked, and which answers are taken"
$CC -O1 -g -fsanitize=address,undefined $OWN "$HERE/test/test_finders.c" -o "$OUT/test_finders"
"$OUT/test_finders"

echo "== station lists: a large answer, what it is divided into, and the file, whole and cut off"
mkdir -p "$OUT/lists"
$CC -O1 -g -fsanitize=address,undefined $OWN "$HERE/src/station_list.c" "$HERE/test/test_station_list.c" -o "$OUT/test_station_list"
"$OUT/test_station_list" "$OUT/lists"

echo "== stations cut in pieces: their playlists, and the sound out of the pieces, whole and damaged"
$CC -O1 -g -fsanitize=address,undefined $OWN "$HERE/test/test_hls.c" -o "$OUT/test_hls"
"$OUT/test_hls"

echo "== the example"
$CC $OWN "$HERE/examples/listen.c" -o "$OUT/listen"
[ "$(printf 'HTTP/1.0 302 Found\r\nLocation: http://other.example/a.mp3\r\n\r\n' | "$OUT/listen")" = "it is somewhere else: http://other.example/a.mp3" ]
! printf 'HTTP/1.0 404 Not Found\r\n\r\n' | "$OUT/listen" 2>/dev/null

echo "MUSICWEB OK"
