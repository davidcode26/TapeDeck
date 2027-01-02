#!/bin/sh
# The deck's host tests (macOS: uses afconvert/afinfo). The components' own tests are run from here too.
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../.." && pwd)
OUT=${TMPDIR:-/tmp}/tapedeck-host-test
rm -rf "$OUT" && mkdir -p "$OUT"

echo "== WAV, FLAC, channels, and the M4A and Opus writers: the audio files' own tests"
sh "$ROOT/components/audiofiles/test/run.sh" "$OUT/audiofiles" keep
A=$OUT/audiofiles                       # its tone, cover and the files its writers made: tests below read them
cp "$A/cover.jpg" "$OUT/cover.jpg"      # test_mp3 looks for it here
for f in "$A"/*.m4a "$A"/*.opus; do [ ! -f "$f" ] || cp "$f" "$OUT/"; done      # and the library's test for these

echo "== build and run file-helper test"
cc -std=c11 -D_DEFAULT_SOURCE -Wall -Wextra -Werror -Dmkdir=card_mkdir -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/wma/include" -I"$ROOT/components/soundkit/include" -I"$ROOT/components/soundscapes/include" -I"$ROOT/components/webtext/include" -I"$ROOT/components/musicweb/include" -I"$ROOT/components/netkit/include" -I"$ROOT/components/songid/include" -I"$ROOT/components/songparts/include" -I"$ROOT/components/soundcategories/include" -I"$ROOT/components/minimdns/include" \
   "$ROOT/src/rec/rec_files.c" "$HERE/test_files.c" -o "$OUT/test_files"
"$OUT/test_files" "$OUT"

echo "== soundscapes"
cc -std=c11 -D_DEFAULT_SOURCE -O2 -Wall -Wextra -Werror -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/wma/include" -I"$ROOT/components/soundkit/include" -I"$ROOT/components/soundscapes/include" -I"$ROOT/components/webtext/include" -I"$ROOT/components/musicweb/include" -I"$ROOT/components/netkit/include" -I"$ROOT/components/songid/include" -I"$ROOT/components/songparts/include" -I"$ROOT/components/soundcategories/include" -I"$ROOT/components/minimdns/include" \
   "$ROOT/components/audiofiles/src/media_read.c" "$ROOT/components/audiofiles/src/asf_file.c" "$ROOT/src/play/media_scape.c" "$ROOT/components/soundscapes/src/scape.c" "$ROOT/components/soundscapes/src/surf.c" "$ROOT/components/soundscapes/src/rain.c" "$ROOT/components/soundscapes/src/brook.c" "$ROOT/components/soundscapes/src/synth.c" "$ROOT/components/soundscapes/src/scape_cover.c" "$ROOT/components/audiofiles/src/flac_file.c" "$ROOT/components/audiofiles/src/bigfile.c" "$ROOT/components/audiofiles/src/mp3_file.c" "$ROOT/components/audiofiles/src/wav_file.c" "$ROOT/components/audiofiles/src/pcm_conv.c" "$ROOT/components/audiofiles/src/chan_mix.c" "$HERE/test_scape.c" -o "$OUT/test_scape" -lm
"$OUT/test_scape" "$OUT"

echo "== build and run media reader test (reads back what the writers made, and Apple's file)"
cc -std=c11 -D_DEFAULT_SOURCE -Wall -Wextra -Werror -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/wma/include" -I"$ROOT/components/soundkit/include" -I"$ROOT/components/soundscapes/include" -I"$ROOT/components/webtext/include" -I"$ROOT/components/musicweb/include" -I"$ROOT/components/netkit/include" -I"$ROOT/components/songid/include" -I"$ROOT/components/songparts/include" -I"$ROOT/components/soundcategories/include" -I"$ROOT/components/minimdns/include" \
   "$ROOT/components/audiofiles/src/media_read.c" "$ROOT/components/audiofiles/src/asf_file.c" "$ROOT/src/play/media_scape.c" "$ROOT/components/soundscapes/src/scape.c" "$ROOT/components/soundscapes/src/surf.c" "$ROOT/components/soundscapes/src/rain.c" "$ROOT/components/soundscapes/src/brook.c" "$ROOT/components/soundscapes/src/synth.c" "$ROOT/components/soundscapes/src/scape_cover.c" "$ROOT/components/audiofiles/src/flac_file.c" "$ROOT/components/audiofiles/src/bigfile.c" "$ROOT/components/audiofiles/src/mp3_file.c" "$ROOT/components/audiofiles/src/wav_file.c" "$ROOT/components/audiofiles/src/pcm_conv.c" "$ROOT/components/audiofiles/src/chan_mix.c" "$HERE/test_media.c" -o "$OUT/test_media" -lm
"$OUT/test_media" "$A"

echo "== names and places in finished files, and the power failing at any point of that"
cc -std=c11 -D_DEFAULT_SOURCE -D_DARWIN_C_SOURCE -O1 -g -fsanitize=address,undefined -Wall -Wextra -Werror -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/wma/include" -I"$ROOT/components/soundkit/include" -I"$ROOT/components/soundscapes/include" -I"$ROOT/components/webtext/include" -I"$ROOT/components/musicweb/include" -I"$ROOT/components/netkit/include" -I"$ROOT/components/songid/include" -I"$ROOT/components/songparts/include" -I"$ROOT/components/soundcategories/include" -I"$ROOT/components/minimdns/include" \
   "$ROOT/components/audiofiles/src/media_read.c" "$ROOT/components/audiofiles/src/asf_file.c" "$ROOT/src/play/media_scape.c" "$ROOT/components/soundscapes/src/scape.c" "$ROOT/components/soundscapes/src/surf.c" "$ROOT/components/soundscapes/src/rain.c" "$ROOT/components/soundscapes/src/brook.c" "$ROOT/components/soundscapes/src/synth.c" "$ROOT/components/soundscapes/src/scape_cover.c" "$ROOT/components/audiofiles/src/flac_file.c" "$ROOT/components/audiofiles/src/bigfile.c" "$ROOT/components/audiofiles/src/mp3_file.c" "$ROOT/components/audiofiles/src/wav_file.c" "$ROOT/components/audiofiles/src/pcm_conv.c" "$ROOT/components/audiofiles/src/chan_mix.c" \
   "$ROOT/components/audiofiles/src/ogg_opus_writer.c" "$ROOT/components/audiofiles/src/m4a_writer.c" "$ROOT/components/audiofiles/src/mp3_writer.c" "$ROOT/src/rec/rec_files.c" "$ROOT/src/lib/labels.c" "$HERE/test_tags.c" -o "$OUT/test_tags" -lm
mkdir -p "$OUT/tags" && "$OUT/test_tags" "$OUT/tags" "$A/in.aus" "$A/cover.jpg" "$OUT/audiofiles/wav/big.wav"
rm -rf "$OUT/tags" "$OUT/audiofiles/wav/big.wav"

echo "== AudioPrints' own tests"
sh "$ROOT/components/audioprints/test/run.sh" "$OUT/audioprints"

echo "== track IDs: always the same ones, and right by Python's uuid too: SongID's own tests"
sh "$ROOT/components/songid/test/run.sh" "$OUT/songid"
echo "== the WMA decoder: known tones there and back, jumps, damage"
sh "$ROOT/components/wma/test/run.sh" "$OUT/wma"

echo "== SongParts' own tests"
sh "$ROOT/components/songparts/test/run.sh" "$OUT/songparts"

echo "== SoundCategories' own tests"
sh "$ROOT/components/soundcategories/test/run.sh" "$OUT/soundcategories"

echo "== build and run library test"
cc -std=c11 -D_DEFAULT_SOURCE -Wall -Wextra -Werror -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/wma/include" -I"$ROOT/components/soundkit/include" -I"$ROOT/components/soundscapes/include" -I"$ROOT/components/webtext/include" -I"$ROOT/components/musicweb/include" -I"$ROOT/components/netkit/include" -I"$ROOT/components/songid/include" -I"$ROOT/components/songparts/include" -I"$ROOT/components/soundcategories/include" -I"$ROOT/components/minimdns/include" \
   "$ROOT/src/lib/library.c" "$ROOT/src/lib/path_names.c" "$ROOT/components/streamdb/src/flow.c" "$ROOT/src/lib/device.c" "$ROOT/components/songid/src/song_id.c" "$ROOT/src/lib/playlist.c" "$ROOT/src/rec/rec_files.c" "$ROOT/components/audiofiles/src/media_read.c" "$ROOT/components/audiofiles/src/asf_file.c" "$ROOT/src/play/media_scape.c" "$ROOT/components/soundscapes/src/scape.c" "$ROOT/components/soundscapes/src/surf.c" "$ROOT/components/soundscapes/src/rain.c" "$ROOT/components/soundscapes/src/brook.c" "$ROOT/components/soundscapes/src/synth.c" "$ROOT/components/soundscapes/src/scape_cover.c" "$ROOT/components/audiofiles/src/flac_file.c" "$ROOT/components/audiofiles/src/bigfile.c" "$ROOT/components/audiofiles/src/mp3_file.c" "$ROOT/components/audiofiles/src/wav_file.c" "$ROOT/components/audiofiles/src/pcm_conv.c" "$ROOT/components/audiofiles/src/chan_mix.c" \
   "$HERE/test_library.c" -o "$OUT/test_library" -lm
"$OUT/test_library" "$OUT"

echo "== where songs are from: radio, server, Bluetooth, imported, live"
cc -std=c11 -D_DEFAULT_SOURCE -D_DARWIN_C_SOURCE -O1 -g -fsanitize=address,undefined -Wall -Wextra -Werror -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/wma/include" -I"$ROOT/components/soundkit/include" -I"$ROOT/components/soundscapes/include" -I"$ROOT/components/webtext/include" -I"$ROOT/components/musicweb/include" -I"$ROOT/components/netkit/include" -I"$ROOT/components/songid/include" -I"$ROOT/components/songparts/include" -I"$ROOT/components/soundcategories/include" -I"$ROOT/components/minimdns/include" \
   "$ROOT/src/lib/library.c" "$ROOT/src/lib/path_names.c" "$ROOT/components/streamdb/src/flow.c" "$ROOT/src/lib/device.c" "$ROOT/components/songid/src/song_id.c" "$ROOT/src/rec/rec_files.c" "$ROOT/components/audiofiles/src/media_read.c" "$ROOT/components/audiofiles/src/asf_file.c" "$ROOT/src/play/media_scape.c" "$ROOT/components/soundscapes/src/scape.c" "$ROOT/components/soundscapes/src/surf.c" "$ROOT/components/soundscapes/src/rain.c" "$ROOT/components/soundscapes/src/brook.c" "$ROOT/components/soundscapes/src/synth.c" "$ROOT/components/soundscapes/src/scape_cover.c" "$ROOT/components/audiofiles/src/flac_file.c" "$ROOT/components/audiofiles/src/bigfile.c" "$ROOT/components/audiofiles/src/mp3_file.c" "$ROOT/components/audiofiles/src/wav_file.c" "$ROOT/components/audiofiles/src/pcm_conv.c" "$ROOT/components/audiofiles/src/chan_mix.c" \
   "$HERE/test_source.c" -o "$OUT/test_source" -lm
rm -rf "$OUT/source"; mkdir -p "$OUT/source" && "$OUT/test_source" "$OUT/source"
rm -rf "$OUT/source"

echo "== songs without tags: named by their files and folders"
cc -std=c11 -D_DEFAULT_SOURCE -D_DARWIN_C_SOURCE -O1 -g -fsanitize=address,undefined -Wall -Wextra -Werror -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/wma/include" -I"$ROOT/components/soundkit/include" -I"$ROOT/components/soundscapes/include" -I"$ROOT/components/webtext/include" -I"$ROOT/components/musicweb/include" -I"$ROOT/components/netkit/include" -I"$ROOT/components/songid/include" -I"$ROOT/components/songparts/include" -I"$ROOT/components/soundcategories/include" -I"$ROOT/components/minimdns/include" \
   "$ROOT/src/lib/library.c" "$ROOT/src/lib/path_names.c" "$ROOT/components/streamdb/src/flow.c" "$ROOT/src/lib/device.c" "$ROOT/components/songid/src/song_id.c" "$ROOT/src/rec/rec_files.c" "$ROOT/components/audiofiles/src/media_read.c" "$ROOT/components/audiofiles/src/asf_file.c" "$ROOT/src/play/media_scape.c" "$ROOT/components/soundscapes/src/scape.c" "$ROOT/components/soundscapes/src/surf.c" "$ROOT/components/soundscapes/src/rain.c" "$ROOT/components/soundscapes/src/brook.c" "$ROOT/components/soundscapes/src/synth.c" "$ROOT/components/soundscapes/src/scape_cover.c" "$ROOT/components/audiofiles/src/flac_file.c" "$ROOT/components/audiofiles/src/bigfile.c" "$ROOT/components/audiofiles/src/mp3_file.c" "$ROOT/components/audiofiles/src/wav_file.c" "$ROOT/components/audiofiles/src/pcm_conv.c" "$ROOT/components/audiofiles/src/chan_mix.c" \
   "$HERE/test_path_names.c" -o "$OUT/test_path_names" -lm
rm -rf "$OUT/pathnames"; mkdir -p "$OUT/pathnames" && "$OUT/test_path_names" "$OUT/pathnames"
rm -rf "$OUT/pathnames"

echo "== where the songs are: only in the index, read while it changes, damaged; and 50,000 of them"
for x in thread address,undefined; do
  cc -std=gnu11 -O1 -g -fsanitize=$x -Wall -Wextra -Werror -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/wma/include" -I"$ROOT/components/soundkit/include" -I"$ROOT/components/soundscapes/include" -I"$ROOT/components/webtext/include" -I"$ROOT/components/musicweb/include" -I"$ROOT/components/netkit/include" -I"$ROOT/components/songid/include" -I"$ROOT/components/songparts/include" -I"$ROOT/components/soundcategories/include" -I"$ROOT/components/minimdns/include" \
     "$ROOT/components/streamdb/src/flow.c" "$ROOT/src/lib/device.c" "$ROOT/components/songid/src/song_id.c" "$ROOT/src/rec/rec_files.c" "$ROOT/components/audiofiles/src/media_read.c" "$ROOT/components/audiofiles/src/asf_file.c" "$ROOT/src/play/media_scape.c" "$ROOT/components/soundscapes/src/scape.c" "$ROOT/components/soundscapes/src/surf.c" "$ROOT/components/soundscapes/src/rain.c" "$ROOT/components/soundscapes/src/brook.c" "$ROOT/components/soundscapes/src/synth.c" "$ROOT/components/soundscapes/src/scape_cover.c" "$ROOT/components/audiofiles/src/flac_file.c" "$ROOT/components/audiofiles/src/bigfile.c" "$ROOT/components/audiofiles/src/mp3_file.c" "$ROOT/components/audiofiles/src/wav_file.c" "$ROOT/components/audiofiles/src/pcm_conv.c" "$ROOT/components/audiofiles/src/chan_mix.c" \
     "$HERE/test_paths.c" "$ROOT/src/lib/path_names.c" -o "$OUT/test_paths" -lm
  rm -rf "$OUT/paths"; mkdir -p "$OUT/paths" && "$OUT/test_paths" "$OUT/paths" > "$OUT/paths.log" || { tail -3 "$OUT/paths.log"; exit 1; }
  tail -1 "$OUT/paths.log"
done
rm -rf "$OUT/paths"; mkdir -p "$OUT/paths" && "$OUT/test_paths" "$OUT/paths" 50000
rm -rf "$OUT/paths"

echo "== the file of slices: replaced songs, power cuts, damage"
cc -std=c11 -D_DEFAULT_SOURCE -D_DARWIN_C_SOURCE -O1 -g -fsanitize=address,undefined -Wall -Wextra -Werror -I"$HERE/fake" -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/wma/include" -I"$ROOT/components/soundkit/include" -I"$ROOT/components/soundscapes/include" -I"$ROOT/components/webtext/include" -I"$ROOT/components/musicweb/include" -I"$ROOT/components/netkit/include" -I"$ROOT/components/songid/include" -I"$ROOT/components/songparts/include" -I"$ROOT/components/soundcategories/include" -I"$ROOT/components/minimdns/include" \
   "$ROOT/src/lib/book.c" "$ROOT/components/audiofiles/src/bigfile.c" "$HERE/test_book.c" -o "$OUT/test_book" -lm
rm -rf "$OUT/book"; mkdir -p "$OUT/book" && "$OUT/test_book" "$OUT/book"
# many: without the sanitizers, which keep freed memory and count it
cc -std=c11 -D_DEFAULT_SOURCE -D_DARWIN_C_SOURCE -O1 -Wall -Wextra -Werror -I"$HERE/fake" -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/wma/include" -I"$ROOT/components/soundkit/include" -I"$ROOT/components/soundscapes/include" -I"$ROOT/components/webtext/include" -I"$ROOT/components/musicweb/include" -I"$ROOT/components/netkit/include" -I"$ROOT/components/songid/include" -I"$ROOT/components/songparts/include" -I"$ROOT/components/soundcategories/include" -I"$ROOT/components/minimdns/include" \
   "$ROOT/src/lib/book.c" "$ROOT/components/audiofiles/src/bigfile.c" "$HERE/test_book.c" -o "$OUT/test_book" -lm
rm -rf "$OUT/book"; mkdir -p "$OUT/book" && "$OUT/test_book" "$OUT/book" 50000
rm -rf "$OUT/book"

echo "== copies: found by their sound, one song from then on, and still on every album"
cc -std=gnu11 -O1 -g -fsanitize=address,undefined -Wall -Wextra -Werror -DTAPEDECK_BOARD_WS43C "-DTD_ROOT=\"$OUT/copies\"" -I"$HERE/fake" -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/wma/include" -I"$ROOT/components/soundkit/include" -I"$ROOT/components/soundscapes/include" -I"$ROOT/components/webtext/include" -I"$ROOT/components/musicweb/include" -I"$ROOT/components/netkit/include" -I"$ROOT/components/songid/include" -I"$ROOT/components/songparts/include" -I"$ROOT/components/soundcategories/include" -I"$ROOT/components/minimdns/include" \
   "$ROOT/src/lib/library.c" "$ROOT/src/lib/path_names.c" "$ROOT/components/streamdb/src/flow.c" "$ROOT/src/lib/device.c" "$ROOT/components/songid/src/song_id.c" "$ROOT/src/rec/rec_files.c" "$ROOT/components/audiofiles/src/media_read.c" "$ROOT/components/audiofiles/src/asf_file.c" "$ROOT/src/play/media_scape.c" "$ROOT/components/soundscapes/src/scape.c" "$ROOT/components/soundscapes/src/surf.c" "$ROOT/components/soundscapes/src/rain.c" "$ROOT/components/soundscapes/src/brook.c" "$ROOT/components/soundscapes/src/synth.c" "$ROOT/components/soundscapes/src/scape_cover.c" "$ROOT/components/audiofiles/src/flac_file.c" "$ROOT/components/audiofiles/src/bigfile.c" "$ROOT/components/audiofiles/src/mp3_file.c" "$ROOT/components/audiofiles/src/wav_file.c" "$ROOT/components/audiofiles/src/pcm_conv.c" "$ROOT/components/audiofiles/src/chan_mix.c" "$ROOT/src/work/twins.c" "$ROOT/src/lib/book.c" "$ROOT/src/lib/slicebook.c" "$ROOT/components/audioprints/src/slices.c" "$ROOT/components/audioprints/src/slices_same.c" \
   "$HERE/test_copies.c" -o "$OUT/test_copies" -lm
"$OUT/test_copies"
rm -rf "$OUT/copies"

echo "== listening to the room: found, followed, written down"
for x in address,undefined thread; do
  cc -std=gnu11 -O1 -g -fsanitize=$x -Wall -Wextra -Werror -DTAPEDECK_BOARD_WS43C -I"$HERE/fake" -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/wma/include" -I"$ROOT/components/soundkit/include" -I"$ROOT/components/soundscapes/include" -I"$ROOT/components/webtext/include" -I"$ROOT/components/musicweb/include" -I"$ROOT/components/netkit/include" -I"$ROOT/components/songid/include" -I"$ROOT/components/songparts/include" -I"$ROOT/components/soundcategories/include" -I"$ROOT/components/minimdns/include" \
     "$ROOT/src/audio/ear.c" "$ROOT/src/app/disk.c" "$ROOT/src/app/gate.c" "$ROOT/src/lib/book.c" "$ROOT/src/lib/slicebook.c" "$ROOT/components/audiofiles/src/bigfile.c" "$ROOT/components/audioprints/src/slices.c" "$ROOT/components/soundkit/src/resample.c" \
     "$HERE/test_ear.c" -o "$OUT/test_ear" -lm
  rm -rf "$OUT/ear"; mkdir -p "$OUT/ear" && "$OUT/test_ear" "$OUT/ear"
done
rm -rf "$OUT/ear"

echo "== one song, several files: IDs, play counts, origins, history of several devices"
cc -std=c11 -D_DEFAULT_SOURCE -D_DARWIN_C_SOURCE -O1 -g -fsanitize=address,undefined -Wall -Wextra -Werror -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/wma/include" -I"$ROOT/components/soundkit/include" -I"$ROOT/components/soundscapes/include" -I"$ROOT/components/webtext/include" -I"$ROOT/components/musicweb/include" -I"$ROOT/components/netkit/include" -I"$ROOT/components/songid/include" -I"$ROOT/components/songparts/include" -I"$ROOT/components/soundcategories/include" -I"$ROOT/components/minimdns/include" \
   "$ROOT/src/lib/library.c" "$ROOT/src/lib/path_names.c" "$ROOT/src/lib/device.c" "$ROOT/components/songid/src/song_id.c" "$ROOT/src/lib/history.c" "$ROOT/src/lib/plays.c" "$ROOT/components/streamdb/src/flow.c" "$ROOT/src/rec/rec_files.c" "$ROOT/components/audiofiles/src/media_read.c" "$ROOT/components/audiofiles/src/asf_file.c" "$ROOT/src/play/media_scape.c" "$ROOT/components/soundscapes/src/scape.c" "$ROOT/components/soundscapes/src/surf.c" "$ROOT/components/soundscapes/src/rain.c" "$ROOT/components/soundscapes/src/brook.c" "$ROOT/components/soundscapes/src/synth.c" "$ROOT/components/soundscapes/src/scape_cover.c" "$ROOT/components/audiofiles/src/flac_file.c" "$ROOT/components/audiofiles/src/bigfile.c" "$ROOT/components/audiofiles/src/mp3_file.c" "$ROOT/components/audiofiles/src/wav_file.c" "$ROOT/components/audiofiles/src/pcm_conv.c" "$ROOT/components/audiofiles/src/chan_mix.c" \
   "$HERE/test_twins.c" -o "$OUT/test_twins" -lm
rm -rf "$OUT/twins"; mkdir -p "$OUT/twins" && TZ=UTC "$OUT/test_twins" "$OUT/twins"
rm -rf "$OUT/twins"

echo "== searching the library"
cc -std=c11 -D_DEFAULT_SOURCE -D_DARWIN_C_SOURCE -O1 -g -fsanitize=address,undefined -Wall -Wextra -Werror -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/wma/include" -I"$ROOT/components/soundkit/include" -I"$ROOT/components/soundscapes/include" -I"$ROOT/components/webtext/include" -I"$ROOT/components/musicweb/include" -I"$ROOT/components/netkit/include" -I"$ROOT/components/songid/include" -I"$ROOT/components/songparts/include" -I"$ROOT/components/soundcategories/include" -I"$ROOT/components/minimdns/include" \
   "$ROOT/src/lib/library.c" "$ROOT/src/lib/path_names.c" "$ROOT/components/streamdb/src/flow.c" "$ROOT/src/lib/device.c" "$ROOT/components/songid/src/song_id.c" "$ROOT/src/lib/pick.c" "$ROOT/src/lib/search.c" "$ROOT/src/rec/rec_files.c" "$ROOT/components/audiofiles/src/media_read.c" "$ROOT/components/audiofiles/src/asf_file.c" "$ROOT/src/play/media_scape.c" "$ROOT/components/soundscapes/src/scape.c" "$ROOT/components/soundscapes/src/surf.c" "$ROOT/components/soundscapes/src/rain.c" "$ROOT/components/soundscapes/src/brook.c" "$ROOT/components/soundscapes/src/synth.c" "$ROOT/components/soundscapes/src/scape_cover.c" "$ROOT/components/audiofiles/src/flac_file.c" "$ROOT/components/audiofiles/src/bigfile.c" "$ROOT/components/audiofiles/src/mp3_file.c" "$ROOT/components/audiofiles/src/wav_file.c" "$ROOT/components/audiofiles/src/pcm_conv.c" "$ROOT/components/audiofiles/src/chan_mix.c" \
   "$HERE/test_search.c" -o "$OUT/test_search" -lm
rm -rf "$OUT/search"; mkdir -p "$OUT/search" && "$OUT/test_search" "$OUT/search"
rm -rf "$OUT/search"

echo "== a music server's songs among those of the card"
cc -std=c11 -D_DEFAULT_SOURCE -D_DARWIN_C_SOURCE -O1 -g -fsanitize=address,undefined -Wall -Wextra -Werror -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/wma/include" -I"$ROOT/components/soundkit/include" -I"$ROOT/components/soundscapes/include" -I"$ROOT/components/webtext/include" -I"$ROOT/components/musicweb/include" -I"$ROOT/components/netkit/include" -I"$ROOT/components/songid/include" -I"$ROOT/components/songparts/include" -I"$ROOT/components/soundcategories/include" -I"$ROOT/components/minimdns/include" \
   "$ROOT/src/lib/library.c" "$ROOT/src/lib/path_names.c" "$ROOT/components/streamdb/src/flow.c" "$ROOT/src/lib/device.c" "$ROOT/components/songid/src/song_id.c" "$ROOT/src/lib/playlist.c" "$ROOT/src/lib/pick.c" "$ROOT/src/lib/search.c" "$ROOT/src/rec/rec_files.c" "$ROOT/components/audiofiles/src/media_read.c" "$ROOT/components/audiofiles/src/asf_file.c" "$ROOT/src/play/media_scape.c" "$ROOT/components/soundscapes/src/scape.c" "$ROOT/components/soundscapes/src/surf.c" "$ROOT/components/soundscapes/src/rain.c" "$ROOT/components/soundscapes/src/brook.c" "$ROOT/components/soundscapes/src/synth.c" "$ROOT/components/soundscapes/src/scape_cover.c" "$ROOT/components/audiofiles/src/flac_file.c" "$ROOT/components/audiofiles/src/bigfile.c" "$ROOT/components/audiofiles/src/mp3_file.c" "$ROOT/components/audiofiles/src/wav_file.c" "$ROOT/components/audiofiles/src/pcm_conv.c" "$ROOT/components/audiofiles/src/chan_mix.c" \
   "$HERE/test_served.c" -o "$OUT/test_served" -lm
"$OUT/test_served" "$OUT"

echo "== what plays next, read while it changes"
for s in thread address,undefined; do
  cc -std=c11 -D_DEFAULT_SOURCE -O1 -g -fsanitize=$s -Wall -Wextra -Werror -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/wma/include" -I"$ROOT/components/soundkit/include" -I"$ROOT/components/soundscapes/include" -I"$ROOT/components/webtext/include" -I"$ROOT/components/musicweb/include" -I"$ROOT/components/netkit/include" -I"$ROOT/components/songid/include" -I"$ROOT/components/songparts/include" -I"$ROOT/components/soundcategories/include" -I"$ROOT/components/minimdns/include" "$ROOT/src/play/play_queue.c" "$ROOT/components/streamdb/src/flow.c" "$HERE/test_queue.c" -o "$OUT/test_queue"
  "$OUT/test_queue"
done
echo "== the song that plays, read ahead from a card that takes its time"
mkdir -p "$OUT/ahead"
for s in address,undefined thread; do
  cc -std=gnu11 -O1 -g -fsanitize=$s -Wall -Wextra -Werror -I"$ROOT/src" -I"$ROOT/components/audiofiles/include" -include unistd.h -Dpread=slow_pread -Wno-implicit-function-declaration -c "$ROOT/components/audiofiles/src/bigfile.c" -o "$OUT/slow_file.o"
  cc -std=gnu11 -D_DEFAULT_SOURCE -O1 -g -fsanitize=$s -Wall -Wextra -Werror -I"$ROOT/src" -I"$ROOT/components/audiofiles/include" "$ROOT/src/play/ahead.c" "$OUT/slow_file.o" "$HERE/test_ahead.c" -o "$OUT/test_ahead" -lpthread
  "$OUT/test_ahead" "$OUT/ahead"
done

echo "== listening history: clock set late, power cuts, 80 years of entries"
cc -std=c11 -D_DEFAULT_SOURCE -D_DARWIN_C_SOURCE -O1 -g -fsanitize=address,undefined -Wall -Wextra -Werror -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/wma/include" -I"$ROOT/components/soundkit/include" -I"$ROOT/components/soundscapes/include" -I"$ROOT/components/webtext/include" -I"$ROOT/components/musicweb/include" -I"$ROOT/components/netkit/include" -I"$ROOT/components/songid/include" -I"$ROOT/components/songparts/include" -I"$ROOT/components/soundcategories/include" -I"$ROOT/components/minimdns/include" \
   "$ROOT/src/lib/history.c" "$ROOT/src/lib/device.c" "$ROOT/components/songid/src/song_id.c" "$HERE/test_history.c" -o "$OUT/test_history"
rm -rf "$OUT/hist"; mkdir -p "$OUT/hist/History" && echo kitchen-3f2a > "$OUT/hist/device.txt"
TZ=UTC "$OUT/test_history" "$OUT"

echo "== the table of plays, against the whole history: torn lines, damaged tables, power cuts, ten years"
cc -std=c11 -D_DEFAULT_SOURCE -D_DARWIN_C_SOURCE -O1 -g -fsanitize=address,undefined -Wall -Wextra -Werror -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/wma/include" -I"$ROOT/components/soundkit/include" -I"$ROOT/components/soundscapes/include" -I"$ROOT/components/webtext/include" -I"$ROOT/components/musicweb/include" -I"$ROOT/components/netkit/include" -I"$ROOT/components/songid/include" -I"$ROOT/components/songparts/include" -I"$ROOT/components/soundcategories/include" -I"$ROOT/components/minimdns/include" \
   "$ROOT/src/lib/plays.c" "$ROOT/components/streamdb/src/flow.c" "$ROOT/src/lib/history.c" "$ROOT/src/lib/device.c" "$ROOT/components/songid/src/song_id.c" "$HERE/test_plays.c" -o "$OUT/test_plays"
rm -rf "$OUT/plays"; mkdir -p "$OUT/plays/History" && echo kitchen-3f2a > "$OUT/plays/device.txt"
TZ=UTC "$OUT/test_plays" "$OUT"

echo "== a group's devices: its encryption against RFC 8439, and meetings that break off or are tampered with"
SHARE="-std=c11 -D_DEFAULT_SOURCE -D_DARWIN_C_SOURCE -O1 -g -fsanitize=address,undefined -Wall -Wextra -Werror -I$ROOT/src -I$ROOT/components/netkit/include -I$ROOT/components/songid/include -I$ROOT/components/webtext/include"
sh "$ROOT/components/netkit/test/run.sh" "$OUT/netkit"      # NetKit's own tests: sealing, waking a board, Wi-Fi only while needed
# shellcheck disable=SC2086
sed -e '/give_extra(s, f, n)/d' -e '/"time"/d' -e '/"knows"/d' "$ROOT/src/net/share.c" > "$OUT/old_share.c"          # one from before covers and lyrics
# shellcheck disable=SC2086
cc $SHARE -Wno-unused-function -Dshare_answer=old_answer -Dshare_ask=old_ask -Dshare_tag=old_tag -Dshare_code_read=old_read -Dshare_code_new=old_new -Dshare_wifi=old_wifi -Dshare_have=old_have -c "$OUT/old_share.c" -o "$OUT/old_share.o"
# shellcheck disable=SC2086
cc $SHARE "$HERE/test_share.c" "$ROOT/src/net/share.c" "$ROOT/components/netkit/src/seal.c" "$ROOT/src/net/knows.c" "$OUT/old_share.o" -lpthread -o "$OUT/test_share"
rm -rf "$OUT/share"; mkdir -p "$OUT/share"; "$OUT/test_share" "$OUT/share"
# again with so little room for the other's list that it has to go to the card
cc $SHARE -DSHARE_LIST=64 "$HERE/test_share.c" "$ROOT/src/net/share.c" "$ROOT/components/netkit/src/seal.c" "$ROOT/src/net/knows.c" "$OUT/old_share.o" -lpthread -o "$OUT/test_share"
rm -rf "$OUT/share"; mkdir -p "$OUT/share"; "$OUT/test_share" "$OUT/share"
# shellcheck disable=SC2086
cc $SHARE "$HERE/test_protocol.c" "$ROOT/src/net/share.c" "$ROOT/components/netkit/src/seal.c" "$ROOT/components/netkit/src/wake.c" -lpthread -o "$OUT/test_protocol"
rm -rf "$OUT/protocol"; mkdir -p "$OUT/protocol"; "$OUT/test_protocol" "$OUT/protocol" "$HERE/protocol_v1.txt"

echo "== the tapes of three devices: changed on two at once, deleted, damaged, broken off, and in any order"
cc -std=c11 -D_DEFAULT_SOURCE -D_DARWIN_C_SOURCE -O1 -g -fsanitize=address,undefined -Wall -Wextra -Werror -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/wma/include" -I"$ROOT/components/soundkit/include" -I"$ROOT/components/soundscapes/include" -I"$ROOT/components/webtext/include" -I"$ROOT/components/musicweb/include" -I"$ROOT/components/netkit/include" -I"$ROOT/components/songid/include" -I"$ROOT/components/songparts/include" -I"$ROOT/components/soundcategories/include" -I"$ROOT/components/minimdns/include" -Dtime=test_time \
   "$HERE/test_tapes.c" "$ROOT/src/lib/tapes.c" "$ROOT/src/lib/playlist.c" "$ROOT/src/lib/device.c" "$ROOT/components/songid/src/song_id.c" "$ROOT/src/rec/rec_files.c" -lpthread -o "$OUT/test_tapes"
rm -rf "$OUT/tapes"; mkdir -p "$OUT/tapes"; "$OUT/test_tapes" "$OUT/tapes"

echo "== saved filters on three devices: passed on, taken away, wrong clocks, damage"
cc -std=c11 -D_DEFAULT_SOURCE -D_DARWIN_C_SOURCE -O1 -g -fsanitize=address,undefined -Wall -Wextra -Werror -I"$ROOT/src" -I"$ROOT/components/songid/include" -I"$ROOT/components/songparts/include" -I"$ROOT/components/soundcategories/include" -Dtime=test_time \
   "$HERE/test_filters.c" "$ROOT/src/lib/filters.c" "$ROOT/src/lib/device.c" "$ROOT/components/songid/src/song_id.c" -o "$OUT/test_filters"
rm -rf "$OUT/filters"; mkdir -p "$OUT/filters"; "$OUT/test_filters" "$OUT/filters"

echo "== what the devices of a group are called: renamed, passed on, two of one name, a line torn off"
cc -std=c11 -D_DEFAULT_SOURCE -D_DARWIN_C_SOURCE -O1 -g -fsanitize=address,undefined -Wall -Wextra -Werror -I"$ROOT/src" -I"$ROOT/components/songid/include" \
   "$HERE/test_names.c" "$ROOT/src/lib/names.c" "$ROOT/src/lib/device.c" "$ROOT/components/songid/src/song_id.c" -o "$OUT/test_names"
rm -rf "$OUT/names"; mkdir -p "$OUT/names"; "$OUT/test_names" "$OUT/names"

echo "== what songs sound like: kept by two devices, power cuts, damage; and the tables of what fits which tag"
cc -std=gnu11 -O1 -g -fsanitize=address,undefined -Wall -Wextra -Werror -I"$ROOT/src" -I"$ROOT/components/songid/include" -I"$ROOT/components/songparts/include" -I"$ROOT/components/soundcategories/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/wma/include" -I"$ROOT/components/soundkit/include" -I"$ROOT/components/soundscapes/include" \
   "$HERE/test_fits.c" "$ROOT/src/lib/fits.c" "$ROOT/src/lib/sounds.c" "$ROOT/components/soundcategories/src/tags.c" "$ROOT/components/soundcategories/src/tags_data.c" "$ROOT/src/lib/device.c" "$ROOT/components/songid/src/song_id.c" "$ROOT/components/songparts/src/record.c" "$ROOT/components/streamdb/src/flow.c" "$ROOT/components/audiofiles/src/bigfile.c" -lm -lpthread -o "$OUT/test_fits"
rm -rf "$OUT/fits"; mkdir -p "$OUT/fits"; "$OUT/test_fits" "$OUT/fits"; rm -rf "$OUT/fits"

echo "== one artist line, several artists"
cc -std=gnu11 -O1 -g -fsanitize=address,undefined -Wall -Wextra -Werror -I"$ROOT/src" -I"$ROOT/components/songid/include" \
   "$HERE/test_joint.c" "$ROOT/src/lib/joint.c" "$ROOT/src/lib/credits.c" "$ROOT/components/songid/src/song_id.c" -o "$OUT/test_joint"
"$OUT/test_joint"

echo "== the search screen's questions: filters, headings, parts, what sounds like something"
cc -std=gnu11 -O1 -g -fsanitize=address,undefined -Wall -Wextra -Werror -I"$ROOT/src" -I"$ROOT/components/songid/include" -I"$ROOT/components/songparts/include" -I"$ROOT/components/soundcategories/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/wma/include" -I"$ROOT/components/soundkit/include" -I"$ROOT/components/soundscapes/include" \
   "$HERE/test_finder.c" "$ROOT/src/lib/finder.c" "$ROOT/src/lib/kept.c" "$ROOT/src/lib/names.c" "$ROOT/src/lib/joint.c" "$ROOT/src/lib/credits.c" "$ROOT/src/lib/search.c" "$ROOT/components/soundcategories/src/says.c" "$ROOT/components/soundcategories/src/clusters.c" "$ROOT/src/lib/fits.c" "$ROOT/src/lib/sounds.c" "$ROOT/components/soundcategories/src/tags.c" "$ROOT/components/soundcategories/src/tags_data.c" "$ROOT/src/lib/device.c" "$ROOT/components/songid/src/song_id.c" "$ROOT/components/songparts/src/record.c" "$ROOT/components/streamdb/src/flow.c" "$ROOT/components/audiofiles/src/bigfile.c" -lm -lpthread -o "$OUT/test_finder"
rm -rf "$OUT/finder"; mkdir -p "$OUT/finder"; "$OUT/test_finder" "$OUT/finder"; rm -rf "$OUT/finder"

echo "== a path while it is typed: a short list that is always right, and a thread that keeps up"
for SAN in address,undefined thread; do
  cc -std=gnu11 -O1 -g -fsanitize=$SAN -Wall -Wextra -Werror -I"$HERE/fake" -I"$ROOT/src" -I"$ROOT/components/songid/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/wma/include" -I"$ROOT/components/soundkit/include" -I"$ROOT/components/soundscapes/include" \
     "$HERE/test_path_look.c" "$ROOT/src/lib/path_look.c" "$ROOT/src/lib/search.c" "$ROOT/components/songid/src/song_id.c" -lpthread -o "$OUT/test_path_look"
  "$OUT/test_path_look"
done

echo "== listening to the songs: each once, stopped at any moment, and with a model that fails"
cc -std=gnu11 -O1 -g -fsanitize=address,undefined -Wall -Wextra -Werror -DTD_HEARING -DWAIT_MS=1 -DTAPEDECK_BOARD_WS43C "-DTD_ROOT=\"deck\"" -I"$HERE/fake" -I"$ROOT/components/musicweb/include" -I"$ROOT/components/webtext/include" -I"$ROOT/components/netkit/include" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/minimdns/include" -I"$ROOT/src" -I"$ROOT/components/songid/include" -I"$ROOT/components/songparts/include" -I"$ROOT/components/soundcategories/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/wma/include" -I"$ROOT/components/soundkit/include" -I"$ROOT/components/soundscapes/include" \
   "$HERE/test_listener.c" "$ROOT/src/work/listener.c" "$ROOT/src/work/borrowed.c" "$ROOT/src/lib/book.c" "$ROOT/src/lib/slicebook.c" "$ROOT/components/audioprints/src/slices.c" "$ROOT/src/lib/fits.c" "$ROOT/src/lib/sounds.c" "$ROOT/components/soundcategories/src/tags.c" "$ROOT/components/soundcategories/src/tags_data.c" "$ROOT/src/lib/device.c" "$ROOT/components/songid/src/song_id.c" "$ROOT/components/songparts/src/record.c" "$ROOT/components/streamdb/src/flow.c" "$ROOT/components/audiofiles/src/bigfile.c" -lm -lpthread -o "$OUT/test_listener"
rm -rf "$OUT/listener"; mkdir "$OUT/listener"; (cd "$OUT/listener" && "$OUT/test_listener"); rm -rf "$OUT/listener"

echo "== tables: columns, changes, lists by number, search, joins; damage and power cuts; 1,000 and 50,000 songs"
sh "$ROOT/components/streamdb/test/run.sh" "$OUT/streamdb"

echo "== lyrics in the tags of MP3, M4A and Opus files, then 6,000 damaged ones"
mkdir -p "$OUT/lyrics" && python3 -I "$HERE/make_lyrics.py" "$A/ref.m4a" "$OUT/lyrics"
cc -std=c11 -D_DEFAULT_SOURCE -D_DARWIN_C_SOURCE -O1 -g -fsanitize=address,undefined -Wall -Wextra -Werror -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/wma/include" -I"$ROOT/components/soundkit/include" -I"$ROOT/components/soundscapes/include" -I"$ROOT/components/webtext/include" -I"$ROOT/components/musicweb/include" -I"$ROOT/components/netkit/include" -I"$ROOT/components/songid/include" -I"$ROOT/components/songparts/include" -I"$ROOT/components/soundcategories/include" -I"$ROOT/components/minimdns/include" \
   "$ROOT/src/lib/lyrics.c" "$ROOT/components/audiofiles/src/media_read.c" "$ROOT/components/audiofiles/src/asf_file.c" "$ROOT/src/play/media_scape.c" "$ROOT/components/soundscapes/src/scape.c" "$ROOT/components/soundscapes/src/surf.c" "$ROOT/components/soundscapes/src/rain.c" "$ROOT/components/soundscapes/src/brook.c" "$ROOT/components/soundscapes/src/synth.c" "$ROOT/components/soundscapes/src/scape_cover.c" "$ROOT/components/audiofiles/src/flac_file.c" "$ROOT/components/audiofiles/src/bigfile.c" "$ROOT/components/audiofiles/src/mp3_file.c" "$ROOT/components/audiofiles/src/wav_file.c" "$ROOT/components/audiofiles/src/pcm_conv.c" "$ROOT/components/audiofiles/src/chan_mix.c" "$HERE/test_lyrics.c" -o "$OUT/test_lyrics" -lm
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
  python3 -I "$HERE/make_mp3s.py" "$OUT/cbr.mp3" "$OUT/vbr.mp3" "$A/cover.jpg" "$M"
  cc -std=c11 -D_DEFAULT_SOURCE -g -fsanitize=address,undefined -Wall -Wextra -Werror -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/wma/include" -I"$ROOT/components/soundkit/include" -I"$ROOT/components/soundscapes/include" -I"$ROOT/components/webtext/include" -I"$ROOT/components/musicweb/include" -I"$ROOT/components/netkit/include" -I"$ROOT/components/songid/include" -I"$ROOT/components/songparts/include" -I"$ROOT/components/soundcategories/include" -I"$ROOT/components/minimdns/include" \
     "$ROOT/components/audiofiles/src/media_read.c" "$ROOT/components/audiofiles/src/asf_file.c" "$ROOT/src/play/media_scape.c" "$ROOT/components/soundscapes/src/scape.c" "$ROOT/components/soundscapes/src/surf.c" "$ROOT/components/soundscapes/src/rain.c" "$ROOT/components/soundscapes/src/brook.c" "$ROOT/components/soundscapes/src/synth.c" "$ROOT/components/soundscapes/src/scape_cover.c" "$ROOT/components/audiofiles/src/flac_file.c" "$ROOT/components/audiofiles/src/bigfile.c" "$ROOT/components/audiofiles/src/mp3_file.c" "$ROOT/components/audiofiles/src/wav_file.c" "$ROOT/components/audiofiles/src/pcm_conv.c" "$ROOT/components/audiofiles/src/chan_mix.c" "$HERE/test_mp3.c" -o "$OUT/test_mp3" -lm
  "$OUT/test_mp3" "$M"
  python3 -I -c 'import sys
a, b = (open(p, "rb").read() for p in sys.argv[1:])
assert a.endswith(b) and len(b) > 0.99 * len(a), "frames differ from the file"
print("MP3 frames identical to the file:", len(b), "bytes")' "$OUT/cbr.mp3" "$M/cbr_frames.mp3"

  echo "== a library of 20,000 MP3s"
  python3 -I "$HERE/make_big.py" "$OUT/cbr.mp3" "$OUT/big"
  cc -std=c11 -D_DEFAULT_SOURCE -D_DARWIN_C_SOURCE -O2 -Wall -Wextra -Werror -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/wma/include" -I"$ROOT/components/soundkit/include" -I"$ROOT/components/soundscapes/include" -I"$ROOT/components/webtext/include" -I"$ROOT/components/musicweb/include" -I"$ROOT/components/netkit/include" -I"$ROOT/components/songid/include" -I"$ROOT/components/songparts/include" -I"$ROOT/components/soundcategories/include" -I"$ROOT/components/minimdns/include" "$ROOT/src/lib/library.c" "$ROOT/src/lib/path_names.c" "$ROOT/components/streamdb/src/flow.c" "$ROOT/src/lib/device.c" "$ROOT/components/songid/src/song_id.c" \
     "$ROOT/components/audiofiles/src/media_read.c" "$ROOT/components/audiofiles/src/asf_file.c" "$ROOT/src/play/media_scape.c" "$ROOT/components/soundscapes/src/scape.c" "$ROOT/components/soundscapes/src/surf.c" "$ROOT/components/soundscapes/src/rain.c" "$ROOT/components/soundscapes/src/brook.c" "$ROOT/components/soundscapes/src/synth.c" "$ROOT/components/soundscapes/src/scape_cover.c" "$ROOT/components/audiofiles/src/flac_file.c" "$ROOT/components/audiofiles/src/bigfile.c" "$ROOT/components/audiofiles/src/mp3_file.c" "$ROOT/components/audiofiles/src/wav_file.c" "$ROOT/components/audiofiles/src/pcm_conv.c" "$ROOT/components/audiofiles/src/chan_mix.c" "$HERE/test_big.c" -o "$OUT/test_big" -lm
  "$OUT/test_big" "$OUT/big"
  rm -rf "$OUT/big"
else
  echo "== SKIPPED: MP3 and large-library tests (install lame to run them)"
fi

echo "== resampler, effects, noise reduction, soundscapes: the sound parts' own tests"
sh "$ROOT/components/soundkit/test/run.sh" "$OUT/soundkit"
sh "$ROOT/components/soundscapes/test/run.sh" "$OUT/soundscapes"
sh "$ROOT/components/webtext/test/run.sh" "$OUT/webtext"

echo "== the pixel size of a cover"
cc -std=c11 -D_DEFAULT_SOURCE -Wall -Wextra -Werror -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/wma/include" -I"$ROOT/components/soundkit/include" -I"$ROOT/components/soundscapes/include" -I"$ROOT/components/webtext/include" -I"$ROOT/components/musicweb/include" -I"$ROOT/components/netkit/include" -I"$ROOT/components/songid/include" -I"$ROOT/components/songparts/include" -I"$ROOT/components/soundcategories/include" -I"$ROOT/components/minimdns/include" \
   "$ROOT/src/bt/bip_xml.c" "$HERE/test_bip.c" -o "$OUT/test_bip"
"$OUT/test_bip" "$A/cover.jpg"

echo "== the board's LED: who has it"
cc -std=gnu11 -g -fsanitize=address,undefined -Wall -Wextra -Werror -DTAPEDECK_BOARD_WS43C -I"$HERE/fake" -I"$ROOT/src" "$ROOT/src/app/led.c" "$HERE/test_led.c" -o "$OUT/test_led"
"$OUT/test_led"

echo "== the memory stick's read-ahead: always what is on the stick"
cc -std=gnu11 -g -O1 -fsanitize=address,undefined -Wall -Wextra -Werror -I"$HERE/fake" -I"$ROOT/src" "$ROOT/src/board/stick_ahead.c" "$HERE/test_stick_ahead.c" -o "$OUT/test_stick_ahead"
"$OUT/test_stick_ahead"

echo "== the MA12070P amplifier: the order it wants things in, its volume, and what happens without its power"
cc -std=gnu11 -g -fsanitize=address,undefined -Wall -Wextra -Werror -DTD_AMP_MA12070P -I"$HERE/fake" -I"$ROOT/src" "$ROOT/src/board/ma12070p.c" "$HERE/test_ma12070p.c" -o "$OUT/test_ma12070p"
"$OUT/test_ma12070p"

echo "== the board's own speaker or external ones: never both, changed while it plays, and back when they don't answer"
cc -std=gnu11 -g -fsanitize=address,undefined -Wall -Wextra -Werror -DTD_AMP_MA12070P -I"$HERE/fake" -I"$ROOT/src" -I"$ROOT/components/soundscapes/include" "$ROOT/src/board/amp_pick.c" "$HERE/test_amp_pick.c" -o "$OUT/test_amp_pick"
"$OUT/test_amp_pick"

echo "== microphones to .opus: the real recorder on fake hardware"
cc -std=gnu11 -g -fsanitize=address,undefined -Wall -Wextra -Werror -DTAPEDECK_BOARD_WS43C -DSPACE_LOOK_S=4 -DRADIO_SONG_MS=2000 "-DTD_ROOT=\"$OUT/card\"" \
   -I"$HERE/fake" -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/wma/include" -I"$ROOT/components/soundkit/include" -I"$ROOT/components/soundscapes/include" -I"$ROOT/components/webtext/include" -I"$ROOT/components/musicweb/include" -I"$ROOT/components/netkit/include" -I"$ROOT/components/songid/include" -I"$ROOT/components/songparts/include" -I"$ROOT/components/soundcategories/include" -I"$ROOT/components/minimdns/include" "$ROOT/src/rec/recorder.c" "$ROOT/src/audio/mic.c" "$ROOT/components/soundkit/src/denoise.c" "$ROOT/src/rec/rec_files.c" \
   "$ROOT/components/audiofiles/src/m4a_writer.c" "$ROOT/components/audiofiles/src/mp3_writer.c" "$ROOT/components/audiofiles/src/media_read.c" "$ROOT/components/audiofiles/src/asf_file.c" "$ROOT/src/play/media_scape.c" "$ROOT/components/soundscapes/src/scape.c" "$ROOT/components/soundscapes/src/surf.c" "$ROOT/components/soundscapes/src/rain.c" "$ROOT/components/soundscapes/src/brook.c" "$ROOT/components/soundscapes/src/synth.c" "$ROOT/components/soundscapes/src/scape_cover.c" "$ROOT/components/audiofiles/src/mp3_file.c" "$ROOT/components/audiofiles/src/chan_mix.c" "$ROOT/components/audiofiles/src/wav_file.c" "$ROOT/components/audiofiles/src/flac_file.c" "$ROOT/components/audiofiles/src/pcm_conv.c" "$ROOT/components/audiofiles/src/ogg_opus_writer.c" "$ROOT/components/audiofiles/src/bigfile.c" "$ROOT/components/soundkit/src/resample.c" "$ROOT/src/bt/bip_xml.c" \
   "$HERE/test_mic.c" -o "$OUT/test_mic" -lm
mkdir -p "$OUT/card"
"$OUT/test_mic" > "$OUT/mic.txt"
while read -r f; do python3 -I "$ROOT/components/audiofiles/test/oggdump.py" check "$f"; done < "$OUT/mic.txt"
# every microphone block is in the file once, in order; only the pause (40 blocks) is missing
python3 -I "$ROOT/components/audiofiles/test/oggdump.py" pkts "$(head -1 "$OUT/mic.txt")" "$OUT/mic.pkts"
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
   -DBIGFILE_MAX=4199000 -I"$HERE/fake" -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/wma/include" -I"$ROOT/components/soundkit/include" -I"$ROOT/components/soundscapes/include" -I"$ROOT/components/webtext/include" -I"$ROOT/components/musicweb/include" -I"$ROOT/components/netkit/include" -I"$ROOT/components/songid/include" -I"$ROOT/components/songparts/include" -I"$ROOT/components/soundcategories/include" -I"$ROOT/components/minimdns/include" "$ROOT/src/rec/recorder.c" "$ROOT/src/audio/mic.c" "$ROOT/components/soundkit/src/denoise.c" \
   "$ROOT/src/rec/rec_files.c" "$ROOT/components/audiofiles/src/m4a_writer.c" "$ROOT/components/audiofiles/src/mp3_writer.c" "$ROOT/components/audiofiles/src/media_read.c" "$ROOT/components/audiofiles/src/asf_file.c" "$ROOT/src/play/media_scape.c" "$ROOT/components/soundscapes/src/scape.c" "$ROOT/components/soundscapes/src/surf.c" "$ROOT/components/soundscapes/src/rain.c" "$ROOT/components/soundscapes/src/brook.c" "$ROOT/components/soundscapes/src/synth.c" "$ROOT/components/soundscapes/src/scape_cover.c" "$ROOT/components/audiofiles/src/mp3_file.c" "$ROOT/components/audiofiles/src/chan_mix.c" "$ROOT/components/audiofiles/src/wav_file.c" "$ROOT/components/audiofiles/src/flac_file.c" "$ROOT/components/audiofiles/src/pcm_conv.c" "$ROOT/components/audiofiles/src/ogg_opus_writer.c" "$ROOT/components/audiofiles/src/bigfile.c" \
   "$ROOT/components/soundkit/src/resample.c" "$ROOT/src/bt/bip_xml.c" "$HERE/test_mic.c" -o "$OUT/test_mic2" -lm
mkdir -p "$OUT/card2"
"$OUT/test_mic2" > "$OUT/mic2.txt"
i=0; while read -r f; do python3 -I "$ROOT/components/audiofiles/test/oggdump.py" pkts "$f" "$OUT/small$i.pkts"; i=$((i + 1)); done < "$OUT/mic2.txt"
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
cc -std=gnu11 -g -fsanitize=address,undefined -Wall -Wextra -Werror -DTAPEDECK_BOARD_WS43C -I"$HERE/fake" -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/wma/include" -I"$ROOT/components/soundkit/include" -I"$ROOT/components/soundscapes/include" -I"$ROOT/components/webtext/include" -I"$ROOT/components/musicweb/include" -I"$ROOT/components/netkit/include" -I"$ROOT/components/songid/include" -I"$ROOT/components/songparts/include" -I"$ROOT/components/soundcategories/include" -I"$ROOT/components/minimdns/include" \
   "$ROOT/src/audio/usb_audio.c" "$ROOT/src/audio/usb_client.c" "$ROOT/src/audio/usb_pcm.c" "$ROOT/src/audio/usb_mic.c" "$ROOT/src/dsp/in_strip.c" "$ROOT/components/soundkit/src/resample.c" \
   "$HERE/test_usb_mic.c" -o "$OUT/test_usb_mic" -lm
"$OUT/test_usb_mic"

echo "== USB speakers: stereo to 7.1, with and without a clock of their own"
cc -std=gnu11 -g -fsanitize=address,undefined -Wall -Wextra -Werror -DTAPEDECK_BOARD_WS43C -I"$HERE/fake" -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/wma/include" -I"$ROOT/components/soundkit/include" -I"$ROOT/components/soundscapes/include" -I"$ROOT/components/webtext/include" -I"$ROOT/components/musicweb/include" -I"$ROOT/components/netkit/include" -I"$ROOT/components/songid/include" -I"$ROOT/components/songparts/include" -I"$ROOT/components/soundcategories/include" -I"$ROOT/components/minimdns/include" \
   "$ROOT/src/audio/usb_audio.c" "$ROOT/src/audio/usb_client.c" "$ROOT/src/audio/usb_spk.c" "$ROOT/components/audiofiles/src/chan_mix.c" \
   "$HERE/test_usb_spk.c" -o "$OUT/test_usb_spk" -lm
"$OUT/test_usb_spk"

echo "== a volume for each speaker"
cc -std=gnu11 -g -fsanitize=address,undefined -Wall -Wextra -Werror -I"$HERE/fake" -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/wma/include" -I"$ROOT/components/soundkit/include" -I"$ROOT/components/soundscapes/include" -I"$ROOT/components/webtext/include" -I"$ROOT/components/musicweb/include" -I"$ROOT/components/netkit/include" -I"$ROOT/components/songid/include" -I"$ROOT/components/songparts/include" -I"$ROOT/components/soundcategories/include" -I"$ROOT/components/minimdns/include" "$ROOT/src/app/volume.c" "$HERE/test_volume.c" -o "$OUT/test_volume"
"$OUT/test_volume"

echo "== the stripes of a label, in the colours of the cover"
cc -std=c11 -D_DEFAULT_SOURCE -g -fsanitize=address,undefined -Wall -Wextra -Werror -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/wma/include" -I"$ROOT/components/soundkit/include" -I"$ROOT/components/soundscapes/include" -I"$ROOT/components/webtext/include" -I"$ROOT/components/musicweb/include" -I"$ROOT/components/netkit/include" -I"$ROOT/components/songid/include" -I"$ROOT/components/songparts/include" -I"$ROOT/components/soundcategories/include" -I"$ROOT/components/minimdns/include" "$ROOT/src/lib/stripes.c" "$HERE/test_stripes.c" -o "$OUT/test_stripes" -lm
"$OUT/test_stripes"

echo "== when it may sleep, and the power log"
cc -std=c11 -D_DEFAULT_SOURCE -DPL_HOST -g -fsanitize=address,undefined -Wall -Wextra -Werror -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/wma/include" -I"$ROOT/components/soundkit/include" -I"$ROOT/components/soundscapes/include" -I"$ROOT/components/webtext/include" -I"$ROOT/components/musicweb/include" -I"$ROOT/components/netkit/include" -I"$ROOT/components/songid/include" -I"$ROOT/components/songparts/include" -I"$ROOT/components/soundcategories/include" -I"$ROOT/components/minimdns/include" "$ROOT/src/app/awake.c" "$ROOT/src/app/power_rule.c" "$ROOT/src/app/power_log.c" "$HERE/test_power.c" -o "$OUT/test_power"
"$OUT/test_power"

echo "== how a board is found on the network: MiniMDNS's own tests"
sh "$ROOT/components/minimdns/test/run.sh" "$OUT/minimdns"

echo "== who of a group has what"
cc -std=c11 -g -O1 -fsanitize=address,undefined -Wall -Wextra -Werror -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/wma/include" -I"$ROOT/components/soundkit/include" -I"$ROOT/components/soundscapes/include" -I"$ROOT/components/webtext/include" -I"$ROOT/components/musicweb/include" -I"$ROOT/components/netkit/include" -I"$ROOT/components/songid/include" -I"$ROOT/components/songparts/include" -I"$ROOT/components/soundcategories/include" -I"$ROOT/components/minimdns/include" "$ROOT/src/net/knows.c" "$HERE/test_knows.c" -o "$OUT/test_knows"
"$OUT/test_knows"

echo "== news for the group's others: when a device goes after them, and who holds on to them"
cc -std=c11 -g -O1 -fsanitize=address,undefined -Wall -Wextra -Werror -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/wma/include" -I"$ROOT/components/soundkit/include" -I"$ROOT/components/soundscapes/include" -I"$ROOT/components/webtext/include" -I"$ROOT/components/musicweb/include" -I"$ROOT/components/netkit/include" -I"$ROOT/components/songid/include" -I"$ROOT/components/songparts/include" -I"$ROOT/components/soundcategories/include" -I"$ROOT/components/minimdns/include" "$ROOT/src/net/unsent.c" "$ROOT/src/net/reach.c" "$HERE/test_unsent.c" -o "$OUT/test_unsent"
"$OUT/test_unsent"

echo "== a need: asked for, told once, waited for with others"
cc -std=gnu11 -g -O1 -fsanitize=address,undefined -Wall -Wextra -Werror -Dusleep=fake_usleep -include unistd.h -I"$HERE/fake" -I"$ROOT/src" "$ROOT/src/app/need.c" "$HERE/test_need.c" -o "$OUT/test_need"
"$OUT/test_need"

echo "== the clock: time zones and summer time"
cc -std=gnu11 -g -O1 -fsanitize=address,undefined -Wall -Wextra -Werror -DTAPEDECK_BOARD_WS43C -DCLOCK_TEST -Dtime=fake_time -Dsettimeofday=fake_settimeofday -include sys/time.h -include time.h -I"$HERE/fake" -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/wma/include" -I"$ROOT/components/soundkit/include" -I"$ROOT/components/soundscapes/include" -I"$ROOT/components/webtext/include" -I"$ROOT/components/musicweb/include" -I"$ROOT/components/netkit/include" -I"$ROOT/components/songid/include" -I"$ROOT/components/songparts/include" -I"$ROOT/components/soundcategories/include" -I"$ROOT/components/minimdns/include" "$ROOT/src/app/clock.c" "$ROOT/src/app/zones.c" "$HERE/test_clock.c" -o "$OUT/test_clock"
"$OUT/test_clock"

echo "== radio, lyrics and covers from the web: MusicWeb's own tests"
sh "$ROOT/components/musicweb/test/run.sh" "$OUT/musicweb"

echo "== servers that mean no good: endless answers, the way into the house"
cc -std=gnu11 -g -O1 -fsanitize=address,undefined -Wall -Wextra -Werror -Dselect=fake_select -Dgetpeername=fake_getpeername -Dgetsockopt=fake_getsockopt -I"$HERE/fake" -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/wma/include" -I"$ROOT/components/soundkit/include" -I"$ROOT/components/soundscapes/include" -I"$ROOT/components/webtext/include" -I"$ROOT/components/musicweb/include" -I"$ROOT/components/netkit/include" -I"$ROOT/components/songid/include" -I"$ROOT/components/songparts/include" -I"$ROOT/components/soundcategories/include" -I"$ROOT/components/minimdns/include" "$ROOT/src/radio/fetch.c" "$ROOT/components/musicweb/src/air.c" "$ROOT/components/musicweb/src/hls.c" "$ROOT/components/webtext/src/webtext.c" "$ROOT/components/audiofiles/src/mp3_file.c" "$ROOT/components/audiofiles/src/bigfile.c" "$HERE/test_fetch.c" -o "$OUT/test_fetch"
"$OUT/test_fetch"

echo "== timed lyrics from the internet: which are this song's, damaged answers, and the file"
for s in thread address,undefined; do
  cc -std=gnu11 -g -O1 -fsanitize=$s -Wall -Wextra -Werror -DTAPEDECK_BOARD_WS43C -I"$HERE/fake" -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/wma/include" -I"$ROOT/components/soundkit/include" -I"$ROOT/components/soundscapes/include" -I"$ROOT/components/webtext/include" -I"$ROOT/components/musicweb/include" -I"$ROOT/components/netkit/include" -I"$ROOT/components/songid/include" -I"$ROOT/components/songparts/include" -I"$ROOT/components/soundcategories/include" -I"$ROOT/components/minimdns/include" "$ROOT/src/radio/words.c" "$ROOT/components/musicweb/src/lyrics_find.c" "$ROOT/src/lib/lyrics.c" "$ROOT/components/musicweb/src/stations.c" "$ROOT/components/musicweb/src/air.c" "$ROOT/components/musicweb/src/hls.c" "$ROOT/components/webtext/src/webtext.c" "$ROOT/src/rec/rec_files.c" \
     "$ROOT/components/audiofiles/src/media_read.c" "$ROOT/components/audiofiles/src/asf_file.c" "$ROOT/src/play/media_scape.c" "$ROOT/components/soundscapes/src/scape.c" "$ROOT/components/soundscapes/src/surf.c" "$ROOT/components/soundscapes/src/rain.c" "$ROOT/components/soundscapes/src/brook.c" "$ROOT/components/soundscapes/src/synth.c" "$ROOT/components/soundscapes/src/scape_cover.c" "$ROOT/components/audiofiles/src/mp3_file.c" "$ROOT/components/audiofiles/src/bigfile.c" "$ROOT/components/audiofiles/src/flac_file.c" "$ROOT/components/audiofiles/src/wav_file.c" "$ROOT/components/audiofiles/src/pcm_conv.c" "$ROOT/components/audiofiles/src/chan_mix.c" "$HERE/test_words.c" -o "$OUT/test_words" -lm
  mkdir -p "$OUT/words" && "$OUT/test_words" "$OUT/words"
done

echo "== covers from the internet: which albums, damaged answers, busy servers, and the file"
for s in thread address,undefined; do
  cc -std=gnu11 -g -O1 -fsanitize=$s -Wall -Wextra -Werror -DBUSY_MS=100 -DTAPEDECK_BOARD_WS43C -I"$HERE/fake" -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/wma/include" -I"$ROOT/components/soundkit/include" -I"$ROOT/components/soundscapes/include" -I"$ROOT/components/webtext/include" -I"$ROOT/components/musicweb/include" -I"$ROOT/components/netkit/include" -I"$ROOT/components/songid/include" -I"$ROOT/components/songparts/include" -I"$ROOT/components/soundcategories/include" -I"$ROOT/components/minimdns/include" "$ROOT/src/radio/art.c" "$ROOT/components/musicweb/src/art_find.c" "$ROOT/components/musicweb/src/lyrics_find.c" "$ROOT/src/lib/lyrics.c" "$ROOT/components/musicweb/src/stations.c" "$ROOT/components/musicweb/src/air.c" "$ROOT/components/musicweb/src/hls.c" "$ROOT/components/webtext/src/webtext.c" "$ROOT/src/rec/rec_files.c" \
     "$ROOT/components/audiofiles/src/media_read.c" "$ROOT/components/audiofiles/src/asf_file.c" "$ROOT/src/play/media_scape.c" "$ROOT/components/soundscapes/src/scape.c" "$ROOT/components/soundscapes/src/surf.c" "$ROOT/components/soundscapes/src/rain.c" "$ROOT/components/soundscapes/src/brook.c" "$ROOT/components/soundscapes/src/synth.c" "$ROOT/components/soundscapes/src/scape_cover.c" "$ROOT/components/audiofiles/src/mp3_file.c" "$ROOT/components/audiofiles/src/bigfile.c" "$ROOT/components/audiofiles/src/flac_file.c" "$ROOT/components/audiofiles/src/wav_file.c" "$ROOT/components/audiofiles/src/pcm_conv.c" "$ROOT/components/audiofiles/src/chan_mix.c" "$HERE/test_art.c" -o "$OUT/test_art" -lm
  mkdir -p "$OUT/art" && "$OUT/test_art" "$OUT/art"
done

echo "== the tuner: stations that break off, refuse and come back, and a dial turned 3,000 times"
for s in thread address,undefined; do
  cc -std=gnu11 -g -O1 -fsanitize=$s -Wall -Wextra -Werror -DTAPEDECK_BOARD_WS43C -I"$HERE/fake" -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/wma/include" -I"$ROOT/components/soundkit/include" -I"$ROOT/components/soundscapes/include" -I"$ROOT/components/webtext/include" -I"$ROOT/components/musicweb/include" -I"$ROOT/components/netkit/include" -I"$ROOT/components/songid/include" -I"$ROOT/components/songparts/include" -I"$ROOT/components/soundcategories/include" -I"$ROOT/components/minimdns/include" "$ROOT/src/radio/radio.c" "$ROOT/src/radio/far.c" "$ROOT/components/audiofiles/src/media_read.c" "$ROOT/components/audiofiles/src/asf_file.c" "$ROOT/components/audiofiles/src/flac_file.c" "$ROOT/components/audiofiles/src/wav_file.c" "$ROOT/components/audiofiles/src/pcm_conv.c" "$ROOT/components/audiofiles/src/chan_mix.c" "$ROOT/components/musicweb/src/air.c" "$ROOT/components/musicweb/src/hls.c" "$ROOT/components/webtext/src/webtext.c" "$ROOT/components/musicweb/src/stations.c" "$ROOT/components/audiofiles/src/mp3_file.c" "$ROOT/components/audiofiles/src/bigfile.c" "$ROOT/components/netkit/src/net_hold.c" "$ROOT/src/app/awake.c" "$HERE/test_tuner.c" -o "$OUT/test_tuner" -lm
  "$OUT/test_tuner"
done

echo "== the world's stations as a tree: from the directory once, then from the card, and tapped while they come"
for s in thread address,undefined; do
  mkdir -p "$OUT/browse_$s" && rm -rf "$OUT/browse_$s/Radio"
  cc -std=gnu11 -g -O1 -fsanitize=$s -Wall -Wextra -Werror -DTAPEDECK_BOARD_WS43C -DTD_RADIO_FIND -DTD_ROOT="\"$OUT/browse_$s\"" -I"$HERE/fake" -I"$ROOT/src" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/wma/include" -I"$ROOT/components/webtext/include" -I"$ROOT/components/musicweb/include" -I"$ROOT/components/netkit/include" -I"$ROOT/components/soundkit/include" -I"$ROOT/components/soundscapes/include" "$ROOT/src/radio/browse.c" "$ROOT/components/musicweb/src/station_list.c" "$ROOT/components/musicweb/src/stations.c" "$ROOT/components/webtext/src/webtext.c" "$ROOT/components/audiofiles/src/bigfile.c" "$HERE/test_browse.c" -o "$OUT/test_browse"
  "$OUT/test_browse" 2> "$OUT/browse.log" || { cat "$OUT/browse.log"; exit 1; }          # it says each time when nobody answers
done

echo "== a music server: what it says, finding one, and copying from one that refuses, breaks off and lies"
for s in address,undefined thread; do
  mkdir -p "$OUT/server_$s"
  cc -std=gnu11 -g -O1 -fsanitize=$s -Wall -Wextra -Werror -DTAPEDECK_BOARD_WS43C -DCALM_US=100000 -DAGAIN_MS=50 -DTD_ROOT="\"$OUT/server_$s\"" -I"$HERE/fake" -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/wma/include" -I"$ROOT/components/soundkit/include" -I"$ROOT/components/soundscapes/include" -I"$ROOT/components/webtext/include" -I"$ROOT/components/musicweb/include" -I"$ROOT/components/netkit/include" -I"$ROOT/components/songid/include" -I"$ROOT/components/songparts/include" -I"$ROOT/components/soundcategories/include" -I"$ROOT/components/minimdns/include" \
     "$ROOT/src/server/server.c" "$ROOT/src/server/subsonic.c" "$ROOT/src/server/dlna.c" "$ROOT/components/minimdns/src/mdns_ask.c" "$ROOT/components/netkit/src/net_hold.c" "$ROOT/src/radio/fetch.c" "$ROOT/components/musicweb/src/air.c" "$ROOT/components/musicweb/src/hls.c" "$ROOT/components/webtext/src/webtext.c" "$ROOT/src/lib/library.c" "$ROOT/src/lib/path_names.c" "$ROOT/components/streamdb/src/flow.c" "$ROOT/src/lib/device.c" "$ROOT/components/songid/src/song_id.c" "$ROOT/components/audiofiles/src/bigfile.c" "$ROOT/src/lib/playlist.c" \
     "$ROOT/src/rec/rec_files.c" "$ROOT/components/audiofiles/src/flac_file.c" "$ROOT/components/audiofiles/src/wav_file.c" "$ROOT/components/audiofiles/src/media_read.c" "$ROOT/components/audiofiles/src/asf_file.c" "$ROOT/src/play/media_scape.c" "$ROOT/components/soundscapes/src/scape.c" "$ROOT/components/soundscapes/src/surf.c" "$ROOT/components/soundscapes/src/rain.c" "$ROOT/components/soundscapes/src/brook.c" "$ROOT/components/soundscapes/src/synth.c" "$ROOT/components/soundscapes/src/scape_cover.c" "$ROOT/components/audiofiles/src/mp3_file.c" "$ROOT/components/audiofiles/src/pcm_conv.c" "$ROOT/components/audiofiles/src/chan_mix.c" "$HERE/test_server.c" -o "$OUT/test_server_$s" -lm
  "$OUT/test_server_$s"
done

echo "== another Tape Deck's songs: what it says, its songs in the library, one fetched to play; broken off, slow, wrong and gone"
for s in address,undefined thread; do
  board=; [ $s = thread ] && board=-DTD_NO_PRINTS      # once as an app, once as a board, which makes no prints but keeps and passes on the others'
  cc $board -std=gnu11 -g -O1 -fsanitize=$s -Wall -Wextra -Werror -DTAPEDECK_BOARD_WS43C -DFRESH_MS=2000 -DOWN_ROWS=100 -DTD_ROOT="\"deck\"" -I"$HERE/fake" -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/wma/include" -I"$ROOT/components/soundkit/include" -I"$ROOT/components/soundscapes/include" -I"$ROOT/components/webtext/include" -I"$ROOT/components/musicweb/include" -I"$ROOT/components/netkit/include" -I"$ROOT/components/songid/include" -I"$ROOT/components/songparts/include" -I"$ROOT/components/soundcategories/include" -I"$ROOT/components/minimdns/include" \
     "$ROOT/src/server/own.c" "$ROOT/src/server/decks.c" "$ROOT/src/lib/book.c" "$ROOT/src/lib/slicebook.c" "$ROOT/components/audioprints/src/slices.c" "$ROOT/src/server/subsonic.c" "$ROOT/components/netkit/src/net_hold.c" "$ROOT/src/radio/fetch.c" "$ROOT/components/musicweb/src/air.c" "$ROOT/components/musicweb/src/hls.c" "$ROOT/components/webtext/src/webtext.c" "$ROOT/src/lib/library.c" "$ROOT/src/lib/path_names.c" "$ROOT/components/streamdb/src/flow.c" "$ROOT/src/lib/device.c" "$ROOT/components/songid/src/song_id.c" "$ROOT/components/audiofiles/src/bigfile.c" "$ROOT/src/lib/playlist.c" "$ROOT/src/lib/cover.c" "$ROOT/components/musicweb/src/lyrics_find.c" "$ROOT/src/lib/lyrics.c" "$ROOT/components/musicweb/src/stations.c" \
     "$ROOT/components/audiofiles/src/ogg_opus_writer.c" "$ROOT/src/rec/rec_files.c" "$ROOT/components/audiofiles/src/flac_file.c" "$ROOT/components/audiofiles/src/wav_file.c" "$ROOT/components/audiofiles/src/media_read.c" "$ROOT/components/audiofiles/src/asf_file.c" "$ROOT/src/play/media_scape.c" "$ROOT/components/soundscapes/src/scape.c" "$ROOT/components/soundscapes/src/surf.c" "$ROOT/components/soundscapes/src/rain.c" "$ROOT/components/soundscapes/src/brook.c" "$ROOT/components/soundscapes/src/synth.c" "$ROOT/components/soundscapes/src/scape_cover.c" "$ROOT/components/audiofiles/src/mp3_file.c" "$ROOT/components/audiofiles/src/pcm_conv.c" "$ROOT/components/audiofiles/src/chan_mix.c" "$HERE/test_decks.c" -o "$OUT/test_decks_$s" -lm
  rm -rf "$OUT/decks_$s"; mkdir -p "$OUT/decks_$s"
  "$OUT/test_decks_$s" "$OUT/decks_$s"
done

echo "== three Tape Decks at once: they sync, something changes, and then, with nothing to do, do they leave each other and their cards alone?"
C="$ROOT/components"
IDLE_INC="-I$HERE/fake -I$ROOT/src"; for d in $C/*/include; do IDLE_INC="$IDLE_INC -I$d"; done
IDLE="$ROOT/src/net/group.c $ROOT/src/net/share.c $ROOT/src/net/knows.c $ROOT/src/net/unsent.c $ROOT/src/net/reach.c $C/netkit/src/seal.c $C/netkit/src/wake.c $C/netkit/src/net_hold.c
 $ROOT/src/server/own.c $ROOT/src/server/decks.c $ROOT/src/server/subsonic.c $ROOT/src/radio/fetch.c $C/musicweb/src/air.c $C/musicweb/src/hls.c $C/musicweb/src/lyrics_find.c $C/musicweb/src/stations.c $C/webtext/src/webtext.c
 $ROOT/src/lib/book.c $ROOT/src/lib/slicebook.c $C/audioprints/src/slices.c $ROOT/src/lib/library.c $ROOT/src/lib/path_names.c $C/streamdb/src/flow.c $ROOT/src/lib/device.c $C/songid/src/song_id.c
 $ROOT/src/lib/playlist.c $ROOT/src/lib/cover.c $ROOT/src/lib/lyrics.c $ROOT/src/lib/extras.c $ROOT/src/lib/sounds.c $ROOT/src/lib/history.c $ROOT/src/lib/names.c $ROOT/src/lib/filters.c $ROOT/src/lib/tapes.c
 $C/audiofiles/src/bigfile.c $C/audiofiles/src/ogg_opus_writer.c $ROOT/src/rec/rec_files.c $C/audiofiles/src/flac_file.c $C/audiofiles/src/wav_file.c $C/audiofiles/src/media_read.c $C/audiofiles/src/asf_file.c $C/audiofiles/src/mp3_file.c $C/audiofiles/src/pcm_conv.c $C/audiofiles/src/chan_mix.c
 $ROOT/src/play/media_scape.c $C/soundscapes/src/scape.c $C/soundscapes/src/surf.c $C/soundscapes/src/rain.c $C/soundscapes/src/brook.c $C/soundscapes/src/synth.c $C/soundscapes/src/scape_cover.c $C/songparts/src/record.c"
for k in app board; do
  def=-DTD_APP; [ $k = board ] && def=-DTD_NO_PRINTS
  cc $def -std=gnu11 -g -O1 -Wall -Wextra -Werror -DTAPEDECK_BOARD_WS43C -DTD_ROOT="\"deck\"" -include "$HERE/fake/many.h" $IDLE_INC $IDLE "$HERE/test_idle.c" -o "$OUT/test_idle_$k" -lm -lpthread &
  [ $k = app ] && pid=$!
done; wait $pid; wait $!
rm -rf "$OUT/idle"; mkdir -p "$OUT/idle"
"$OUT/test_idle_app" "$OUT/idle" "$OUT/test_idle_app" "$OUT/test_idle_board" 5

echo "== others' songs in the library's tables: lists that grow, change and begin anew, who leaves, power cuts, damage"
cc -DTD_NO_PRINTS -DLEND_BATCH=200 -std=gnu11 -g -O1 -fsanitize=address,undefined -Wall -Wextra -Werror -DTAPEDECK_BOARD_WS43C -DFRESH_MS=2000 -DOWN_ROWS=100 -DTD_ROOT="\"deck\"" -I"$HERE/fake" -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/wma/include" -I"$ROOT/components/soundkit/include" -I"$ROOT/components/soundscapes/include" -I"$ROOT/components/webtext/include" -I"$ROOT/components/musicweb/include" -I"$ROOT/components/netkit/include" -I"$ROOT/components/songid/include" -I"$ROOT/components/songparts/include" -I"$ROOT/components/soundcategories/include" -I"$ROOT/components/minimdns/include" \
   "$ROOT/src/server/own.c" "$ROOT/src/server/decks.c" "$ROOT/src/lib/book.c" "$ROOT/src/lib/slicebook.c" "$ROOT/components/audioprints/src/slices.c" "$ROOT/src/server/subsonic.c" "$ROOT/components/netkit/src/net_hold.c" "$ROOT/src/radio/fetch.c" "$ROOT/components/musicweb/src/air.c" "$ROOT/components/musicweb/src/hls.c" "$ROOT/components/webtext/src/webtext.c" "$ROOT/src/lib/library.c" "$ROOT/src/lib/path_names.c" "$ROOT/components/streamdb/src/flow.c" "$ROOT/src/lib/device.c" "$ROOT/components/songid/src/song_id.c" "$ROOT/components/audiofiles/src/bigfile.c" "$ROOT/src/lib/playlist.c" "$ROOT/src/lib/cover.c" "$ROOT/components/musicweb/src/lyrics_find.c" "$ROOT/src/lib/lyrics.c" "$ROOT/components/musicweb/src/stations.c" \
   "$ROOT/components/audiofiles/src/ogg_opus_writer.c" "$ROOT/src/rec/rec_files.c" "$ROOT/components/audiofiles/src/flac_file.c" "$ROOT/components/audiofiles/src/wav_file.c" "$ROOT/components/audiofiles/src/media_read.c" "$ROOT/components/audiofiles/src/asf_file.c" "$ROOT/src/play/media_scape.c" "$ROOT/components/soundscapes/src/scape.c" "$ROOT/components/soundscapes/src/surf.c" "$ROOT/components/soundscapes/src/rain.c" "$ROOT/components/soundscapes/src/brook.c" "$ROOT/components/soundscapes/src/synth.c" "$ROOT/components/soundscapes/src/scape_cover.c" "$ROOT/components/audiofiles/src/mp3_file.c" "$ROOT/components/audiofiles/src/pcm_conv.c" "$ROOT/components/audiofiles/src/chan_mix.c" "$HERE/test_lent.c" -o "$OUT/test_lent" -lm
rm -rf "$OUT/lent"
"$OUT/test_lent" "$OUT/lent" 30

echo "== hearing the recording, on speakers with a clock of their own"
cc -std=gnu11 -g -O1 -fsanitize=address,undefined -Wall -Wextra -Werror -DTAPEDECK_BOARD_WS43C -I"$HERE/fake" -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/wma/include" -I"$ROOT/components/soundkit/include" -I"$ROOT/components/soundscapes/include" -I"$ROOT/components/webtext/include" -I"$ROOT/components/musicweb/include" -I"$ROOT/components/netkit/include" -I"$ROOT/components/songid/include" -I"$ROOT/components/songparts/include" -I"$ROOT/components/soundcategories/include" -I"$ROOT/components/minimdns/include" \
   "$ROOT/src/audio/monitor.c" "$ROOT/components/soundkit/src/drift.c" "$ROOT/components/audiofiles/src/chan_mix.c" "$ROOT/components/audiofiles/src/pcm_conv.c" "$ROOT/components/soundkit/src/resample.c" \
   "$HERE/test_monitor.c" -o "$OUT/test_monitor" -lm
"$OUT/test_monitor"

echo "== who gets in over Bluetooth: phones and speakers, asked for and not"
for SAN in address,undefined thread; do
  cc -std=gnu11 -g -O1 -fsanitize=$SAN -Wall -Wextra -Werror -DTAPEDECK_BOARD_WS43C -I"$HERE/fake" -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/wma/include" -I"$ROOT/components/soundkit/include" -I"$ROOT/components/soundscapes/include" -I"$ROOT/components/webtext/include" -I"$ROOT/components/musicweb/include" -I"$ROOT/components/netkit/include" -I"$ROOT/components/songid/include" -I"$ROOT/components/songparts/include" -I"$ROOT/components/soundcategories/include" -I"$ROOT/components/minimdns/include" -I"$ROOT/tools/bt_patch/files" \
     "$ROOT/src/bt/bt_sink.c" "$ROOT/src/bt/bt_source.c" "$ROOT/src/bt/bt_known.c" "$ROOT/src/bt/bip_xml.c" "$HERE/test_bt_link.c" -o "$OUT/test_bt_link_$SAN"
  "$OUT/test_bt_link_$SAN"
done

echo "== the microphone of a Bluetooth headset, on a pretend headset"
cc -std=gnu11 -g -fsanitize=address,undefined -Wall -Wextra -Werror -DTAPEDECK_BOARD_WS43C -I"$HERE/fake" -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/wma/include" -I"$ROOT/components/soundkit/include" -I"$ROOT/components/soundscapes/include" -I"$ROOT/components/webtext/include" -I"$ROOT/components/musicweb/include" -I"$ROOT/components/netkit/include" -I"$ROOT/components/songid/include" -I"$ROOT/components/songparts/include" -I"$ROOT/components/soundcategories/include" -I"$ROOT/components/minimdns/include" \
   "$ROOT/src/bt/bt_mic.c" "$ROOT/src/audio/hfp_pcm.c" "$ROOT/src/audio/usb_pcm.c" "$ROOT/components/soundkit/src/resample.c" \
   "$HERE/test_bt_mic.c" -o "$OUT/test_bt_mic" -lm
"$OUT/test_bt_mic"

echo "== winding, both ways, in every kind of file, with the sound that comes out"
mkdir -p "$OUT/wind"
for SAN in address,undefined thread; do
cc -std=gnu11 -g -O1 -fsanitize=$SAN -Wall -Wextra -Werror -DTD_VOCALS -DTAPEDECK_BOARD_WS43C -I"$HERE/fake" -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/wma/include" -I"$ROOT/components/soundkit/include" -I"$ROOT/components/soundscapes/include" -I"$ROOT/components/webtext/include" -I"$ROOT/components/musicweb/include" -I"$ROOT/components/netkit/include" -I"$ROOT/components/songid/include" -I"$ROOT/components/songparts/include" -I"$ROOT/components/soundcategories/include" -I"$ROOT/components/minimdns/include" \
   "$ROOT/src/play/player.c" "$ROOT/src/play/ahead.c" "$ROOT/src/play/wind.c" "$ROOT/src/play/play_queue.c" "$ROOT/src/lib/pick.c" "$ROOT/src/play/decoder.c" "$ROOT/components/wma/src/wma_dec.c" "$ROOT/components/audiofiles/src/media_read.c" "$ROOT/components/audiofiles/src/asf_file.c" "$ROOT/src/play/media_scape.c" "$ROOT/components/soundscapes/src/scape.c" "$ROOT/components/soundscapes/src/surf.c" "$ROOT/components/soundscapes/src/rain.c" "$ROOT/components/soundscapes/src/brook.c" "$ROOT/components/soundscapes/src/synth.c" "$ROOT/components/soundscapes/src/scape_cover.c" "$ROOT/components/audiofiles/src/mp3_file.c" \
   "$ROOT/components/audiofiles/src/bigfile.c" "$ROOT/src/rec/rec_files.c" "$ROOT/components/audiofiles/src/wav_file.c" "$ROOT/components/audiofiles/src/flac_file.c" "$ROOT/components/audiofiles/src/m4a_writer.c" "$ROOT/components/audiofiles/src/ogg_opus_writer.c" "$ROOT/components/soundkit/src/resample.c" \
   "$ROOT/components/audiofiles/src/pcm_conv.c" "$ROOT/components/audiofiles/src/chan_mix.c" "$ROOT/components/soundkit/src/effects.c" "$HERE/test_player.c" -o "$OUT/test_player_$SAN" -lm
"$OUT/test_player_$SAN" "$OUT/wind"
done

echo "== a music server's songs as they are: every kind of file, jumps, joins; a server that breaks off, is slow, or can't"
mkdir -p "$OUT/stream"
for SAN in address,undefined thread; do
cc -std=gnu11 -g -O1 -fsanitize=$SAN -Wall -Wextra -Werror -DTAPEDECK_BOARD_WS43C -DTD_VOCALS -Dselect=fake_select -Dgetpeername=fake_getpeername -Dgetsockopt=fake_getsockopt -I"$HERE/fake" -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/wma/include" -I"$ROOT/components/soundkit/include" -I"$ROOT/components/soundscapes/include" -I"$ROOT/components/webtext/include" -I"$ROOT/components/musicweb/include" -I"$ROOT/components/netkit/include" -I"$ROOT/components/songid/include" -I"$ROOT/components/songparts/include" -I"$ROOT/components/soundcategories/include" -I"$ROOT/components/minimdns/include" \
   "$ROOT/src/play/player.c" "$ROOT/src/play/ahead.c" "$ROOT/src/radio/radio.c" "$ROOT/src/radio/far.c" "$ROOT/src/radio/fetch.c" "$ROOT/components/musicweb/src/air.c" "$ROOT/components/musicweb/src/hls.c" "$ROOT/components/musicweb/src/stations.c" "$ROOT/components/webtext/src/webtext.c" "$ROOT/src/play/wind.c" "$ROOT/src/play/play_queue.c" "$ROOT/src/lib/pick.c" "$ROOT/src/play/decoder.c" "$ROOT/components/wma/src/wma_dec.c" "$ROOT/components/audiofiles/src/media_read.c" "$ROOT/components/audiofiles/src/asf_file.c" "$ROOT/src/play/media_scape.c" "$ROOT/components/soundscapes/src/scape.c" "$ROOT/components/soundscapes/src/surf.c" "$ROOT/components/soundscapes/src/rain.c" "$ROOT/components/soundscapes/src/brook.c" "$ROOT/components/soundscapes/src/synth.c" "$ROOT/components/soundscapes/src/scape_cover.c" "$ROOT/components/audiofiles/src/mp3_file.c" \
   "$ROOT/components/audiofiles/src/bigfile.c" "$ROOT/src/rec/rec_files.c" "$ROOT/components/audiofiles/src/wav_file.c" "$ROOT/components/audiofiles/src/flac_file.c" "$ROOT/components/audiofiles/src/m4a_writer.c" "$ROOT/components/audiofiles/src/ogg_opus_writer.c" "$ROOT/components/soundkit/src/resample.c" \
   "$ROOT/components/audiofiles/src/pcm_conv.c" "$ROOT/components/audiofiles/src/chan_mix.c" "$ROOT/components/soundkit/src/effects.c" "$HERE/test_stream.c" -o "$OUT/test_stream_$SAN" -lm
MORE=; for f in "$A/full.opus" "$A/full.m4a" "$A/lossless.m4a" "$A/vorbis.ogg" "$OUT/vbr.mp3" "$OUT/mp3/abr.mp3"; do [ ! -f "$f" ] || MORE="$MORE $f"; done
"$OUT/test_stream_$SAN" "$OUT/stream" $MORE
done
rm -rf "$OUT/stream"

echo "== new firmware from GitHub: only a whole, newer one for this board is ever started"
for s in thread address,undefined; do
  cc -std=gnu11 -g -O1 -fsanitize=$s -Wall -Wextra -Werror -DTAPEDECK_BOARD_WS43C -DUP_HOST -DTD_VERSION='"2026-12-22 20:15 aaaaaaa"' -I"$HERE/fake" -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/wma/include" -I"$ROOT/components/soundkit/include" -I"$ROOT/components/soundscapes/include" -I"$ROOT/components/webtext/include" -I"$ROOT/components/musicweb/include" -I"$ROOT/components/netkit/include" -I"$ROOT/components/songid/include" -I"$ROOT/components/songparts/include" -I"$ROOT/components/soundcategories/include" -I"$ROOT/components/minimdns/include" "$ROOT/src/app/update.c" "$HERE/test_update.c" -o "$OUT/test_update"
  "$OUT/test_update"
done

echo "== the controller: what each key does in each state, and when a server's song is kept"
for SAN in address,undefined thread amp; do
  AMP=; WITH=$SAN; [ $SAN != amp ] || { WITH=address,undefined; AMP="-UTAPEDECK_BOARD_WS43C -DTAPEDECK_BOARD_COREBOARD1 -DTD_AMP_MA12070P"; }      # with an amplifier for external speakers
  cc -std=gnu11 -g -O1 -fsanitize=$WITH -Wall -Wextra -Werror -DTAPEDECK_BOARD_WS43C $AMP "-DTD_ROOT=\"$OUT/deck\"" -I"$HERE/fake" -I"$ROOT/src" -I"$ROOT/components/audioprints/include" -I"$ROOT/components/streamdb/include" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/wma/include" -I"$ROOT/components/soundkit/include" -I"$ROOT/components/soundscapes/include" -I"$ROOT/components/webtext/include" -I"$ROOT/components/musicweb/include" -I"$ROOT/components/netkit/include" -I"$ROOT/components/songid/include" -I"$ROOT/components/songparts/include" -I"$ROOT/components/soundcategories/include" -I"$ROOT/components/minimdns/include" \
     "$ROOT/src/app/app_controller.c" "$ROOT/src/app/app_state.c" "$ROOT/src/app/awake.c" "$ROOT/src/rec/rec_files.c" "$ROOT/components/soundscapes/src/scape.c" "$ROOT/components/soundscapes/src/surf.c" "$ROOT/components/soundscapes/src/rain.c" "$ROOT/components/soundscapes/src/brook.c" "$ROOT/components/soundscapes/src/synth.c" "$HERE/test_controller.c" "$HERE/stubs_controller.c" -o "$OUT/test_controller_$SAN" -lm
  "$OUT/test_controller_$SAN"
done

echo "== a zip that is sent while it is made: read by others"
cc -std=gnu11 -g -O1 -fsanitize=address,undefined -Wall -Wextra -Werror -I"$ROOT/src" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/wma/include" "$ROOT/src/lib/zip_out.c" "$ROOT/components/audiofiles/src/bigfile.c" "$HERE/test_zip.c" -o "$OUT/test_zip"
rm -rf "$OUT/zip" && mkdir -p "$OUT/zip/Music/Björk/Début" "$OUT/zip/Music/Björk/Post" "$OUT/zip/out"
python3 -I - "$OUT/zip/Music/Björk" <<'PY'
import os, sys
for name, n in (("Début/01 a.mp3", 100000), ("Début/02 b.flac", 16384), ("Post/01 a.mp3", 1), ("Post/02 empty.wav", 0)):
    open(os.path.join(sys.argv[1], name), "wb").write(os.urandom(n))
PY
"$OUT/test_zip" "$OUT/zip/all.zip" "$OUT/zip/Music/Björk/Début/01 a.mp3" "$OUT/zip/Music/Björk/Début/02 b.flac" "$OUT/zip/Music/Björk/gone.mp3" "$OUT/zip/Music/Björk/Post/01 a.mp3" "$OUT/zip/Music/Björk/Post/02 empty.wav"
python3 -I - "$OUT/zip/all.zip" "$OUT/zip/Music/Björk" "$OUT/zip/out" <<'PY'
import os, sys, zipfile
z = zipfile.ZipFile(sys.argv[1]); assert z.testzip() is None and len(z.namelist()) == 4, z.namelist()
z.extractall(sys.argv[3])
for n in z.namelist(): assert open(os.path.join(sys.argv[2], n), "rb").read() == open(os.path.join(sys.argv[3], n), "rb").read(), n
PY
if command -v unzip > /dev/null; then unzip -tqq "$OUT/zip/all.zip"; fi
echo "zip: OK"

echo "== names on the deck's own network: each is the deck"
cc -std=c11 -g -O1 -fsanitize=address,undefined -Wall -Wextra -Werror -I"$ROOT/src" "$ROOT/src/net/dns_all.c" "$HERE/test_dns_all.c" -o "$OUT/test_dns_all"
"$OUT/test_dns_all"

echo "== where a file goes that a browser sends"
cc -std=c11 -D_DEFAULT_SOURCE -g -O1 -fsanitize=address,undefined -Wall -Wextra -Werror -I"$ROOT/src" -I"$ROOT/components/audiofiles/include" -I"$ROOT/components/wma/include" "$ROOT/src/server/put_path.c" "$ROOT/components/audiofiles/src/media_read.c" "$ROOT/components/audiofiles/src/asf_file.c" "$ROOT/components/audiofiles/src/bigfile.c" "$ROOT/components/audiofiles/src/mp3_file.c" "$ROOT/components/audiofiles/src/flac_file.c" "$ROOT/components/audiofiles/src/wav_file.c" "$ROOT/components/audiofiles/src/pcm_conv.c" "$ROOT/components/audiofiles/src/chan_mix.c" "$HERE/test_put_path.c" -o "$OUT/test_put_path" -lm
"$OUT/test_put_path"

sh "$HERE/soak.sh"

echo "ALL HOST TESTS PASSED  (artifacts in $OUT)"
